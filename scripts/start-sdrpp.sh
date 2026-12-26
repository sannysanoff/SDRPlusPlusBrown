#!/bin/sh
set -eu

export LD_LIBRARY_PATH=/src/build:/src/build/core:/src/build/root_dev/inst/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export LIBGL_ALWAYS_SOFTWARE=1
SDRPP_HTTP_PORT=${SDRPP_HTTP_PORT:-8085}
SDRPP_DISPLAY=${SDRPP_DISPLAY:-:99}

mkdir -p /config
if [ ! -f /config/config.json ]; then
  cp /src/docker/sdrpp-config.json /config/config.json
fi
if [ ! -f /config/file_source_config.json ]; then
  cp /src/docker/file_source_config.json /config/file_source_config.json
fi

. /src/scripts/xvfb.sh
trap stop_xvfb EXIT
trap 'exit 143' INT TERM
start_xvfb
export DISPLAY="$SDRPP_DISPLAY"
/src/build/sdrpp -r /config --http "$SDRPP_HTTP_PORT"
