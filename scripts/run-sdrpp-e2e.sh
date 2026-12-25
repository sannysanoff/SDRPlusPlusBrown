#!/bin/sh
set -eu

cd /src
export E2E_BUILD_DIR=/src/build
export E2E_ROOT_DEV=/src/build/root_dev
export E2E_BINARY=/src/build/sdrpp
export LD_LIBRARY_PATH=/src/build:/src/build/core:/src/build/root_dev/inst/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export LIBGL_ALWAYS_SOFTWARE=1

SDRPP_DISPLAY=${SDRPP_DISPLAY:-:99}
Xvfb "$SDRPP_DISPLAY" -screen 0 1280x800x24 -nolisten tcp &
export DISPLAY="$SDRPP_DISPLAY"
sleep 1
if [ "$#" -gt 0 ] && [ "${1%.py}" != "$1" ]; then
  exec python3 "$@"
fi
exec python3 /src/e2e/e2e_common.py "$@"
