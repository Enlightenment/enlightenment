install_data('fcitx5.desktop',
             install_dir: join_paths(dir_data, 'enlightenment/data/wayland-privileges')
            )

# The portal backend that screen cast uses. It is a program granted
# screen_capture, so the path it is started from is written into its
# .desktop file: the option when set, else found in the usual libexec
# directories, else the Debian and Fedora default.
portal_wlr_path = get_option('portal-wlr-path')
if portal_wlr_path == ''
  portal_wlr = find_program('xdg-desktop-portal-wlr',
                            dirs    : ['/usr/libexec', '/usr/lib',
                                       '/usr/lib/xdg-desktop-portal',
                                       '/usr/local/libexec'],
                            required: false)
  if portal_wlr.found()
    portal_wlr_path = portal_wlr.full_path()
  else
    portal_wlr_path = '/usr/libexec/xdg-desktop-portal-wlr'
    warning('xdg-desktop-portal-wlr not found, assuming ' + portal_wlr_path +
            ': if it is not there, the screen_capture grant of that portal does nothing' +
            ' (set -Dportal-wlr-path to the path of the program)')
  endif
endif

portal_wlr_conf = configuration_data({'PORTAL_WLR': portal_wlr_path})
portal_wlr_desktop = configure_file(input        : 'xdg-desktop-portal-wlr.desktop.in',
                                    output       : 'xdg-desktop-portal-wlr.desktop',
                                    configuration: portal_wlr_conf)
install_data(portal_wlr_desktop,
             install_dir: join_paths(dir_data, 'enlightenment/data/wayland-privileges')
            )
