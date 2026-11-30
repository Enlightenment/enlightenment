#!/bin/sh
# Run a Wayland client against a throwaway Enlightenment that draws with GL.
#
#   run-gl.sh <client> [args...]
#
# E runs on its wl backend, nested in a headless Weston of its own, so it
# needs a GPU but no display, and never touches the session it is run from.
# Exits 77, a skip, without Weston or a GPU.
#
# Otherwise as run-nested.sh, which starts E.

set -eu

if ! command -v weston >/dev/null 2>&1; then
    echo "run-gl.sh: skipped, weston is not installed" >&2
    exit 77
fi
if ! ls /dev/dri/renderD* >/dev/null 2>&1; then
    echo "run-gl.sh: skipped, no DRM render node" >&2
    exit 77
fi

# A short path: it holds a socket, whose name is limited to 108 bytes.
HOST=$(mktemp -d "${TMPDIR:-/tmp}/e-wl-host.XXXXXX")
chmod 0700 "$HOST"
unset DISPLAY WAYLAND_DISPLAY

XDG_RUNTIME_DIR="$HOST" weston --backend=headless --renderer=gl \
    --width=1536 --height=1152 --socket=host --idle-time=0 \
    >"$HOST/weston.log" 2>&1 &
WESTON_PID=$!

cleanup() {
    status=$?
    kill "$WESTON_PID" 2>/dev/null || :
    wait "$WESTON_PID" 2>/dev/null || :
    rm -rf "$HOST"
    exit $status
}
trap cleanup EXIT INT TERM

i=0
while [ ! -S "$HOST/host" ] && [ $i -lt 100 ]; do
    if ! kill -0 "$WESTON_PID" 2>/dev/null; then break; fi
    i=$((i + 1))
    sleep 0.1
done
if [ ! -S "$HOST/host" ] || ! grep -q 'Using GL renderer' "$HOST/weston.log"; then
    echo "run-gl.sh: skipped, weston has no GL renderer here" >&2
    cat "$HOST/weston.log" >&2
    exit 77
fi

E_TEST_BACKEND=wl E_COMP_ENGINE=gl WAYLAND_DISPLAY="$HOST/host" \
    E_TEST_GL_HOST="$HOST/host" \
    sh "$(dirname "$0")/run-nested.sh" "$@"
