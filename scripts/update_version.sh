#!/bin/bash

set -euo pipefail

cd "$(dirname "$0")/.."

version=$(head -n 1 version | sed 's/^[[:space:]]*//; s/[[:space:]]*$//')
escaped_version=$(printf '%s' "$version" | sed 's/[\\&|]/\\&/g')

find . \( -name vendor -o -name .git \) -type d -prune -o \
    -type f -name '*.plist.in' -print0 |
    while IFS= read -r -d '' template; do
        output=${template%.in}
        staging_directory=$(mktemp -d "${output}.XXXXXXXX")
        trap 'rm -rf "$staging_directory"' EXIT

        sed "s|@VERSION@|$escaped_version|g" "$template" >"$staging_directory/output"
        if ! cmp -s "$staging_directory/output" "$output"; then
            printf 'Update %s\n' "$output"
            mv -f "$staging_directory/output" "$output"
        fi

        rm -rf "$staging_directory"
        trap - EXIT
    done
