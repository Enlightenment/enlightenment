#!/bin/sh
# Run a Wayland client against a throwaway Enlightenment that draws with GL.
#
#   run-gl.sh <client> [args...]
#
# E runs on its headless buffer backend with E_TEST_COMP_ENGINE=gl, so its
# canvas is drawn by the GPU on a DRM render node: it needs a GPU but no
# display and no other compositor, and never touches the session it is run
# from.
#
# Exits 77, a skip, when that cannot work here: this E was built against an
# EFL that cannot draw on a render node (E_TEST_GL_OFFSCREEN is not 1, which
# meson sets), or there is no render node this user can open. Past that point
# E_TEST_GL tells the client the GPU is expected, so E drawing without it is
# a failure of the test and not a reason to skip: E_TEST_ENGINE names the
# engine E has to report, and every test fails if it reports another.
#
# Otherwise as run-nested.sh, which starts E.
#
# "run-gl.sh --check" only decides whether this machine can run them: it
# exits 0 if so and 77 if not, which is what run-wl-nested.sh asks.

set -eu

if [ "${E_TEST_GL_OFFSCREEN:-0}" != "1" ]; then
    echo "run-gl.sh: skipped, EFL cannot draw on a render node without a display" >&2
    exit 77
fi

found=0
for node in /dev/dri/renderD*; do
    if [ -r "$node" ] && [ -w "$node" ]; then
        found=1
        break
    fi
done
if [ "$found" != "1" ]; then
    echo "run-gl.sh: skipped, no DRM render node to open" >&2
    exit 77
fi

if [ "${1:-}" = "--check" ]; then
    exit 0
fi

unset DISPLAY WAYLAND_DISPLAY
E_TEST_ENGINE=gl_drm E_TEST_BACKEND=buffer E_TEST_COMP_ENGINE=gl E_TEST_GL=1 \
    exec sh "$(dirname "$0")/run-nested.sh" "$@"
