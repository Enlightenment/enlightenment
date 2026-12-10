#!/bin/sh
# Check the data that routes screen cast to xdg-desktop-portal-wlr.
#
#   check-capture-data.sh <build dir> <expected Exec path>
#
# The portal's .desktop file is generated, so it is read from the build dir,
# and its Exec= must be the path the build was given or found.
# The portal configuration is installed as it is written, so it is read from
# the source tree next to this script.

set -eu

if [ $# -ne 2 ]; then
    echo "usage: $0 <build dir> <expected Exec path>" >&2
    exit 2
fi

HERE=$(cd "$(dirname "$0")" && pwd)
EXEC=$2
DESKTOP=$1/data/wayland-privileges/xdg-desktop-portal-wlr.desktop
CONF=$HERE/../../data/xdg-desktop-portal/enlightenment-portals.conf
fail=0

if [ ! -f "$DESKTOP" ]; then
    echo "check-capture-data: $DESKTOP is missing" >&2
    exit 1
fi
if [ ! -f "$CONF" ]; then
    echo "check-capture-data: $CONF is missing" >&2
    exit 1
fi

if ! grep -qxF "Exec=$EXEC" "$DESKTOP"; then
    echo "check-capture-data: $DESKTOP does not have Exec=$EXEC" >&2
    fail=1
fi
if ! grep -q '^X-Enlightenment-Wayland-Privileges=.*screen_capture;' "$DESKTOP"; then
    echo "check-capture-data: $DESKTOP does not grant screen_capture;" >&2
    fail=1
fi
if ! grep -qx 'default=gtk;\*' "$CONF"; then
    echo "check-capture-data: $CONF does not search the other backends after gtk" >&2
    fail=1
fi
if ! grep -qx 'org.freedesktop.impl.portal.ScreenCast=wlr' "$CONF"; then
    echo "check-capture-data: $CONF does not route ScreenCast to wlr" >&2
    fail=1
fi

exit $fail
