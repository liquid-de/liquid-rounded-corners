#!/usr/bin/env bash
# Start a nested KWin (in a window) that loads the freshly built plugin, with an isolated config.
# Then open test windows in it, e.g.:
#   WAYLAND_DISPLAY=liquidcorners-test XDG_CONFIG_HOME=test/cfg-home XDG_DATA_HOME=test/data-home konsole &
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
export XDG_CONFIG_HOME="$here/test/cfg-home"
export XDG_DATA_HOME="$here/test/data-home"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
cp "$here/test/cfg/kwinrc" "$here/test/cfg/konsolerc" "$XDG_CONFIG_HOME/"
cp -r "$here/test/data/." "$XDG_DATA_HOME/"
export QT_PLUGIN_PATH="$here/build/plugins:${QT_PLUGIN_PATH:-/usr/lib/qt6/plugins}"
export QT_LOGGING_RULES="kwin_effect_liquidroundedcorners.debug=true"
exec kwin_wayland --socket liquidcorners-test --no-lockscreen --width 1400 --height 900 \
    "qml6 $here/test/scene.qml" "$@"
