# Test-only module. Never built unless -Dtests=true, so a release build
# cannot ship it. It needs an X server to publish to.
if get_option('tests') != true or config_h.has('HAVE_WAYLAND_ONLY')
  disable = true
else
  src = files(
    'e_mod_main.c'
  )

  no_icon = true
endif
