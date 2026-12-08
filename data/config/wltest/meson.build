dir = 'wltest'
src = [
  'e',
  'e_bindings'
]

i = 0
foreach cd: src
  custom_target(' '.join(['config_dist', dir, cd]),
		input        : cd + '.src',
		output       : cd + '.cfg',
		command      : [eet_cmd, '-e', '@OUTPUT@', 'config', '@INPUT@', '1'],
		build_by_default : true
               )
  i += 1
endforeach
