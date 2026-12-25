#!/bin/sh
set -eu

cd /src
export E2E_BUILD_DIR=/src/build
export E2E_ROOT_DEV=/src/build/root_dev
export E2E_BINARY=/src/build/sdrpp
export LD_LIBRARY_PATH=/src/build:/src/build/core:/src/build/root_dev/inst/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export LIBGL_ALWAYS_SOFTWARE=1

SDRPP_DISPLAY=${SDRPP_DISPLAY:-:99}
. /src/scripts/xvfb.sh
trap stop_xvfb EXIT
trap 'exit 143' INT TERM
start_xvfb
export DISPLAY="$SDRPP_DISPLAY"
if [ "$#" -gt 0 ] && [ "${1%.py}" != "$1" ]; then
  python3 "$@"
else
  python3 /src/e2e/e2e_common.py "$@"
fi
