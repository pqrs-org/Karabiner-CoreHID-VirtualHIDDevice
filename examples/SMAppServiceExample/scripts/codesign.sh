#!/bin/bash

set -euo pipefail

readonly PATH=/bin:/sbin:/usr/bin:/usr/sbin
export PATH

code_sign_identity=$(bash "$(dirname "$0")/../../../scripts/get-codesign-identity.sh")

if [[ -z $code_sign_identity ]]; then
    echo "Skip codesign"
    exit 0
fi

exec codesign \
    --sign "$code_sign_identity" \
    --options runtime \
    --verbose \
    --force \
    build/Release/Karabiner-CoreHID-VirtualHIDDevice-SMAppServiceExample.app
