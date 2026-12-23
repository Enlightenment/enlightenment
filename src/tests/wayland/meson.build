# Wayland compositor tests.
#
# Every test here is an out-of-process Wayland *client* driven against a
# throwaway Enlightenment started by run-nested.sh. E is a single large
# main() rather than a library, so it cannot be constructed per test case the
# way Weston's or KWin's suites construct theirs; the compositor is a
# subprocess and the tests talk to it over the wire.
#
# The compositor is the one in this build tree, staged by e-test-compositor;
# nothing installed on the system is used.

run_nested = files('run-nested.sh')

wl_test_env = environment()
wl_test_env.set('E_TEST_COMPOSITOR', e_test_compositor)

e_test_globals = executable('e_test_globals',
  'e_test_globals.c',
  dependencies: [dependency('wayland-client')],
)

# Client-side bindings for the private test protocol and for both xdg-shell
# versions E speaks.
test_proto_src = []
foreach p: [
  '../../protocol/wl-test.xml',
  '../../protocol/efl-input-ack.xml',
  '@0@/stable/xdg-shell/xdg-shell.xml'.format(dir_wayland_protocols),
  '@0@/unstable/xdg-shell/xdg-shell-unstable-v6.xml'.format(dir_wayland_protocols),
  '@0@/unstable/xdg-foreign/xdg-foreign-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/xdg-foreign/xdg-foreign-unstable-v2.xml'.format(dir_wayland_protocols),
  '@0@/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/xdg-output/xdg-output-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/xdg-activation/xdg-activation-v1.xml'.format(dir_wayland_protocols),
  '@0@/stable/presentation-time/presentation-time.xml'.format(dir_wayland_protocols),
  '@0@/stable/viewporter/viewporter.xml'.format(dir_wayland_protocols),
  '@0@/staging/fractional-scale/fractional-scale-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/single-pixel-buffer/single-pixel-buffer-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/content-type/content-type-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/ext-image-capture-source/ext-image-capture-source-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml'.format(dir_wayland_protocols),
  '@0@/staging/xdg-toplevel-drag/xdg-toplevel-drag-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/primary-selection/primary-selection-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/text-input/text-input-unstable-v3.xml'.format(dir_wayland_protocols),
  '../../protocol/input-method-unstable-v2.xml',
  '../../protocol/virtual-keyboard-unstable-v1.xml',
  '@0@/unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/relative-pointer/relative-pointer-unstable-v1.xml'.format(dir_wayland_protocols),
]
  test_proto_src += gen_scanner_client.process(p)
  test_proto_src += gen_scanner_impl.process(p)
endforeach

# Moves the pointer of the E that hosts the E under test, for run-wl-nested.sh.
e_test_host_warp = executable('e_test_host_warp',
  ['e_test_host_warp.c', test_proto_src],
  dependencies: [dependency('wayland-client')],
)

# The golden-globals test. Cheap, and the one test every protocol branch has
# to touch: it makes E's advertised protocol surface a reviewable file.
test('wl-globals',
  find_program('check-globals.sh'),
  args: [run_nested, e_test_globals, files('globals.expected')],
  env: wl_test_env,
  timeout: 120,
)

# Preloaded in E: the first sync of a configuration file takes as long as
# E_TEST_SLOW_SYNC says, for config-save-slow-disk.
e_test_slow_sync = shared_library('e_test_slow_sync',
  'e_test_slow_sync.c',
  dependencies: [cc.find_library('dl', required: false)],
)

# Protocol tests. Each is a plain wayland-client program that exits non-zero
# with an explanatory message; run-nested.sh supplies the compositor. A
# third element adds to the environment the compositor runs in.
wl_protocol_tests = [
  ['test-module', 'test_wl_test.c'],
  ['engine', 'test_engine.c'],
  # E starts with the input devices of gestures asked for, on a backend that
  # has none: nothing more to check than that it is there to answer.
  ['gesture-without-input-devices', 'test_wl_test.c',
   {'E_TEST_PROFILE': 'wltest-gesture'}],
  ['xdg-defunct-surfaces', 'test_xdg_defunct.c'],
  ['client-list', 'test_client_list.c'],
  ['toplevel-list', 'test_toplevel_list.c'],
  ['capture-output', 'test_capture_output.c'],
  ['capture-output-resize', 'test_capture_output.c', {'E_TEST_CAPTURE_ONLY': 'resize'}],
  ['capture-window', 'test_capture_window.c'],
  ['capture-window-tree', 'test_capture_window_tree.c'],
  ['capture-cursor', 'test_capture_cursor.c'],
  ['client-action', 'test_client_action.c'],
  ['client-preview', 'test_client_preview.c'],
  ['client-preview-xdg-v5', 'test_client_preview.c',
   {'E_TEST_PREVIEW_XDG_V5': '1'}],
  ['no-dialogs', 'test_no_dialogs.c'],
  ['xdg-foreign', 'test_xdg_foreign.c'],
  ['xdg-foreign-v2', 'test_xdg_foreign_v2.c'],
  ['presentation-time', 'test_presentation_time.c'],
  ['shortcuts-inhibit', 'test_shortcuts_inhibit.c'],
  ['toplevel-drag', 'test_toplevel_drag.c'],
  ['seat-capabilities', 'test_seat_capabilities.c'],
  ['dialog-focus', 'test_dialog_focus.c'],
  ['buffer-release', 'test_buffer_release.c'],
  ['buffer-hold', 'test_buffer_hold.c'],
  ['client-move', 'test_client_move.c'],
  ['resize-buffer-leads', 'test_resize_buffer_leads.c'],
  ['pointer-frame', 'test_pointer_frame.c'],
  ['relative-pointer', 'test_relative_pointer.c'],
  ['surface-unmap', 'test_surface_unmap.c'],
  ['pointer-focus', 'test_pointer_focus.c'],
  ['subsurface-position', 'test_subsurface_position.c'],
  ['subsurface-input', 'test_subsurface_input.c'],
  ['subsurface-restack', 'test_subsurface_restack.c'],
  ['window-geometry', 'test_window_geometry.c'],
  ['remap', 'test_remap.c'],
  ['configure-size', 'test_configure_size.c'],
  ['touch-moving-surface', 'test_touch_moving_surface.c'],
  ['pointer-axis120', 'test_pointer_axis120.c'],
  ['popup-dismiss', 'test_popup_dismiss.c'],
  ['popup-nested-dismiss', 'test_popup_nested_dismiss.c'],
  ['xdg-tiled', 'test_xdg_tiled.c'],
  ['popup-reposition', 'test_popup_reposition.c'],
  ['xdg-toplevel-v6', 'test_xdg_toplevel_v6.c'],
  ['maximize-restore', 'test_maximize_restore.c'],
  ['xdg-decoration', 'test_xdg_decoration.c'],
  ['xdg-decoration-fullscreen', 'test_xdg_decoration_fullscreen.c'],
  ['shm-truncate', 'test_shm_truncate.c'],
  ['output', 'test_output.c'],
  ['output-remove', 'test_output_remove.c'],
  ['buffer-scale', 'test_buffer_scale.c'],
  ['output-scale', 'test_output_scale.c'],
  ['output-size', 'test_output_size.c',
   {'E_COMP_SIZE': '800x600'}],
  ['buffer-transform', 'test_buffer_transform.c'],
  ['viewporter', 'test_viewporter.c'],
  ['fractional-scale', 'test_fractional_scale.c'],
  ['single-pixel-buffer', 'test_single_pixel_buffer.c'],
  ['activation', 'test_activation.c'],
  ['activation-expiry', 'test_activation.c',
   {'E_TEST_ACTIVATION_TOKEN_LIFETIME': '1'}],
  ['primary-selection', 'test_primary_selection.c'],
  ['clipboard-saved', 'test_clipboard_saved.c'],
  ['config-save-slow-disk', 'test_config_save_slow_disk.c',
   {'LD_PRELOAD': e_test_slow_sync.full_path(), 'E_TEST_SLOW_SYNC': '12'}],
  ['config-save-unchanged', 'test_config_save_unchanged.c'],
  ['clipboard-offer', 'test_clipboard_offer.c'],
  ['clipboard-read', 'test_clipboard_read.c'],
  ['clipboard-watch', 'test_clipboard_watch.c'],
  ['idle-inhibit', 'test_idle_inhibit.c'],
  ['text-input', 'test_text_input.c'],
  ['input-method-keyboard', 'test_input_method_keyboard.c'],
  ['input-popup', 'test_input_popup.c'],
  ['input-popup-scale', 'test_input_popup.c',
   {'E_WL_OUTPUT_SCALE': '2'}],
  ['privileges', 'test_privileges.c',
   {'PATH': meson.current_build_dir()}],
  ['client-fullscreen', 'test_client_fullscreen.c'],
  ['client-iconify', 'test_client_iconify.c',
   {'ELM_TRANSITION_DURATION_FACTOR': '4'}],
  ['internal-border', 'test_internal_border.c'],
  ['format-alpha', 'test_format_alpha.c'],
  ['dmabuf-feedback', 'test_dmabuf_feedback.c'],
  ['content-type', 'test_content_type.c'],
  ['virtual-output', 'test_virtual_output.c'],
  ['virtual-output-zones', 'test_virtual_output_zones.c'],
  ['input-inject', 'test_input_inject.c'],
  ['input-stamps', 'test_input_stamps.c'],
  ['input-ack', 'test_input_ack.c'],
  ['frame-listener', 'test_frame_listener.c'],
  ['frame-listener-zones', 'test_frame_listener_zones.c'],
  ['frame-release', 'test_frame_release.c'],
  ['frame-hold', 'test_frame_hold.c'],
  ['pointer-away', 'test_pointer_away.c'],
  ['pointer-cursor-stale', 'test_pointer_cursor_stale.c'],
  ['crash', 'test_crash.c'],
  ['crash-chained', 'test_crash.c', {'E_TEST_CRASH_CHAINED': '1'}],
  ['headless-fullscreen', 'test_headless_fullscreen.c'],
  ['headless-saver', 'test_headless_saver.c',
   {'ELM_TRANSITION_DURATION_FACTOR': '0.1'}],
  # Run from inside a session that draws with GL, or that started locked: E
  # draws with the engine the test asks for, and is not locked.
  ['engine-from-session', 'test_engine.c', {'E_COMP_ENGINE': 'gl'}],
  ['test-module-from-session', 'test_wl_test.c',
   {'E_DESKLOCK_LOCKED': 'locked'}],
  ['zone-restart', 'test_zone_restart.c', {'E_TEST_RESTART': '1'}],
  ['no-system-power', 'test_no_system_power.c', {'E_NO_SYSTEM_POWER': '1'}],
]
if config_h.has('HAVE_ECORE_APP_SCOPE')
  wl_protocol_tests += [
    ['app-scope', 'test_app_scope.c',
     {'PATH': e_test_scope_child_dir, 'XDG_DATA_DIRS': e_test_scope_data_dirs}],
  ]
endif

tk_src = files('e_wl_testkit.c')

wl_test_exes = {}
foreach t: wl_protocol_tests
  exe = executable('test_wl_' + t[0].underscorify(),
    [t[1], tk_src, test_proto_src],
    dependencies: [dependency('wayland-client')],
  )
  wl_test_exes += {t[0]: exe}
  env = wl_test_env
  if t.length() > 2
    env = environment({'E_TEST_COMPOSITOR': e_test_compositor})
    foreach k, v: t[2]
      if k == 'PATH'
        env.prepend(k, v)
      else
        env.set(k, v)
      endif
    endforeach
  endif
  test('wl-' + t[0],
    find_program('run-nested.sh'),
    args: [exe],
    env: env,
    timeout: 120,
  )
endforeach

# A session bus with no systemd user manager on it, as without systemd: the
# applications start all the same, in E's own cgroup.
dbus_run_session = find_program('dbus-run-session', required: false)
if config_h.has('HAVE_ECORE_APP_SCOPE') and dbus_run_session.found()
  no_manager_env = environment({'E_TEST_COMPOSITOR': e_test_compositor,
                                'E_TEST_SCOPE_EXPECT': 'none',
                                'XDG_DATA_DIRS': e_test_scope_data_dirs})
  no_manager_env.prepend('PATH', e_test_scope_child_dir)
  test('wl-app-scope-no-manager',
    dbus_run_session,
    args: ['--', files('run-nested.sh'), wl_test_exes['app-scope']],
    env: no_manager_env,
    timeout: 120,
  )
endif

# Tests that need E to draw with GL on a DRM render node, which run-gl.sh
# provides on E's headless backend and skips without. It tells the tests
# when the GPU is expected, so that E not using it fails them. gbm is only
# used to make the buffers of the dmabuf tests.
#
# They run one at a time: a GL canvas takes a few seconds to come up, and
# with many compositors starting together on a busy machine that can outlast
# the 10 seconds E's main loop watchdog allows, which exits E.
gl_env = environment()
gl_env.set('E_TEST_COMPOSITOR', e_test_compositor)
gl_env.set('E_TEST_GL_OFFSCREEN',
           config_h.has('HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN') ? '1' : '0')

run_gl = find_program('run-gl.sh')

# Every protocol test of the default suite, again on GL, so that the GL canvas
# is held to what the buffer canvas does: input, frames, outputs and clients.
# The canvas of a GL frame is a dmabuf, and the frame listener and a resized
# output work through it.
gl_offscreen = config_h.has('HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN') ? '1' : '0'
foreach t: wl_protocol_tests
  env = environment({'E_TEST_COMPOSITOR': e_test_compositor,
                     'E_TEST_GL_OFFSCREEN': gl_offscreen})
  if t.length() > 2
    foreach k, v: t[2]
      if k == 'PATH'
        env.prepend(k, v)
      else
        env.set(k, v)
      endif
    endforeach
  endif
  test('wl-' + t[0] + '-gl',
    run_gl,
    args: [wl_test_exes[t[0]]],
    env: env,
    suite: 'gl',
    is_parallel: false,
    timeout: 120,
  )
endforeach

dep_gbm = dependency('gbm', required: false)
# The modifier case of wl-capture-dmabuf allocates with the modifiers it is
# offered, which needs gbm_bo_create_with_modifiers2 (Mesa 21.3) and
# gbm_bo_get_fd_for_plane (Mesa 21.1); the other dmabuf tests do not.
capture_dmabuf_args = []
if dep_gbm.found() and cc.has_function('gbm_bo_create_with_modifiers2',
                                       prefix: '#include <gbm.h>', dependencies: dep_gbm) and \
   cc.has_function('gbm_bo_get_fd_for_plane', prefix: '#include <gbm.h>', dependencies: dep_gbm)
  capture_dmabuf_args = ['-DCK_GBM_MODIFIERS']
endif
# A capture offers dmabuf buffers only when E is built with an EFL that can
# render a canvas into a dmabuf: the tests of the ones it offers are not run
# without that.
capture_dmabuf_offered = config_h.has('HAVE_ECORE_EVAS_GL_DRM_TARGET')
dmabuf_exes = {}
if dep_gbm.found()
  foreach t : ['alpha', 'reuse', 'format_check']
    exe = executable('test_wl_dmabuf_' + t,
      ['test_dmabuf_' + t + '.c', tk_src, test_proto_src],
      dependencies: [dependency('wayland-client'), dep_gbm],
    )
    dmabuf_exes += {t: exe}
    test('wl-dmabuf-' + t.replace('_', '-'),
      run_gl,
      args: [exe],
      env: gl_env,
      suite: 'gl',
      is_parallel: false,
      timeout: 120,
    )
  endforeach
  # The capture tests of dmabuf frames, here and below, need that and a source
  # the GPU draws, which is the headless GL backend of the gl suite alone: the
  # default suite runs the program of wl-capture-dmabuf in its software mode,
  # to see that none is offered, and the wl suite's reason is at the nested
  # tests.
  window_dmabuf_args = capture_dmabuf_offered ? ['-DCK_CAPTURE_DMABUF'] : []
  test('wl-capture-window-dmabuf',
    run_gl,
    args: [executable('test_wl_capture_window_dmabuf',
      ['test_capture_window_dmabuf.c', tk_src, test_proto_src],
      c_args: window_dmabuf_args,
      dependencies: [dependency('wayland-client'), dep_gbm],
    )],
    env: gl_env,
    suite: 'gl',
    is_parallel: false,
    timeout: 120,
  )
  # A session on a source the GPU draws offers dmabuf buffers and fills them;
  # on the default suite, where nothing does, it offers none.
  capture_dmabuf_exe = executable('test_wl_capture_dmabuf',
    ['test_capture_dmabuf.c', tk_src, test_proto_src],
    c_args: capture_dmabuf_args,
    dependencies: [dependency('wayland-client'), dep_gbm],
  )
  if capture_dmabuf_offered
    # The window tests of the default suite again, with the buffers of the frames
    # dmabufs of the capturer's, which the GPU draws into: the same colours, in
    # the slack of the dither.
    gl_env_frames = environment()
    gl_env_frames.set('E_TEST_COMPOSITOR', e_test_compositor)
    gl_env_frames.set('E_TEST_GL_OFFSCREEN', gl_offscreen)
    gl_env_frames.set('E_TEST_CAPTURE_DMABUF', '1')
    foreach t: [['capture-window', 'test_capture_window.c'],
                ['capture-window-tree', 'test_capture_window_tree.c']]
      test('wl-' + t[0] + '-dmabuf-frames',
        run_gl,
        args: [executable('test_wl_' + t[0].underscorify() + '_dmabuf_frames',
          [t[1], tk_src, test_proto_src],
          c_args: ['-DCK_WITH_DMABUF'],
          dependencies: [dependency('wayland-client'), dep_gbm],
        )],
        env: gl_env_frames,
        suite: 'gl',
        is_parallel: false,
        timeout: 120,
      )
    endforeach
    # The output cases again with the frames dmabufs of the capturer's, and the
    # ones of the dmabuf frames alone: one buffer reused, three cycled, a session
    # of each kind, two outputs, and an output resized. The same executable is
    # the bench of the output (E_TEST_CAPTURE_ONLY=bench, by hand).
    output_dmabuf_exe = executable('test_wl_capture_output_dmabuf_frames',
      ['test_capture_output.c', tk_src, test_proto_src],
      c_args: ['-DCK_WITH_DMABUF'],
      dependencies: [dependency('wayland-client'), dep_gbm],
    )
    foreach variant: [['wl-capture-output-dmabuf-frames', {}],
                      ['wl-capture-output-resize-dmabuf-frames', {'E_TEST_CAPTURE_ONLY': 'resize'}]]
      env = environment({'E_TEST_COMPOSITOR': e_test_compositor,
                         'E_TEST_GL_OFFSCREEN': gl_offscreen,
                         'E_TEST_CAPTURE_DMABUF': '1'})
      foreach k, v: variant[1]
        env.set(k, v)
      endforeach
      test(variant[0],
        run_gl,
        args: [output_dmabuf_exe],
        env: env,
        suite: 'gl',
        is_parallel: false,
        timeout: 120,
      )
    endforeach
    test('wl-capture-dmabuf',
      run_gl,
      args: [capture_dmabuf_exe],
      env: gl_env,
      suite: 'gl',
      is_parallel: false,
      timeout: 120,
    )
  endif
  test('wl-capture-dmabuf-software',
    find_program('run-nested.sh'),
    args: [capture_dmabuf_exe, 'software'],
    env: wl_test_env,
    timeout: 120,
  )
endif

# The same tests with the E under test nested in another E, on its wl_wl
# backend, which run-wl-nested.sh sets up: the host is E on the headless
# backend with GL, as above, so these skip where the gl suite does. What the
# wl_wl backend does differently is covered here: its output and size come
# from the host, it draws with GL into a window of it, and it takes the
# dmabufs of its clients to the host. The tests inject their input in the
# E under test, as everywhere, with the pointer of the host out of the way.
#
# What is left out cannot work on that backend as the test is:
nested_excluded = {
  # A frame listener cannot read the pixels of a frame whose canvas is a window
  # of another compositor: there is no memory of E's to read, and no dmabuf.
  'frame-listener': 'pixels',
  'frame-listener-zones': 'pixels',
  'frame-release': 'pixels',
  'frame-hold': 'pixels',
  'headless-fullscreen': 'pixels',
  'headless-saver': 'pixels',
  'input-ack': 'pixels',
  # The size of the canvas is two thirds of the host's output, whatever
  # E_COMP_SIZE says: e_comp_canvas_init() reads it, and wl_wl then takes the
  # size from the host.
  'output-size': 'size',
  # The output is the host's and cannot be resized: e_comp_wl_virtual_output_set()
  # refuses at once, so what these two test is not reached.
  'virtual-output': 'output',
  'virtual-output-zones': 'output',
  # Resizes the output of the test, which is the host's.
  'capture-output-resize': 'output',
  # The canvas a capture draws a window on is a GL offscreen one beside the
  # main canvas. On the wl_wl backend the first one draws nothing, every
  # pixel black, and the next cannot be made: none is made, so every frame of
  # a window fails there, which capture-window-no-canvas checks.
  'capture-window': 'canvas',
  'capture-window-tree': 'canvas',
  # The host E is preloaded too, and its own configuration could be the one
  # whose sync is slowed.
  'config-save-slow-disk': 'preload',
}
nested_names = []
foreach t: wl_protocol_tests
  nested_names += t[0]
endforeach
foreach name, reason: nested_excluded
  if not nested_names.contains(name)
    error('nested_excluded names a test that is not in wl_protocol_tests: ' + name)
  endif
endforeach
nested_env_base = {'E_TEST_COMPOSITOR': e_test_compositor,
                   'E_TEST_GL_OFFSCREEN': gl_offscreen,
                   'E_TEST_GLOBALS': e_test_globals.full_path(),
                   'E_TEST_HOST_WARP': e_test_host_warp.full_path()}
# Tests for the E that is a window of another compositor, where the others
# cannot read the pixels of a frame.
# [name, the test whose program it is, or its source, its arguments]
nested_only = [['frame-damage', 'test_frame_damage.c', []],
               ['host-pointer', 'pointer-away', ['host']],
               ['capture-window-no-canvas', 'test_capture_window.c', ['no-canvas']]]
run_wl_nested = find_program('run-wl-nested.sh')
foreach t: nested_only
  if wl_test_exes.has_key(t[1])
    exe = wl_test_exes[t[1]]
  else
    exe = executable('test_wl_' + t[0].underscorify(),
      [t[1], tk_src, test_proto_src],
      dependencies: [dependency('wayland-client')],
    )
  endif
  test('wl-' + t[0] + '-nested',
    run_wl_nested,
    args: [exe] + t[2],
    env: environment(nested_env_base),
    depends: [e_test_globals, e_test_host_warp],
    suite: 'wl',
    is_parallel: false,
    timeout: 180,
  )
endforeach
foreach t: wl_protocol_tests
  if nested_excluded.has_key(t[0])
    continue
  endif
  env = environment(nested_env_base)
  if t.length() > 2
    foreach k, v: t[2]
      if k == 'PATH'
        env.prepend(k, v)
      else
        env.set(k, v)
      endif
    endforeach
  endif
  test('wl-' + t[0] + '-nested',
    run_wl_nested,
    args: [wl_test_exes[t[0]]],
    env: env,
    depends: [e_test_globals, e_test_host_warp],
    suite: 'wl',
    is_parallel: false,
    timeout: 180,
  )
endforeach
# The capture tests of dmabuf frames (wl-capture-dmabuf, wl-capture-window-dmabuf and
# the -dmabuf-frames variants) are not here: E offers dmabuf buffers only when its main
# canvas is a GL offscreen one, which the canvas of the wl_wl backend is not, so there is
# nothing for them to fill.
foreach t, exe: dmabuf_exes
  test('wl-dmabuf-' + t.replace('_', '-') + '-nested',
    run_wl_nested,
    args: [exe],
    env: environment(nested_env_base),
    depends: [e_test_globals, e_test_host_warp],
    suite: 'wl',
    is_parallel: false,
    timeout: 180,
  )
endforeach

# X clients of the compositor's own Xwayland, so the xwayland module is
# loaded as well, and the client speaks X through ecore_x. One program, run
# once per scenario.
if get_option('xwayland') and not config_h.has('HAVE_WAYLAND_ONLY')
  test_xwayland = executable('test_wl_xwayland',
    ['test_xwayland.c', tk_src, test_proto_src],
    dependencies: [dependency('wayland-client'), dep_ecore_x, dep_ecore],
  )
  foreach scenario: ['close', 'restore', 'early-map', 'paste-saved', 'keep-owner',
                     'double-copy', 'double-leave', 'copy-before-answer',
                     'take-while-saving', 'paste-while-saving', 'old-serial',
                     'copy-while-focused', 'watch-x', 'double-offer',
                     'paste-offer', 'paste-offer-focused']
    test('wl-xwayland-' + scenario,
      run_nested,
      args: [test_xwayland, scenario],
      env: environment({'E_TEST_COMPOSITOR': e_test_compositor,
                        'E_TEST_MODULE': 'wl_test,xwayland'}),
      timeout: 120,
    )
  endforeach
endif

# Real browsers, when installed: slow, and depending on programs this tree
# does not ship, so they have a suite of their own.
browser_run = meson.current_source_dir() / 'browser-run.sh'
test_browser = executable('test_wl_browser',
  ['test_browser.c', tk_src, test_proto_src],
  dependencies: [dependency('wayland-client')],
)
foreach b: ['firefox', 'chromium', 'brave']
  test('browser-' + b,
    run_nested,
    args: [test_browser, b, 'e-browser-probe'],
    env: {
      'E_TEST_COMPOSITOR': e_test_compositor,
      'E_TEST_APP': ' '.join([browser_run, b,
                              'file://' + meson.current_source_dir() / 'pages' / 'probe.html']),
      'E_TEST_APP_CHECK': ' '.join([browser_run, '--find', b]),
      'E_TEST_WAIT_SECONDS': '60',
    },
    suite: 'browser',
    timeout: 300,
  )
endforeach

test_browser_text_input = executable('test_wl_browser_text_input',
  ['test_browser_text_input.c', tk_src, test_proto_src],
  dependencies: [dependency('wayland-client')],
)
foreach b: ['firefox', 'chromium', 'brave']
  test('browser-text-input-' + b,
    run_nested,
    args: [test_browser_text_input, b],
    env: {
      'E_TEST_COMPOSITOR': e_test_compositor,
      'E_TEST_APP': ' '.join([browser_run, b,
                              'file://' + meson.current_source_dir() / 'pages' / 'textinput.html']),
      'E_TEST_APP_CHECK': ' '.join([browser_run, '--find', b]),
      'E_TEST_WAIT_SECONDS': '60',
    },
    suite: 'browser',
    timeout: 300,
  )
endforeach

fcitx5_run = meson.current_source_dir() / 'fcitx5-run.sh'
test('fcitx5',
  run_nested,
  args: [executable('test_wl_fcitx5',
    ['test_fcitx5.c', tk_src, test_proto_src],
    dependencies: [dependency('wayland-client')],
  )],
  env: {
    'E_TEST_COMPOSITOR': e_test_compositor,
    'E_TEST_APP': fcitx5_run,
    'E_TEST_APP_CHECK': ' '.join([fcitx5_run, '--find']),
    'E_TEST_WAIT_SECONDS': '60',
  },
  suite: 'im',
  timeout: 300,
)

test_browser_pinyin = executable('test_wl_browser_pinyin',
  ['test_browser_pinyin.c', tk_src, test_proto_src],
  dependencies: [dependency('wayland-client')],
)
foreach b: ['firefox', 'chromium', 'brave']
  test('browser-pinyin-' + b,
    run_nested,
    args: [test_browser_pinyin, b],
    env: {
      'E_TEST_COMPOSITOR': e_test_compositor,
      'E_TEST_APP': ' '.join([fcitx5_run, 'pinyin', '&', browser_run, b,
                              'file://' + meson.current_source_dir() / 'pages' / 'textinput.html']),
      'E_TEST_APP_CHECK': ' '.join([fcitx5_run, '--find', 'pinyin', '&&',
                                    browser_run, '--find', b]),
      'E_TEST_WAIT_SECONDS': '60',
    },
    suite: 'im',
    timeout: 300,
  )
endforeach
