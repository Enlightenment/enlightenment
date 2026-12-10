protos = [
  '@0@/unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml'.format(dir_wayland_protocols),
  '../../protocol/session-recovery.xml',
  '../../protocol/efl-aux-hints.xml',
  '../../protocol/action_route.xml',
  '../../protocol/efl-input-ack.xml',
  '@0@/unstable/xdg-foreign/xdg-foreign-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/xdg-foreign/xdg-foreign-unstable-v2.xml'.format(dir_wayland_protocols),
  '@0@/unstable/relative-pointer/relative-pointer-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml'.format(dir_wayland_protocols),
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
  '@0@/unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/primary-selection/primary-selection-unstable-v1.xml'.format(dir_wayland_protocols),
  '@0@/unstable/text-input/text-input-unstable-v3.xml'.format(dir_wayland_protocols),
  # not in wayland-protocols, vendored from wlroots
  '../../protocol/input-method-unstable-v2.xml',
  '../../protocol/virtual-keyboard-unstable-v1.xml',
]

proto_c = []
proto_h = []

foreach p: protos
  proto_h += gen_scanner_server.process(p)
  proto_c += gen_scanner_impl.process(p)
endforeach

gadget_loader_protos = [
  '../../protocol/action_route.xml',
  '../../protocol/e-gadget.xml',
]

wayland_proto_c = proto_c
wayland_proto_h = proto_h
