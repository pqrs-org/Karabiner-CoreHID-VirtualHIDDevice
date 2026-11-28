#!/bin/bash

set -euo pipefail

readonly PATH=/bin:/sbin:/usr/bin:/usr/sbin
export PATH

code_sign_identity=$(bash "$(dirname "$0")/../../scripts/get-codesign-identity.sh")

if [[ -z $code_sign_identity ]]; then
    echo "Set PQRS_ORG_CODE_SIGN_IDENTITY to an available Developer ID Application identity" >&2
    exit 1
fi

daemon_app=Daemon/build/Release/Karabiner-CoreHID-VirtualHIDDevice-Daemon.app
profile=Daemon/Developer_ID_KarabinerVirtualHIDDeviceDaemon.provisionprofile

# Ensure the selected signing certificate is authorized by the provisioning profile.
# Use a subshell so the EXIT trap removes the temporary plist when this check finishes.
verify_signing_certificate() (
    profile_plist=$(mktemp)
    trap 'rm -f "$profile_plist"' EXIT
    security cms -D -i "$profile" -o "$profile_plist"

    certificate_count=$(plutil -extract DeveloperCertificates raw -expect array -o - "$profile_plist")
    expected_fingerprint=$(printf '%s' "$code_sign_identity" | tr '[:lower:]' '[:upper:]')
    authorized_fingerprints=
    matched=false

    for ((i = 0; i < certificate_count; ++i)); do
        digest=$(plutil -extract "DeveloperCertificates.$i" raw -expect data -o - "$profile_plist" |
            base64 -D | shasum -a 1)
        fingerprint=$(printf '%s' "${digest%% *}" | tr '[:lower:]' '[:upper:]')
        authorized_fingerprints="${authorized_fingerprints:+$authorized_fingerprints, }$fingerprint"

        if [[ "$fingerprint" == "$expected_fingerprint" ]]; then
            matched=true
        fi
    done

    if [[ "$matched" == false ]]; then
        printf 'Signing certificate %s is not authorized by the daemon provisioning profile. Authorized certificate SHA-1: %s\n' \
            "$code_sign_identity" "$authorized_fingerprints" >&2
        exit 1
    fi
)

verify_signing_certificate

cp "$profile" "$daemon_app/Contents/embedded.provisionprofile"

exec codesign \
    --sign "$code_sign_identity" \
    --entitlements Daemon/entitlements.plist \
    --options runtime \
    --verbose \
    --force \
    "$daemon_app"
