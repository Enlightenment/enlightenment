# Test-only module. Never built unless -Dtests=true, so a release build
# cannot ship it, and never installed: e-test-compositor stages it for the
# tests. It needs an X server to publish to.
if get_option('tests') != true or config_h.has('HAVE_WAYLAND_ONLY')
  disable = true
else
  src = files(
    'e_mod_main.c'
  )

  no_icon = true
  test_only = true
endif
