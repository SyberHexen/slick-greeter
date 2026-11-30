/*
 * slick-greeter-reset-hdr: puts outputs a Wayland session left in HDR back to
 * what an X server expects, before LightDM starts one.
 *
 * A Wayland compositor (Muffin) leaves its output state when it exits, so the
 * next compositor takes over without a flash. An X server sets up neither HDR
 * nor plane color pipelines and can't see either: it would show its SDR
 * desktop on a display still in HDR10, through the color pipeline the
 * compositor left on the plane. On every DRM device nobody else drives, this
 * takes the planes' color pipelines out (Bypass) and sets the connectors'
 * Colorspace to Default without HDR metadata, where they are set otherwise.
 *
 * The previous session can still drive the outputs when LightDM starts the
 * X server (a compositor keeps its devices open for a moment after it
 * exits): with something to reset, this waits for them for a few seconds.
 *
 * Run as root (LightDM's xserver-command, see slick-greeter-xserver). Never
 * fails: the X server must start.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#ifndef DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE
#define DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE 7
#endif

/* How long the outputs' previous master may keep them */
#define MASTER_WAIT_MS 5000
#define MASTER_POLL_MS 50

static long
now_ms (void)
{
  struct timespec ts;

  clock_gettime (CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* The id and value of @name on @obj, 0 if it has none */
static uint32_t
get_property (int fd, uint32_t obj, uint32_t type, const char *name, uint64_t *value,
              drmModePropertyRes **prop_out)
{
  drmModeObjectProperties *props = drmModeObjectGetProperties (fd, obj, type);
  uint32_t id = 0;

  for (uint32_t i = 0; props && i < props->count_props && !id; i++)
    {
      drmModePropertyRes *prop = drmModeGetProperty (fd, props->props[i]);

      if (prop && strcmp (prop->name, name) == 0)
        {
          id = prop->prop_id;
          *value = props->prop_values[i];
          if (prop_out)
            {
              *prop_out = prop;
              prop = NULL;
            }
        }
      drmModeFreeProperty (prop);
    }
  drmModeFreeObjectProperties (props);
  return id;
}

static int
reset_planes (int fd, drmModeAtomicReq *req, const char *path, int dry)
{
  drmModePlaneRes *planes = drmModeGetPlaneResources (fd);
  int changes = 0;

  for (uint32_t i = 0; planes && i < planes->count_planes; i++)
    {
      uint64_t pipeline;
      uint32_t prop = get_property (fd, planes->planes[i], DRM_MODE_OBJECT_PLANE,
                                    "COLOR_PIPELINE", &pipeline, NULL);

      if (prop && pipeline != 0)
        {
          if (!dry)
            {
              drmModeAtomicAddProperty (req, planes->planes[i], prop, 0);
              fprintf (stderr, "%s: plane %u: color pipeline %llu taken out\n",
                       path, planes->planes[i], (unsigned long long) pipeline);
            }
          changes++;
        }
    }
  drmModeFreePlaneResources (planes);
  return changes;
}

static int
reset_connectors (int fd, drmModeAtomicReq *req, const char *path, int dry)
{
  drmModeRes *res = drmModeGetResources (fd);
  int changes = 0;

  for (int i = 0; res && i < res->count_connectors; i++)
    {
      uint32_t connector = res->connectors[i];
      drmModePropertyRes *colorspace = NULL;
      uint64_t value;
      uint32_t prop;

      prop = get_property (fd, connector, DRM_MODE_OBJECT_CONNECTOR, "Colorspace",
                           &value, &colorspace);
      for (int j = 0; prop && colorspace && j < colorspace->count_enums; j++)
        {
          if (strcmp (colorspace->enums[j].name, "Default") == 0 &&
              colorspace->enums[j].value != value)
            {
              if (!dry)
                {
                  drmModeAtomicAddProperty (req, connector, prop, colorspace->enums[j].value);
                  fprintf (stderr, "%s: connector %u: Colorspace back to Default\n", path, connector);
                }
              changes++;
            }
        }
      drmModeFreeProperty (colorspace);

      prop = get_property (fd, connector, DRM_MODE_OBJECT_CONNECTOR, "HDR_OUTPUT_METADATA",
                           &value, NULL);
      if (prop && value != 0)
        {
          if (!dry)
            {
              drmModeAtomicAddProperty (req, connector, prop, 0);
              fprintf (stderr, "%s: connector %u: HDR metadata removed\n", path, connector);
            }
          changes++;
        }
    }
  drmModeFreeResources (res);
  return changes;
}

static void
reset_device (const char *path)
{
  int fd = open (path, O_RDWR | O_CLOEXEC);

  if (fd < 0)
    return;

  /* Atomic for the connector properties; the color pipeline cap to see the
   * planes' pipelines (and leave them out of the rest of the plane state) */
  if (drmSetClientCap (fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) != 0 ||
      drmSetClientCap (fd, DRM_CLIENT_CAP_ATOMIC, 1) != 0)
    {
      close (fd);
      return;
    }
  drmSetClientCap (fd, DRM_CLIENT_CAP_PLANE_COLOR_PIPELINE, 1);

  /* Reading needs no master: most starts have nothing to reset */
  if (reset_planes (fd, NULL, path, 1) + reset_connectors (fd, NULL, path, 1) == 0)
    {
      close (fd);
      return;
    }

  /* The previous session's compositor may still hold the device for a
   * moment; a device something else keeps driving is left to it */
  long start = now_ms ();
  while (drmSetMaster (fd) != 0)
    {
      if (now_ms () - start >= MASTER_WAIT_MS)
        {
          fprintf (stderr, "%s: HDR state left over, but the device stayed in use: not reset\n", path);
          close (fd);
          return;
        }
      usleep (MASTER_POLL_MS * 1000);
    }
  if (now_ms () - start > 0)
    fprintf (stderr, "%s: waited %ld ms for the previous session to let go\n", path, now_ms () - start);

  drmModeAtomicReq *req = drmModeAtomicAlloc ();
  int changes = reset_planes (fd, req, path, 0) + reset_connectors (fd, req, path, 0);

  if (changes > 0)
    {
      int ret = drmModeAtomicCommit (fd, req, DRM_MODE_ATOMIC_ALLOW_MODESET, NULL);
      if (ret != 0)
        fprintf (stderr, "%s: resetting the HDR state failed: %s\n", path, strerror (-ret));
    }
  drmModeAtomicFree (req);
  drmDropMaster (fd);
  close (fd);
}

int
main (void)
{
  DIR *dir = opendir ("/dev/dri");
  struct dirent *entry;

  while (dir && (entry = readdir (dir)))
    {
      char path[300];

      if (strncmp (entry->d_name, "card", 4) != 0)
        continue;
      snprintf (path, sizeof path, "/dev/dri/%s", entry->d_name);
      reset_device (path);
    }
  if (dir)
    closedir (dir);
  return 0;
}
