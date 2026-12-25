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
/src/build/sdrpp -r /config --http "$SDRPP_HTTP_PORT"
