dir_config = join_paths(dir_data, 'enlightenment/data/config')

eet_cmd = get_option('eet')
if eet_cmd == ''
  eet_cmd = join_paths(dep_eet.get_pkgconfig_variable('prefix'),
                        'bin', 'eet')
endif

custom_target('profile.src',
              input        : 'profile.src',
              command      : [eet_cmd, '-i', '@OUTPUT@', 'config', '@INPUT@', '1'],
              output       : ['profile.cfg'],
              install      : true,
              install_dir  : dir_config,
              install_mode : 'rw-r--r--'
             )

subdir('default')
subdir('standard')
subdir('tiling')

# Profiles used by the test suites. They are built, never installed: a
# build with -Dtests=true is what every developer runs, and the wizard
# offers every profile it finds installed. e-test-compositor stages them.
if get_option('tests') == true
  subdir('wltest')
  subdir('wltest-gesture')
endif
