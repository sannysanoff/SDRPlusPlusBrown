#!/bin/sh

XVFB_PID=

xvfb_probe() {
  xdpyinfo -display "$SDRPP_DISPLAY" >/dev/null 2>&1
}

xvfb_stale() {
  lock=$1
  socket=$2
  if [ -f "$lock" ]; then
    pid=$(tr -d '[:space:]' < "$lock")
    case "$pid" in
      ''|*[!0-9]*) return 1 ;;
    esac
    if kill -0 "$pid" 2>/dev/null; then
      return 1
    fi
  fi
  if [ -e "$socket" ] && [ ! -S "$socket" ]; then
    return 1
  fi
  if [ -S "$socket" ]; then
    command -v fuser >/dev/null 2>&1 || return 1
    if fuser "$socket" >/dev/null 2>&1; then
      return 1
    else
      status=$?
      [ "$status" -eq 1 ] || return 1
    fi
  fi
  return 0
}

start_xvfb() {
  if xvfb_probe; then
    return 0
  fi
  display_num=${SDRPP_DISPLAY#:}
  lock="/tmp/.X${display_num}-lock"
  socket="/tmp/.X11-unix/X${display_num}"
  # A failed probe is not staleness proof; preserve files unless both checks pass.
  if ! xvfb_stale "$lock" "$socket"; then
    printf 'Display %s is not proven stale; lock and socket left untouched\n' "$SDRPP_DISPLAY" >&2
    return 1
  fi
  rm -f "$lock" "$socket"
  Xvfb "$SDRPP_DISPLAY" -screen 0 1280x800x24 -nolisten tcp &
  XVFB_PID=$!
  attempts=0
  while [ "$attempts" -lt 50 ]; do
    if xvfb_probe; then
      return 0
    fi
    if ! kill -0 "$XVFB_PID" 2>/dev/null; then
      wait "$XVFB_PID" 2>/dev/null || true
      printf 'Xvfb failed to start on %s\n' "$SDRPP_DISPLAY" >&2
      return 1
    fi
    sleep 0.1
    attempts=$((attempts + 1))
  done
  printf 'Xvfb did not become ready on %s\n' "$SDRPP_DISPLAY" >&2
  return 1
}

stop_xvfb() {
  if [ -n "${XVFB_PID:-}" ]; then
    kill "$XVFB_PID" 2>/dev/null || true
    wait "$XVFB_PID" 2>/dev/null || true
    XVFB_PID=
  fi
}
