#!/bin/bash

set -euo pipefail

daemon_app=Karabiner-CoreHID-VirtualHIDDevice-Daemon.app
helpers="$TARGET_BUILD_DIR/$CONTENTS_FOLDER_PATH/Helpers"

mkdir -p "$helpers"
rm -rf "$helpers/$daemon_app"
ditto "$SRCROOT/build/daemon/$daemon_app" "$helpers/$daemon_app"
