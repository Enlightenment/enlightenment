# Routes screen cast to xdg-desktop-portal-wlr, which E grants screen_capture
# (data/wayland-privileges). Only the Wayland compositor has the capture
# protocols that backend needs.
if get_option('wl') == true
  install_data('enlightenment-portals.conf',
               install_dir: join_paths(dir_data, 'xdg-desktop-portal')
              )
  if get_option('tests') == true
    test('capture-data',
      find_program(join_paths(meson.project_source_root(), 'src/tests/check-capture-data.sh')),
      args: [meson.project_build_root(), portal_wlr_path],
    )
  endif
endif
