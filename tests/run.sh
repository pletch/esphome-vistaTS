#!/bin/sh
# Builds and runs the desktop tests. Needs a C++17 compiler and a copy of the honeywell-ecp-bus repo, beside
# this one or at $ECP_BUS.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
out=${TMPDIR:-/tmp}/vista-ts-tests
bus=${ECP_BUS:-$root/../honeywell-ecp-bus}/include
mkdir -p "$out/esphome"
# The sources include "esphome/components/...", as in an ESPHome build.
ln -sfn "$root/components" "$out/esphome/components"

build_and_run() {
  name=$1
  shift
  echo "== $name"
  ${CXX:-g++} -std=c++17 -Wall -Wextra -Wno-unused-parameter -O1 -I"$out" -I"$bus" "$here/$name.cpp" "$@" -o "$out/$name"
  "$out/$name"
}

build_and_run test_panel_decoder "$root/components/vista_touchscreen/panel_decoder.cpp"
build_and_run test_ha_state "$root/components/vista_ts_ha/ha_state.cpp"
build_and_run test_annunciator "$root/components/vista_ts_ui/annunciator.cpp"
build_and_run test_status_led
build_and_run test_weather "$root/components/vista_ts_ui/weather.cpp"
build_and_run test_aui_client "$root/components/vista_touchscreen/aui_client.cpp" \
  "$root/components/vista_touchscreen/event_text.cpp"

# Built, not run: replay_capture <capture.log> shows what the decoder makes of a real session.
${CXX:-g++} -std=c++17 -O1 -Wall -Wextra -Wno-unused-parameter -I"$out" -I"$bus" "$here/replay_capture.cpp" \
  "$root/components/vista_touchscreen/panel_decoder.cpp" -o "$out/replay_capture"
echo "== replay_capture built: $out/replay_capture <capture.log>"
