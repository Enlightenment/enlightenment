# enlightenment_start, run on a stand-in for enlightenment that does to its
# watchdog what each test asks. Shared by both backends: it is what starts E
# on X11 and on Wayland.

e_start_fake = executable('e_start_fake', 'e_start_fake.c',
  include_directories: include_directories('../../bin'),
  build_by_default: false,
)
test_e_start = executable('test_e_start', 'test_e_start.c',
  build_by_default: false,
)

# name, E_TEST_FAKE_MODE, environment
e_start_tests = [
  ['hang', 'hang', {}],
  ['hang-x11', 'hang', {'E_TEST_START_DISPLAY': ':e-start-test'}],
  ['busy', 'busy', {}],
  ['starved', 'starved', {}],
  ['starved-forever', 'starved-forever', {}],
  ['swapped', 'swapped', {}],
]

foreach t: e_start_tests
  test('start-' + t[0], test_e_start,
    args: [e_start_exe, e_start_fake],
    env: {'E_TEST_FAKE_MODE': t[1]} + t[2],
    suite: 'start',
    # the watchdog is timed: a loaded machine must not starve it here
    is_parallel: false,
    timeout: 120,
  )
endforeach
