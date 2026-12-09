#!/usr/bin/env bash
# Exercise release packaging without contacting a registry or GitHub.
#
# The caller may set TERMAGE_SOURCE_TAR=1/0 and TERMAGE_SIGN=0. This wrapper
# always disables signing and requires the amalgamation, release bundle, and
# source archives so CI covers the complete Unix release surface without publishing.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

TERMAGE_SOURCE_TAR=1 TERMAGE_SIGN=0 bash "$ROOT/scripts/make-release.sh"

version="$(sh "$ROOT/scripts/version.sh" full)"
out="$ROOT/dist/release"

for artifact in \
    "install.sh" \
    "termage-${version}-amalgamation.tar.gz" \
    "termage-${version}-amalgamation.tar.gz.sha256" \
    "termage-${version}-bundle.tar.gz" \
    "termage-${version}-bundle.tar.gz.sha256" \
    "termage-${version}-source.tar.gz" \
    "termage-${version}-source.tar.gz.sha256"; do
    if [[ ! -s "$out/$artifact" ]]; then
        echo "error: release dry-run did not produce $artifact" >&2
        exit 1
    fi
    echo "would publish: dist/release/$artifact"
done

echo "SKIP: publish credentials and upload endpoint are intentionally absent"
echo "ok: release packaging dry-run completed without publishing"
