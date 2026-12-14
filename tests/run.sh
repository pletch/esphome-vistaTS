#!/bin/sh
# Builds and runs the desktop tests. Needs only a C++17 compiler.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
out=${TMPDIR:-/tmp}/vista-ts-tests
mkdir -p "$out/esphome"
# The sources include "esphome/components/...", as in an ESPHome build.
ln -sfn "$root/components" "$out/esphome/components"
${CXX:-g++} -std=c++17 -Wall -Wextra -Wno-unused-parameter -O1 -I"$out" \
  "$here/test_panel_decoder.cpp" "$root/components/vista_touchscreen/panel_decoder.cpp" \
  -o "$out/test_panel_decoder"
"$out/test_panel_decoder"
