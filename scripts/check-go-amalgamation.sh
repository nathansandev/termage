#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

tmp=$(mktemp -d "${TMPDIR:-/tmp}/termage-go-amalgamation.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

version=$(sed -n 's/^#define TERMAGE_VERSION_STRING "\([^"]*\)".*$/\1/p' \
    include/termage.h)
if [[ -z "$version" ]]; then
    printf '%s\n' 'error: TERMAGE_VERSION_STRING is missing from include/termage.h' >&2
    exit 1
fi

python3 tools/amalgamate.py --out-dir "$tmp" --version "$version" >/dev/null

for file in termage.c termage.h; do
    if ! cmp -s "$tmp/$file" "bindings/go/internal/native/$file"; then
        printf 'error: bindings/go/internal/native/%s is stale\n' "$file" >&2
        exit 1
    fi
done

header_value() {
    local name=$1
    if [[ "$name" == STRING ]]; then
        sed -n 's/^#define TERMAGE_VERSION_STRING "\([^" ]*\)".*$/\1/p' \
            "$2"
    else
        sed -n "s/^#define TERMAGE_VERSION_${name}[[:space:]]*\\([0-9][0-9]*\\).*$/\\1/p" \
            "$2"
    fi
}

go_value() {
    local name=$1
    if [[ "$name" == STRING ]]; then
        sed -n 's/^[[:space:]]*VersionString[[:space:]]*=[[:space:]]*"\([^"]*\)".*$/\1/p' \
            bindings/go/termage.go
    else
        local go_name
        case "$name" in
            MAJOR) go_name=Major ;;
            MINOR) go_name=Minor ;;
            PATCH) go_name=Patch ;;
            *)
                printf 'error: unsupported version component %s\n' "$name" >&2
                return 1
                ;;
        esac
        sed -n "s/^[[:space:]]*Version${go_name}[[:space:]]*=[[:space:]]*\\([0-9][0-9]*\\).*$/\\1/p" \
            bindings/go/termage.go
    fi
}

for name in MAJOR MINOR PATCH STRING; do
    include_value=$(header_value "$name" include/termage.h)
    native_value=$(header_value "$name" bindings/go/internal/native/termage.h)
    go_version=$(go_value "$name")
    if [[ -z "$include_value" || "$include_value" != "$native_value" ||
        "$include_value" != "$go_version" ]]; then
        printf 'error: version coupling mismatch for %s: include=%s native=%s go=%s\n' \
            "$name" "$include_value" "$native_value" "$go_version" >&2
        exit 1
    fi
done

printf '%s\n' 'Go amalgamation is byte-identical and version-coupled.'
