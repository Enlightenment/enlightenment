# The wltest profile with one value changed: E opens the input devices for
# swipe gestures, as the standard profile asks for. It is generated from
# wltest so that the two cannot drift apart.
dir = 'wltest-gesture'

gesture_src = custom_target(' '.join(['config_src', dir, 'e']),
                            input   : '../wltest/e.src',
                            output  : 'e.src',
                            command : ['sed',
                                       's/"gesture_open_input_devices" int: 0;/"gesture_open_input_devices" int: 1;/',
                                       '@INPUT@'],
                            capture : true
                           )

custom_target(' '.join(['config_dist', dir, 'e']),
              input        : gesture_src,
              output       : 'e.cfg',
              command      : [eet_cmd, '-e', '@OUTPUT@', 'config', '@INPUT@', '1'],
              build_by_default : true
             )

custom_target(' '.join(['config_dist', dir, 'e_bindings']),
              input        : '../wltest/e_bindings.src',
              output       : 'e_bindings.cfg',
              command      : [eet_cmd, '-e', '@OUTPUT@', 'config', '@INPUT@', '1'],
              build_by_default : true
             )
