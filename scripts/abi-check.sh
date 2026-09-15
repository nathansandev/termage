#!/usr/bin/env bash
# ABI freeze check.
#
# 1. Every symbol listed in the frozen baseline still exists as a
#    declaration in include/termage.h.
# 2. Optionally, if a built shared library is passed, nm -D exports are a
#    superset of the header function list (additive-only).
#
# Usage:
#   scripts/abi-check.sh
#   scripts/abi-check.sh build/libtermage.so
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HEADER="$ROOT/include/termage.h"
BASELINE="$ROOT/scripts/abi-baseline.txt"
SHARED="${1:-}"

if [[ ! -f "$HEADER" ]]; then
  echo "error: missing $HEADER" >&2
  exit 1
fi
if [[ ! -f "$BASELINE" ]]; then
  echo "error: missing $BASELINE" >&2
  exit 1
fi

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

# Function names declared in the public header.
# Note: `const char *termage_…` often has no space after `*`.
# Portability: POSIX classes only. The macos-latest CI leg runs this script
# under BSD grep/sed, whose regex engine does not support the GNU \s / \b
# escapes. `[^[:alnum:]_]` is the word-boundary equivalent here: the grep
# above guarantees the function name is preceded by a return type or `*`,
# never by another word character.
grep -E '^[[:space:]]*(const char[[:space:]]*\*|void|termage_status)[[:space:]]*termage_' "$HEADER" \
  | sed -E 's/.*[^[:alnum:]_](termage_[a-z0-9_]+)[[:space:]]*\(.*/\1/' \
  | sort -u >"$tmp/header_fns.txt"

# Frozen ABI baseline (scripts/abi-baseline.txt), one symbol per line.
sort -u "$BASELINE" >"$tmp/baseline_fns.txt"

echo "==> header functions: $(wc -l <"$tmp/header_fns.txt")"
echo "==> baseline functions (abi-baseline.txt): $(wc -l <"$tmp/baseline_fns.txt")"

missing=0
while IFS= read -r sym; do
  [[ -z "$sym" ]] && continue
  if ! grep -qxF "$sym" "$tmp/header_fns.txt"; then
    echo "MISSING from header (in baseline): $sym" >&2
    missing=1
  fi
done <"$tmp/baseline_fns.txt"

# Report header symbols not in the frozen baseline (expected additive:
# animation helpers, load_gif, etc.). Not a failure — informational drift.
echo "==> additive symbols in header not listed in ABI baseline:"
comm -13 "$tmp/baseline_fns.txt" "$tmp/header_fns.txt" | sed 's/^/  + /' || true

if [[ "$missing" -ne 0 ]]; then
  echo "error: ABI baseline symbols missing from include/termage.h" >&2
  exit 1
fi

echo "ok: all baseline symbols present in include/termage.h"

# GNU nm/readelf append symbol-version information (for example,
# termage_version@@TERMAGE_0.1). Compare the unversioned symbol names so the
# version metadata does not turn a valid public export into a false miss.
normalize_symbol_names() {
  sed -E '/^$/d; s/@.*$//' | sort -u
}

if [[ -n "$SHARED" ]]; then
  if [[ ! -f "$SHARED" ]]; then
    echo "error: shared library not found: $SHARED" >&2
    exit 1
  fi
  # Dynamic exports (prefer nm -D; fall back to readelf).
  if nm -D --defined-only "$SHARED" >/dev/null 2>&1; then
    nm -D --defined-only "$SHARED" | awk '/ T / { print $3 }' \
      | normalize_symbol_names >"$tmp/exported.txt"
  else
    readelf -Ws "$SHARED" | awk '/ GLOBAL / && / DEFAULT / && $4 == "FUNC" { print $8 }' \
      | normalize_symbol_names >"$tmp/exported.txt"
  fi
  echo "==> checking exports in $SHARED"
  exp_missing=0
  while IFS= read -r sym; do
    [[ -z "$sym" ]] && continue
    if ! grep -qxF "$sym" "$tmp/exported.txt"; then
      echo "MISSING export: $sym" >&2
      exp_missing=1
    fi
  done <"$tmp/header_fns.txt"
  if [[ "$exp_missing" -ne 0 ]]; then
    echo "error: header functions missing from shared object exports" >&2
    exit 1
  fi
  extra_exports="$(comm -23 "$tmp/exported.txt" "$tmp/header_fns.txt" || true)"
  if [[ -n "$extra_exports" ]]; then
    echo "EXTRA non-public exports in $SHARED:" >&2
    printf '%s\n' "$extra_exports" | sed 's/^/  ! /' >&2
    echo "error: shared object exports symbols not declared by include/termage.h" >&2
    exit 1
  fi
  echo "ok: shared object exports exactly the public header functions"
fi

exit 0
