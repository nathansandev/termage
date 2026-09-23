#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

VERSION=$(sed -n 's/^#define TERMAGE_VERSION_STRING "\([^"]*\)".*$/\1/p' \
    include/termage.h)
if [[ -z "$VERSION" ]]; then
    printf '%s\n' 'error: TERMAGE_VERSION_STRING is missing from include/termage.h' >&2
    exit 1
fi

exec python3 tools/amalgamate.py \
    --out-dir bindings/go/internal/native \
    --version "$VERSION"
