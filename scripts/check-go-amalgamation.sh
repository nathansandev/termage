#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

tmp=$(mktemp -d "${TMPDIR:-/tmp}/termage-go-amalgamation.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

python3 tools/amalgamate.py --out-dir "$tmp" \
    --version "$(sh scripts/version.sh fallback)" \
    --version-header-fallback >/dev/null

for file in termage.c termage.h; do
    if ! cmp -s "$tmp/$file" "bindings/go/internal/native/$file"; then
        printf 'error: bindings/go/internal/native/%s is stale\n' "$file" >&2
        exit 1
    fi
done

cmp THIRD_PARTY_LICENSES.txt bindings/go/THIRD_PARTY_LICENSES.txt

header_value() {
    local name=$1
    if [[ "$name" == STRING ]]; then
        sed -n 's/^#define TERMAGE_VERSION_STRING "\([^" ]*\)".*$/\1/p' \
            "$2" | sed -n '1p'
    else
        sed -n "s/^#define TERMAGE_VERSION_${name}[[:space:]]*\\([0-9][0-9]*\\).*$/\\1/p" \
            "$2" | sed -n '1p'
    fi
}

cp bindings/go/internal/native/termage.h "$tmp/snapshot-termage.h"
cp bindings/go/internal/native/termage.c "$tmp/snapshot-termage.c"
changed_version=9.8.7-check
python3 tools/amalgamate.py --out-dir "$tmp/tag-version" \
    --version "$changed_version" >/dev/null
if [[ $(header_value STRING "$tmp/tag-version/termage.h") != "$changed_version" ]]; then
    printf '%s\n' 'error: changed tag version was not emitted in the temporary snapshot' >&2
    exit 1
fi
if [[ $(header_value STRING "$tmp/tag-version/termage.c") != "$changed_version" ]]; then
    printf '%s\n' 'error: alternate version is missing from generated C source' >&2
    exit 1
fi
if ! cmp -s "$tmp/snapshot-termage.h" bindings/go/internal/native/termage.h ||
    ! cmp -s "$tmp/snapshot-termage.c" bindings/go/internal/native/termage.c; then
    printf '%s\n' 'error: tag-derived version check changed the tracked Go snapshot' >&2
    exit 1
fi
if cmp -s "$tmp/tag-version/termage.h" "$tmp/termage.h"; then
    printf '%s\n' 'error: alternate version did not change temporary generator output' >&2
    exit 1
fi

printf '%s\n' 'Go amalgamation is byte-identical and tag-independent.'
