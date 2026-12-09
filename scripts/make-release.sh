#!/usr/bin/env bash
# Build release artifacts.
#
# Produces under dist/release/:
#   termage-<ver>-amalgamation.tar.gz
#   termage-<ver>-amalgamation.tar.gz.sha256
#   termage-<ver>-bundle.tar.gz
#   termage-<ver>-bundle.tar.gz.sha256
#   termage-<ver>-source.tar.gz          (optional git archive)
#   termage-<ver>-source.tar.gz.sha256
#   install.sh
#
# Dry-run friendly: does not upload or sign unless TERMAGE_SIGN=1 and a key
# is available.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

version="$(sh "$ROOT/scripts/version.sh" full)"
sh "$ROOT/scripts/version.sh" generate c-header "$ROOT/include/termage_version_generated.h"
sh "$ROOT/scripts/version.sh" generate go-module "$ROOT/bindings/go/version_generated.go"
sh "$ROOT/scripts/version.sh" generate c-header "$ROOT/bindings/go/internal/native/termage_version_generated.h"
sh "$ROOT/scripts/version.sh" generate rust-module "$ROOT/bindings/rust/termage-sys/src/version_generated.rs"

echo "==> check-release-bundle: checking release bundle freshness"
bash "$ROOT/scripts/check-release-bundle.sh"

echo "==> check-go-amalgamation: checking committed Go snapshot freshness"
bash "$ROOT/scripts/check-go-amalgamation.sh"

out="$ROOT/dist/release"
stage="$out/stage-amalg-$version"
rm -rf "$stage"
mkdir -p "$stage" "$out"

echo "==> regenerating amalgamation ($version)"
python3 "$ROOT/tools/amalgamate.py" --version "$version"

echo "==> determinism check"
check="$out/.amalg-check"
rm -rf "$check"
python3 "$ROOT/tools/amalgamate.py" --version "$version" --out-dir "$check"
cmp -s "$ROOT/dist/termage.c" "$check/termage.c"
cmp -s "$ROOT/dist/termage.h" "$check/termage.h"
rm -rf "$check"

echo "==> standalone -Werror compile + self-test"
clang -std=c17 -Wall -Wextra -Wpedantic -Werror \
  -DTERMAGE_AMALGAMATION \
  -o "$out/termage-selftest" \
  "$ROOT/dist/termage.c" -lm
"$out/termage-selftest" | grep -q "$version"
rm -f "$out/termage-selftest"

echo "==> packing amalgamation tarball"
cp "$ROOT/dist/termage.c" "$stage/termage.c"
cp "$ROOT/dist/termage.h" "$stage/termage.h"
cp "$ROOT/LICENSE" "$stage/LICENSE"
mkdir -p "$stage/vendor-licenses"
cp "$ROOT/vendor/miniz/LICENSE" "$stage/vendor-licenses/miniz.LICENSE"
cp "$ROOT/vendor/jpeg/LICENSE" "$stage/vendor-licenses/stb_image.LICENSE"
cp "$ROOT/vendor/webp/LICENSE" "$stage/vendor-licenses/libwebp.LICENSE"
# Optional README for the tarball
cat >"$stage/README.txt" <<EOF
termage ${version} amalgamation
===============================

termage.c / termage.h: complete standalone link unit (src + vendored codecs).

Build self-test:
  clang -std=c17 -Wall -Wextra -Wpedantic -Werror -DTERMAGE_AMALGAMATION \\
        -o termage-selftest termage.c -lm
  ./termage-selftest

Build as a library object (no main):
  clang -std=c17 -c termage.c -o termage.o
  # link with -lm

Licenses: Apache-2.0 (LICENSE) plus vendor-licenses/.
EOF

amalg_tar="termage-${version}-amalgamation.tar.gz"
pack_root="$out/termage-${version}-amalgamation"
rm -rf "$pack_root"
mv "$stage" "$pack_root"
tar -C "$out" -czf "$out/$amalg_tar" "termage-${version}-amalgamation"
rm -rf "$pack_root"
( cd "$out" && sha256sum "$amalg_tar" >"${amalg_tar}.sha256" )

echo "==> packing release bundle tarball"
bundle_tar="termage-${version}-bundle.tar.gz"
bundle_stage="$out/termage-${version}-bundle"
rm -rf "$bundle_stage"
python3 "$ROOT/tools/make_release_bundle.py" --out-dir "$bundle_stage"
tar -C "$out" -czf "$out/$bundle_tar" "termage-${version}-bundle"
rm -rf "$bundle_stage"
( cd "$out" && sha256sum "$bundle_tar" >"${bundle_tar}.sha256" )

# Source tarball: optional. Prefer a pre-made tree list so this script does
# not require git write/read plumbing in restricted environments.
if [[ "${TERMAGE_SOURCE_TAR:-0}" == "1" ]]; then
  src_tar="termage-${version}-source.tar.gz"
  src_stage="$out/termage-${version}-source"
  rm -rf "$src_stage"
  mkdir -p "$src_stage"
  # Copy the public source surface (no build trees, no generated dist/).
  for path in CMakeLists.txt LICENSE README.md Makefile cmake pkgconfig \
              include src vendor tools scripts docs samples tests \
              bindings .clang-format; do
    if [[ -e "$ROOT/$path" ]]; then
      cp -a "$ROOT/$path" "$src_stage/$path"
    fi
  done
  printf '%s\n' "$version" > "$src_stage/.termage-version"
  tar -C "$out" -czf "$out/$src_tar" "termage-${version}-source"
  rm -rf "$src_stage"
  ( cd "$out" && sha256sum "$src_tar" >"${src_tar}.sha256" )
  echo "==> wrote $out/$src_tar"
else
  echo "==> skip source tarball (set TERMAGE_SOURCE_TAR=1 to enable)"
fi

cp "$ROOT/scripts/install.sh" "$out/install.sh"
echo "==> wrote $out/install.sh"

if [[ "${TERMAGE_SIGN:-0}" == "1" ]] && command -v gpg >/dev/null 2>&1; then
  gpg --detach-sign --armor "$out/$amalg_tar" || true
fi

echo "==> artifacts in $out"
ls -la "$out"
if [[ "${TERMAGE_PUBLISH_DRY_RUN:-0}" == "1" ]]; then
  echo "==> publish dry-run: no upload or signing was attempted"
fi
