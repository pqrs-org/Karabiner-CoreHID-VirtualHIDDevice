#!/bin/bash

set -euo pipefail

output_directory=$1
installation_path=$2
source_directory=$(cd "$(dirname "$0")/.." && pwd)

if [[ "$installation_path" != /* ]]; then
    printf 'The installation path must be absolute: %s\n' "$installation_path" >&2
    exit 1
fi

mkdir -p "$output_directory/LaunchDaemons"
for template in "$source_directory/files/LaunchDaemons/"*.plist.template; do
    program=$(plutil -extract ProgramArguments.0 raw -expect string "$template")
    if [[ "$program" != '@INSTALLATION_PATH@/'* ]]; then
        printf 'Missing @INSTALLATION_PATH@ in %s\n' "$template" >&2
        exit 1
    fi

    executable="${installation_path%/}${program#@INSTALLATION_PATH@}"
    plist_name=${template##*/}
    plutil -remove ProgramArguments.0 -o - "$template" |
        plutil -insert ProgramArguments.0 -string "$executable" \
            -o "$output_directory/LaunchDaemons/${plist_name%.template}" -
done
