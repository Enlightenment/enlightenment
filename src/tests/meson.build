# Test suites, built only with -Dtests=true.
#
# The .c files sitting directly in this directory are older standalone X11
# clients driven by hand; they are deliberately left out of the build.

test_conf = configuration_data()
test_conf.set('BUILD_ROOT', meson.project_build_root())
test_conf.set('PREFIX', dir_prefix)
test_conf.set('BIN_DIR', dir_bin)
test_conf.set('LIB_DIR', dir_lib)
test_conf.set('MODULE_DIR', dir_module_e)
test_conf.set('MODULE_ARCH', module_arch)
test_conf.set('DATA_DIR', join_paths(dir_data, proj))
test_conf.set('CONFIG_DIR', join_paths(dir_data, proj, 'data/config'))
test_conf.set('LOCALE_DIR', join_paths(dir_prefix, 'share/locale'))

configure_file(input        : 'e-test-compositor.sh.in',
               output       : 'e-test-compositor',
               configuration: test_conf)
e_test_compositor = join_paths(meson.current_build_dir(), 'e-test-compositor')

# An application for the tests of the scopes E starts applications in, which
# they find on PATH as E's test profile names it.
e_test_scope_child = executable('e_test_scope_child', 'e_test_scope_child.c')
e_test_scope_child_dir = meson.current_build_dir()
# And the desktop file of it, found by efreet at E's start.
e_test_scope_data_dirs = join_paths(meson.current_source_dir(), 'data') + ':/usr/local/share:/usr/share'

if get_option('wl') == true
  subdir('wayland')
  subdir('wlcs')
endif

subdir('x11')
subdir('start')

# The browser suite runs only when asked for: meson test --suite browser
add_test_setup('default', exclude_suites: ['browser', 'im'], is_default: true)
