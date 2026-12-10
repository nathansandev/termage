#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

cp THIRD_PARTY_LICENSES.txt bindings/go/THIRD_PARTY_LICENSES.txt

exec python3 tools/amalgamate.py \
    --out-dir bindings/go/internal/native \
    --version "$(sh scripts/version.sh fallback)" \
    --version-header-fallback
