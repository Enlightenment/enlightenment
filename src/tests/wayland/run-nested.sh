#!/bin/sh
# Run a Wayland client against a throwaway Enlightenment compositor.
#
#   run-nested.sh <client> [args...]
#
# Environment:
#   E_TEST_COMPOSITOR  the build's e-test-compositor script (required; meson
#                      test sets it)
#   E_TEST_BACKEND   buffer (default) | x11 | wl        -- see E_WL_FORCE
#   E_TEST_TIMEOUT   seconds to wait for E's socket (default 20)
#   E_TEST_KEEP      set to 1 to keep the temp dir and print E's log path
#   E_TEST_APP       a program the test did not write, run in the session
#                    before the client, with HOME and E_TEST_RUNDIR set to the
#                    temp dir
#   E_TEST_APP_CHECK a command that fails when that program is not
#                    installed, which makes the test a skip (77)
#   WAYLAND_DEBUG    passed through to the client
#
# The client gets E_TEST_PID, the compositor's pid: Xwayland's lock file names
# it, and that is how a test finds the X display of its own compositor.
#
# Exits with the client's exit status, or 1 if the compositor never came up.
#
# The compositor gets a private XDG_RUNTIME_DIR, so it owns the only socket
# in it. E picks its socket name itself and never exports WAYLAND_DISPLAY, so
# the name has to be discovered, and a directory of its own turns that into an
# unambiguous glob.

set -eu

if [ $# -lt 1 ]; then
    echo "usage: $0 <client> [args...]" >&2
    exit 2
fi

COMPOSITOR=${E_TEST_COMPOSITOR:-}
if [ -z "$COMPOSITOR" ] || [ ! -f "$COMPOSITOR" ]; then
    echo "run-nested.sh: E_TEST_COMPOSITOR is unset or missing: '$COMPOSITOR'" >&2
    echo "run-nested.sh: it is <builddir>/src/tests/e-test-compositor" >&2
    exit 2
fi
TIMEOUT=${E_TEST_TIMEOUT:-20}

if [ -n "${E_TEST_APP_CHECK:-}" ] && ! sh -c "$E_TEST_APP_CHECK" >/dev/null 2>&1; then
    echo "run-nested.sh: skipped, '$E_TEST_APP_CHECK' failed" >&2
    exit 77
fi

RUNDIR=$(mktemp -d "${TMPDIR:-/tmp}/e-wl-test.XXXXXX")
chmod 0700 "$RUNDIR"

E_PID=""
E_LOG="$RUNDIR/enlightenment.log"

# Every process still living in our private runtime dir, found by its HOME.
#
# E's helpers (efreetd and friends) detach into a session of their own, so
# they survive both the compositor and its process group. They do exit on
# their own, but slowly, and on the way out they recreate the cache tree we
# are trying to delete. The path is a fresh mktemp -d, so matching HOME
# against it cannot hit anything else.
#
# Prints the count; kills with $1 first if given.
procs_in_rundir() {
    pids=$(grep -lzxF "HOME=$RUNDIR" /proc/[0-9]*/environ 2>/dev/null |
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

# Removes a directory from a process of its own, as this script may be killed
# before it has done it: the compositor takes a moment to be gone once it was
# killed, and a SIGKILL that follows the SIGTERM by half a second is not
# waited for. It gives up after ten seconds.
remove_later() {
    setsid sh -c 'i=0; while [ -d "$1" ] && [ $i -lt 100 ]; do
        rm -rf "$1" 2>/dev/null; i=$((i + 1)); [ -d "$1" ] && sleep 0.1; done' \
        sh "$1" >/dev/null 2>&1 &
}

# Set when a signal ended the run: whoever sent it, meson on a timeout or the
# user, may follow it with a SIGKILL half a second later, which the compositor
# in its session of its own would outlive, so it is not given time to quit.
ABORT=""

cleanup() {
    status=$?
    # A second signal, from whoever sent the first, must not cut this short.
    trap '' INT TERM
    if [ -n "$ABORT" ] && [ -n "${CLIENT_PID:-}" ]; then
        kill -KILL "$CLIENT_PID" 2>/dev/null || :
    fi
    if [ -n "$E_PID" ] && kill -0 "$E_PID" 2>/dev/null; then
        if [ -n "$ABORT" ]; then
            kill -KILL "-$E_PID" 2>/dev/null || :
            [ "${E_TEST_KEEP:-0}" = "1" ] || remove_later "$RUNDIR"
        else
            kill -TERM "-$E_PID" 2>/dev/null || :
            i=0
            while [ $i -lt 20 ] && kill -0 "$E_PID" 2>/dev/null; do
                i=$((i + 1))
                sleep 0.1
            done
            kill -KILL "-$E_PID" 2>/dev/null || :
        fi
        wait "$E_PID" 2>/dev/null || :
    fi

    # Wait for the stragglers before deleting anything, or they put it back.
    if [ -n "$ABORT" ]; then
        procs_in_rundir KILL >/dev/null
    else
        procs_in_rundir TERM >/dev/null
        i=0
        while [ $i -lt 50 ] && [ "$(procs_in_rundir)" != "0" ]; do
            i=$((i + 1))
            sleep 0.1
        done
        procs_in_rundir KILL >/dev/null
    fi

    if [ "${E_TEST_KEEP:-0}" = "1" ]; then
        echo "run-nested.sh: kept $RUNDIR (compositor log: $E_LOG)" >&2
    else
        # Trust that the directory is gone, not rm's exit status: a helper
        # winding down can recreate part of it right after a successful rm.
        # Never let the tidy-up decide the exit status either.
        i=0
        while [ $i -lt 20 ] && [ -d "$RUNDIR" ]; do
            rm -rf "$RUNDIR" 2>/dev/null || :
            i=$((i + 1))
            [ -d "$RUNDIR" ] && sleep 0.1
        done
        if [ -d "$RUNDIR" ]; then
            echo "run-nested.sh: could not remove $RUNDIR" >&2
        fi
    fi
    exit $status
}
trap cleanup EXIT
trap 'ABORT=1; exit 143' INT TERM

# E_TEST_ALLOW_UNCONFIGURED_BUFFER stays unset: these tests follow xdg-shell
# and must not be able to hide behind the wlcs relaxation.
#
# A process group of its own, so the compositor and whatever it forks go down
# together. A background job of a non-interactive shell is never a group
# leader, so setsid does not fork and $! is the compositor's pid. Where
# setpriv is there, the compositor is also killed when this script is, which
# nothing else does for it if the script is killed and cannot clean up.
if command -v setpriv >/dev/null 2>&1; then
    setsid setpriv --pdeathsig KILL sh "$COMPOSITOR" "$RUNDIR" >"$E_LOG" 2>&1 &
else
    setsid sh "$COMPOSITOR" "$RUNDIR" >"$E_LOG" 2>&1 &
fi
E_PID=$!

SOCKET=""
elapsed=0
while [ "$elapsed" -lt "$((TIMEOUT * 10))" ]; do
    if ! kill -0 "$E_PID" 2>/dev/null; then
        echo "run-nested.sh: compositor exited before creating a socket" >&2
        echo "--- $E_LOG ---" >&2
        cat "$E_LOG" >&2 || :
        exit 1
    fi
    for s in "$RUNDIR"/wayland-*; do
        [ -S "$s" ] || continue
        SOCKET=$(basename "$s")
        break
    done
    [ -n "$SOCKET" ] && break
    sleep 0.1
    elapsed=$((elapsed + 1))
done

if [ -z "$SOCKET" ]; then
    echo "run-nested.sh: no wayland socket in $RUNDIR after ${TIMEOUT}s" >&2
    echo "--- $E_LOG ---" >&2
    cat "$E_LOG" >&2 || :
    exit 1
fi

# Its HOME is the temp dir, so the cleanup above finds all its processes.
if [ -n "${E_TEST_APP:-}" ]; then
    XDG_RUNTIME_DIR="$RUNDIR" WAYLAND_DISPLAY="$SOCKET" HOME="$RUNDIR" \
        E_TEST_RUNDIR="$RUNDIR" sh -c "$E_TEST_APP" >"$RUNDIR/app.log" 2>&1 &
fi

# In the background, and waited for, so that a signal is handled at once and
# not when the client has finished.
set +e
XDG_RUNTIME_DIR="$RUNDIR" WAYLAND_DISPLAY="$SOCKET" E_TEST_PID="$E_PID" \
    E_TEST_PRIVILEGES_DIR="$RUNDIR/.e/e/wayland-privileges" "$@" &
CLIENT_PID=$!
wait "$CLIENT_PID"
client_status=$?
set -e

if [ $client_status -ne 0 ]; then
    echo "run-nested.sh: client '$1' exited $client_status" >&2
    if [ -s "$RUNDIR/app.log" ]; then
        echo "--- app log (end) ---" >&2
        tail -40 "$RUNDIR/app.log" >&2 || :
    fi
    echo "--- compositor log ---" >&2
    cat "$E_LOG" >&2 || :
fi

exit $client_status
