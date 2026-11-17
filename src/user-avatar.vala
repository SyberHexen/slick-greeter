public class UserAvatar : CachedImage
{
    public const int AVATAR_SIZE = 32;
    public const int AVATAR_MARGIN = 6;

    private string? _avatar_path;
    public string? avatar_path 
    {
        get { return _avatar_path; }
        set { 
            _avatar_path = value;
            update_avatar();
        }
    }

    private bool _is_small = false;
    public bool is_small {
        get { return _is_small; }
        set {
            _is_small = value;
            update_avatar();
        }
    }

    public UserAvatar()
    {
        Object();
        setup_avatar();
    }

    private void setup_avatar()
    {
        // Keep a fixed size of 32px for display
        set_size_request(AVATAR_SIZE, AVATAR_SIZE);
        margin_end = AVATAR_MARGIN;
        halign = Gtk.Align.CENTER;
        hexpand = false;
        vexpand = false;

        // The scale is known once the avatar is on a monitor
        notify["scale-factor"].connect (update_avatar);
    }

    // The users choose the file, so it is read once, from one opened
    // file, at most MAX_FILE_SIZE of it, and decoded at the size it is
    // shown at; a picture of more than MAX_PIXELS isn't loaded (some
    // formats, such as PNG, are always decoded whole first)
    private const int64 MAX_FILE_SIZE = 16 * 1024 * 1024;
    private const int64 MAX_PIXELS = 25000000;

    private static Gdk.Pixbuf load_picture(string path, int pixel_size, out int width, out int height) throws Error
    {
        var loader = new Gdk.PixbufLoader();
        var too_large = false;
        var w = 0;
        var h = 0;
        var handler = loader.size_prepared.connect((image_width, image_height) => {
            if (image_width <= 0 || image_height <= 0 ||
                (int64) image_width * image_height > MAX_PIXELS)
            {
                // (Stopped after this write: until then it decodes tiny)
                too_large = true;
                loader.set_size(1, 1);
                return;
            }
            var fill = double.max(
                (double) pixel_size / image_width,
                (double) pixel_size / image_height
            );
            // (A picture 16 times longer than wide is squeezed, not
            // decoded at its full length)
            w = int.max((int) Math.ceil(double.min(image_width * fill, pixel_size * 16)), pixel_size);
            h = int.max((int) Math.ceil(double.min(image_height * fill, pixel_size * 16)), pixel_size);
            loader.set_size(w, h);
        });

        Error? error = null;
        try
        {
            var stream = File.new_for_path(path).read();
            var buffer = new uint8[65536];
            int64 total = 0;
            ssize_t n = 0;
            while (!too_large && (n = stream.read(buffer)) > 0)
            {
                total += n;
                if (total > MAX_FILE_SIZE)
                {
                    too_large = true;
                    break;
                }
                loader.write(buffer[0:n]);
            }
            stream.close();
        }
        catch (Error e)
        {
            error = e;
        }

        // (Closing an unfinished picture is an error too)
        try
        {
            loader.close();
        }
        catch (Error e)
        {
            if (error == null && !too_large)
                error = e;
        }
        // (The handler holds the loader)
        loader.disconnect(handler);

        if (too_large)
            throw new FileError.INVAL("%s is too large to be shown", path);
        if (error != null)
            throw error;
        var pixbuf = loader.get_pixbuf();
        if (pixbuf == null || w == 0)
            throw new FileError.INVAL("%s is not a picture", path);

        width = w;
        height = h;
        return pixbuf;
    }

    private void update_avatar()
    {
        if (avatar_path != null)
        {
            try
            {
                // Draw at the monitor's scale, in a surface of that scale, so
                // the avatar stays AVATAR_SIZE logical pixels (a pixbuf would
                // be shown at its pixel size, cut off by the layout)
                var scale_factor = int.max (get_scale_factor (), 1);
                var pixel_size = AVATAR_SIZE * scale_factor;

                // Fill the circle: scale the shorter side to the circle and
                // centre the picture (a picture that isn't square would
                // otherwise leave part of the circle empty)
                int width, height;
                var pixbuf = load_picture(avatar_path, pixel_size, out width, out height);

                // Create a circular image
                var surface = new Cairo.ImageSurface(
                    Cairo.Format.ARGB32,
                    pixel_size,
                    pixel_size
                );
                var cr = new Cairo.Context(surface);

                // Draw a circle
                cr.arc(
                    pixel_size / 2.0,
                    pixel_size / 2.0,
                    pixel_size / 2.0,
                    0,
                    2 * Math.PI
                );
                cr.clip();

                // Draw the image
                Gdk.cairo_set_source_pixbuf(
                    cr,
                    pixbuf,
                    (pixel_size - width) / 2.0,
                    (pixel_size - height) / 2.0
                );
                cr.paint();

                surface.set_device_scale (scale_factor, scale_factor);
                set_from_surface (surface);
                show();
            }
            catch (Error e)
            {
                warning("Failed to load avatar: %s", e.message);
                hide();
            }
        }
        else
        {
            hide();
        }
    }
}
