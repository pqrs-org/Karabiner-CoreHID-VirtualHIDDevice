#!/bin/bash

set -euo pipefail

action=$1
zip_path=$2
app_name=Karabiner-CoreHID-VirtualHIDDevice-Daemon.app

zip_directory=$(dirname "$zip_path")
mkdir -p "$zip_directory"
staging_directory=$(mktemp -d "$zip_directory/.staging.XXXXXXXX")
trap 'rm -rf "$staging_directory"' EXIT

payload="$staging_directory/payload"
app="$payload/$app_name"

case "$action" in
    archive-and-notarize)
        mkdir -p "$payload"
        ditto "src/Daemon/build/Release/$app_name" "$app"
        ;;
    check-staple)
        ditto -x -k "$zip_path" "$payload"
        ;;
    *)
        echo "Unknown distribution action: $action" >&2
        exit 1
        ;;
esac

codesign --verify --strict \
    -R='anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists' "$app"

pack_app() {
    ditto -c -k --keepParent "$app" "$1"
}

case "$action" in
    archive-and-notarize)
        submission_zip="$staging_directory/submission.zip"
        pack_app "$submission_zip"
        xcrun notarytool submit "$submission_zip" \
            --keychain-profile "pqrs.org notarization" --wait
        xcrun stapler staple "$app"
        ;;
    check-staple)
        xcrun stapler validate "$app"
        exit
        ;;
esac

pack_app "$staging_directory/distribution.zip"
mv -f "$staging_directory/distribution.zip" "$zip_path"
