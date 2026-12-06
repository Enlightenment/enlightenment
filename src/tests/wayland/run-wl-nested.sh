#!/bin/sh
# Run a Wayland client against a throwaway Enlightenment that is nested in
# another one: the wl_wl backend, with GL.
#
#   run-wl-nested.sh <client> [args...]
#
# The host is E on its headless backend, drawing with GL on a DRM render
# node, as run-gl.sh runs it. The E under test, on the wl_wl backend, opens
# a window on the host and draws in it with GL, and the client talks to that
# one. Nothing here touches the session it is run from: the host has a
# private runtime directory and no display.
#
# Exits 77, a skip, exactly when run-gl.sh does. Past that, E_TEST_GL tells
# the client that the GPU is expected, and E_TEST_ENGINE which engine the E
# under test has to report, so that its falling back to the software engine
# fails every test.
#
# Environment:
#   E_TEST_COMPOSITOR  the build's e-test-compositor script (required)
#   E_TEST_GLOBALS     the e_test_globals program, to wait for the host to
#                      offer dmabuf, which the E under test needs to draw
#                      with GL; without it the wait is skipped
#   E_TEST_HOST_WARP   the e_test_host_warp program, to move the pointer of
#                      the host out of the way of the window of the E under
#                      test, and to the tests that move it over the window
#   E_TEST_TIMEOUT     seconds to wait for each compositor's socket
#   E_TEST_KEEP        set to 1 to keep the directories of both compositors,
#                      also when a signal ended the run, and print them
# The client gets E_TEST_HOST_DISPLAY, the socket of the host, and
# E_TEST_HOST_WARP, as it can move the pointer of the host with it.
#
# The host does not get the environment of the test: it is started with
# what is named below and nothing else, so that what a test sets for the E
# under test, such as E_WL_OUTPUT_SCALE or E_TEST_MODULE, does not change
# it. The canvas of the host is 1536x1152, so that the window of the E under
# test is its default 1024x768, two thirds of the output it is shown on.
#
# A signal ends the run at once and takes the host with it: meson follows
# its SIGTERM with a SIGKILL half a second later, and the host is in a
# session of its own, which that does not reach.
#
# Otherwise as run-nested.sh, which starts the E under test.

set -eu

if [ $# -lt 1 ]; then
    echo "usage: $0 <client> [args...]" >&2
    exit 2
fi

sh "$(dirname "$0")/run-gl.sh" --check

COMPOSITOR=${E_TEST_COMPOSITOR:-}
if [ -z "$COMPOSITOR" ] || [ ! -f "$COMPOSITOR" ]; then
    echo "run-wl-nested.sh: E_TEST_COMPOSITOR is unset or missing: '$COMPOSITOR'" >&2
    exit 2
fi
TIMEOUT=${E_TEST_TIMEOUT:-30}

# A short path: it holds a socket, whose name is limited to 108 bytes.
HOST=$(mktemp -d "${TMPDIR:-/tmp}/e-wl-host.XXXXXX")
chmod 0700 "$HOST"
HOST_PID=""
INNER_PID=""
ABORT=""

# Removes a directory from a process of its own, as this script may be killed
# before it has done it: see run-nested.sh.
remove_later() {
    setsid sh -c 'i=0; while [ -d "$1" ] && [ $i -lt 100 ]; do
        rm -rf "$1" 2>/dev/null; i=$((i + 1)); [ -d "$1" ] && sleep 0.1; done' \
        sh "$1" >/dev/null 2>&1 &
}

# Every process still living in the host's directory, found by its HOME, as
# run-nested.sh finds the helpers of E that detach from its process group.
procs_in_host() {
    pids=$(grep -lzxF "HOME=$HOST" /proc/[0-9]*/environ 2>/dev/null |
           sed 's#/proc/\([0-9]*\)/environ#\1#') || :
    n=0
    for pid in $pids; do
        if [ -n "${1:-}" ]; then
            kill "-$1" "$pid" 2>/dev/null || :
        fi
        n=$((n + 1))
    done
    echo "$n"
}

cleanup() {
    status=$?
    # A second signal, from whoever sent the first, must not cut this short.
    trap '' INT TERM
    # The host first, before anything waits for anything.
    if [ -n "$HOST_PID" ] && kill -0 "$HOST_PID" 2>/dev/null; then
        if [ -n "$ABORT" ]; then
            kill -KILL "-$HOST_PID" 2>/dev/null || :
            [ "${E_TEST_KEEP:-0}" = "1" ] || remove_later "$HOST"
        else
            kill -TERM "-$HOST_PID" 2>/dev/null || :
        fi
    fi
    if [ -n "$ABORT" ] && [ -n "$INNER_PID" ]; then
        kill -TERM "$INNER_PID" 2>/dev/null || :
        wait "$INNER_PID" 2>/dev/null || :
    fi
    if [ -n "$HOST_PID" ]; then
        i=0
        while [ $i -lt 20 ] && kill -0 "$HOST_PID" 2>/dev/null; do
            i=$((i + 1))
            sleep 0.1
        done
        kill -KILL "-$HOST_PID" 2>/dev/null || :
        wait "$HOST_PID" 2>/dev/null || :
    fi
    if [ -n "$ABORT" ]; then
        procs_in_host KILL >/dev/null
    else
        procs_in_host TERM >/dev/null
        i=0
        while [ $i -lt 50 ] && [ "$(procs_in_host)" != "0" ]; do
            i=$((i + 1))
            sleep 0.1
        done
        procs_in_host KILL >/dev/null
    fi
    if [ "${E_TEST_KEEP:-0}" = "1" ]; then
        echo "run-wl-nested.sh: kept $HOST (host log: $HOST/enlightenment.log)" >&2
    else
        i=0
        while [ $i -lt 20 ] && [ -d "$HOST" ]; do
            rm -rf "$HOST" 2>/dev/null || :
            i=$((i + 1))
            [ -d "$HOST" ] && sleep 0.1
        done
    fi
    exit $status
}
trap cleanup EXIT
trap 'ABORT=1; exit 143' INT TERM

unset DISPLAY WAYLAND_DISPLAY

# Starts the host, with the environment: a list of names, which is the point:
# the test's own, which E and the scripts read, such as E_WL_OUTPUT_SCALE or
# E_TEST_MODULE, would change the host, and a list that is not explicit
# collects whatever else a developer has set. It has what the scripts and E
# need to run, and what a developer needs of the two compositors alike: the
# variables that choose the GPU, which the E under test also sees and the
# two must agree on, a preload and the sanitizer options, and the log levels
# of EFL, to debug the host. What E_TEST_BACKEND, E_TEST_MODULE,
# E_TEST_COMP_ENGINE and E_TEST_ARGS mean is e-test-compositor's, and
# E_COMP_SIZE and E_NO_DBUS_SESSION (it has no session bus of its own to
# start, and none of the user's to use) are E's. A function, so that the arguments of the
# script are not the ones it builds.
start_host() {
    set -- PATH="$PATH" E_NO_DBUS_SESSION=1 E_TEST_BACKEND=buffer \
        E_TEST_MODULE=wl_test \
        E_TEST_COMP_ENGINE=gl E_COMP_SIZE=1536x1152
    for name in LD_LIBRARY_PATH LD_PRELOAD TMPDIR LANG LC_ALL MALLOC_PERTURB_ \
                DRI_PRIME ASAN_OPTIONS UBSAN_OPTIONS LSAN_OPTIONS; do
        eval "value=\${$name:-}"
        [ -n "$value" ] && set -- "$@" "$name=$value"
    done
    for name in $(env | sed -n 's/^\(\(MESA\|LIBGL\|EGL\|GBM\|__EGL\|__GLX\|__NV\|EINA_LOG\)_[A-Za-z0-9_]*\)=.*/\1/p'); do
        eval "value=\${$name}"
        set -- "$@" "$name=$value"
    done

    # A process group of its own, so that the host and what it forks go down
    # together, and, where setpriv is there, killed with this script.
    if command -v setpriv >/dev/null 2>&1; then
        env -i "$@" setsid setpriv --pdeathsig KILL sh "$COMPOSITOR" "$HOST" \
            >"$HOST/enlightenment.log" 2>&1 &
    else
        env -i "$@" setsid sh "$COMPOSITOR" "$HOST" \
            >"$HOST/enlightenment.log" 2>&1 &
    fi
}
start_host
HOST_PID=$!

host_dead() {
    echo "run-wl-nested.sh: the host exited: $1" >&2
    cat "$HOST/enlightenment.log" >&2 || :
    exit 1
}

SOCKET=""
elapsed=0
while [ "$elapsed" -lt "$((TIMEOUT * 10))" ]; do
    kill -0 "$HOST_PID" 2>/dev/null || host_dead "before creating a socket"
    for s in "$HOST"/wayland-*; do
        [ -S "$s" ] || continue
        SOCKET=$s
        break
    done
    [ -n "$SOCKET" ] && break
    sleep 0.1
    elapsed=$((elapsed + 1))
done
if [ -z "$SOCKET" ]; then
    echo "run-wl-nested.sh: no host socket in $HOST after ${TIMEOUT}s" >&2
    cat "$HOST/enlightenment.log" >&2 || :
    exit 1
fi

# E sets dmabuf up a little after its socket is there, and the E under test
# draws with GL only if the host has it by the time it connects.
if [ -n "${E_TEST_GLOBALS:-}" ]; then
    elapsed=0
    until WAYLAND_DISPLAY=$SOCKET "$E_TEST_GLOBALS" 2>/dev/null |
          grep -q '^zwp_linux_dmabuf_v1'; do
        kill -0 "$HOST_PID" 2>/dev/null || host_dead "before it offered dmabuf"
        elapsed=$((elapsed + 1))
        if [ "$elapsed" -ge "$((TIMEOUT * 10))" ]; then
            echo "run-wl-nested.sh: the host never offered dmabuf" >&2
            cat "$HOST/enlightenment.log" >&2 || :
            exit 1
        fi
        sleep 0.1
    done
fi

# The pointer of the host starts in the middle of its screen, over the window
# of the E under test, which would then get the motion and the focus of a
# pointer of its own next to what the tests inject: put it in the corner.
if [ -n "${E_TEST_HOST_WARP:-}" ]; then
    if ! WAYLAND_DISPLAY=$SOCKET "$E_TEST_HOST_WARP" 1535 1151; then
        echo "run-wl-nested.sh: the pointer of the host could not be moved" >&2
        cat "$HOST/enlightenment.log" >&2 || :
        exit 1
    fi
fi

# In the background, and waited for, so that a signal is handled at once.
WAYLAND_DISPLAY=$SOCKET E_TEST_HOST_DISPLAY=$SOCKET E_TEST_ENGINE=wayland_egl \
    E_TEST_BACKEND=wl E_TEST_COMP_ENGINE=gl E_TEST_GL=1 \
    sh "$(dirname "$0")/run-nested.sh" "$@" &
INNER_PID=$!
set +e
wait "$INNER_PID"
status=$?
set -e
INNER_PID=""

if [ $status -ne 0 ]; then
    echo "--- host log ---" >&2
    cat "$HOST/enlightenment.log" >&2 || :
fi
exit $status
