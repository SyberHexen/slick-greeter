install_subdir(
    'usr' / 'bin',
    install_dir: bindir,
    strip_directory: true,
    follow_symlinks: true,
)

install_subdir(
    'usr' / 'share',
    install_dir: prefix,
    follow_symlinks: true,
)

# The Wayland greeter's Muffin settings (dconf system database sources,
# compiled by dconf update, which reads them only from /etc/dconf)
install_subdir(
    'etc' / 'dconf',
    install_dir: get_option('sysconfdir'),
    follow_symlinks: true,
)
