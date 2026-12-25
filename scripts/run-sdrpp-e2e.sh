#!/bin/sh
set -eu

cd /src
export E2E_BUILD_DIR=/src/build
export E2E_ROOT_DEV=/src/build/root_dev
export E2E_BINARY=/src/build/sdrpp
export LD_LIBRARY_PATH=/src/build:/src/build/core:/src/build/root_dev/inst/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export LIBGL_ALWAYS_SOFTWARE=1

SDRPP_DISPLAY=${SDRPP_DISPLAY:-:99}
XVFB_PID=
if ! xdpyinfo -display "$SDRPP_DISPLAY" >/dev/null 2>&1; then
  DISPLAY_NUM=${SDRPP_DISPLAY#:}
  rm -f "/tmp/.X${DISPLAY_NUM}-lock" "/tmp/.X11-unix/X${DISPLAY_NUM}"
  Xvfb "$SDRPP_DISPLAY" -screen 0 1280x800x24 -nolisten tcp &
  XVFB_PID=$!
fi
trap 'if [ -n "$XVFB_PID" ]; then kill "$XVFB_PID" 2>/dev/null || true; fi' EXIT
trap 'exit 143' INT TERM
export DISPLAY="$SDRPP_DISPLAY"
sleep 1
if [ "$#" -gt 0 ] && [ "${1%.py}" != "$1" ]; then
  python3 "$@"
else
  python3 /src/e2e/e2e_common.py "$@"
fi
