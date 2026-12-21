# X11 window manager tests.
#
# Each test is an X11 client run by run-x11.sh against the Enlightenment of
# this build tree, managing a private Xvfb. E's X11 and Wayland compositors
# share e_client.c, e_actions.c, e_comp_object.c and most of src/bin: these
# tests ask the X11 side what the Wayland tests ask the Wayland one.
#
# Xvfb is not something a build machine has to have: run-x11.sh exits 77
# without it, and meson reports a skip.

# The windows under test are elementary ones, drawing their own decorations
# on X11, and ecore_x drives the pointer. Not in a Wayland-only build.
if not config_h.has('HAVE_WAYLAND_ONLY')
  x11_test_deps = [dep_elementary, dep_ecore_x]
  x11_tests = [
    ['x11-csd-move', executable('test_x11_csd_move', 'test_csd_move.c',
                                dependencies: x11_test_deps)],
    ['x11-csd-resize', executable('test_x11_csd_resize', 'test_csd_resize.c',
                                  dependencies: x11_test_deps)],
    ['x11-iconify', executable('test_x11_iconify', 'test_iconify.c',
                               dependencies: x11_test_deps),
     {'ELM_TRANSITION_DURATION_FACTOR': '4'}],
    ['x11-maximize-restore', executable('test_x11_maximize_restore',
                                        'test_maximize_restore.c',
                                        dependencies: x11_test_deps)],
    ['x11-fullscreen-map', executable('test_x11_fullscreen_map',
                                      'test_fullscreen_map.c',
                                      dependencies: x11_test_deps)],
    ['x11-frame-listener', executable('test_x11_frame_listener',
                                      'test_frame_listener.c',
                                      dependencies: x11_test_deps),
     {'E_TEST_MODULE': 'frame_test'}],
    ['x11-key-binding', executable('test_x11_key_binding', 'test_key_binding.c',
                                   dependencies: x11_test_deps)],
    ['x11-no-system-power', executable('test_x11_no_system_power',
                                       'test_no_system_power.c',
                                       dependencies: x11_test_deps),
     {'E_TEST_MODULE': 'sys_test', 'E_NO_SYSTEM_POWER': '1'}],
    ['x11-config-save', executable('test_x11_config_save',
                                   'test_config_save.c',
                                   dependencies: x11_test_deps),
     {'E_TEST_MODULE': 'config_test'}],
  ]
  if config_h.has('HAVE_ECORE_APP_SCOPE')
    test_x11_app_scope = executable('test_x11_app_scope', 'test_app_scope.c',
                                    dependencies: x11_test_deps)
    x11_tests += [
      ['x11-app-scope', test_x11_app_scope,
       {'PATH': e_test_scope_child_dir, 'XDG_DATA_DIRS': e_test_scope_data_dirs}],
    ]
  endif

  # Two heads as well: a window on the right-hand screen is far from 0,0,
  # which is where a drag that lost its starting point puts it.
  foreach t: x11_tests
    foreach heads: ['1', '2']
      env = environment({'E_TEST_COMPOSITOR': e_test_compositor,
                         'E_TEST_HEADS': heads})
      if t.length() > 2
        foreach k, v: t[2]
          if k == 'PATH'
            env.prepend(k, v)
          else
            env.set(k, v)
          endif
        endforeach
      endif
      test(heads == '1' ? t[0] : t[0] + '-2heads',
        files('run-x11.sh'),
        args: [t[1]],
        env: env,
        suite: 'x11',
        timeout: 120,
      )
    endforeach
  endforeach

  # A session bus with no systemd user manager on it: see the wl one.
  dbus_run_session = find_program('dbus-run-session', required: false)
  if config_h.has('HAVE_ECORE_APP_SCOPE') and dbus_run_session.found()
    no_manager_env = environment({'E_TEST_COMPOSITOR': e_test_compositor,
                                  'E_TEST_HEADS': '1',
                                  'E_TEST_SCOPE_EXPECT': 'none',
                                  'XDG_DATA_DIRS': e_test_scope_data_dirs})
    no_manager_env.prepend('PATH', e_test_scope_child_dir)
    test('x11-app-scope-no-manager',
      dbus_run_session,
      args: ['--', files('run-x11.sh'), test_x11_app_scope],
      env: no_manager_env,
      suite: 'x11',
      timeout: 120,
    )
  endif
endif
