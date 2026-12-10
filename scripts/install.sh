#!/bin/sh
# Install a released Termage C library and its C/C++ headers.
set -eu

REPOSITORY=${TERMAGE_REPOSITORY:-nathansandev/termage}
RELEASES_URL="https://github.com/$REPOSITORY/releases"
VERSION=latest
PREFIX=

usage() {
    cat <<'EOF'
Install Termage from a GitHub release.

Usage: install.sh [--version VERSION|latest] [--prefix DIRECTORY]

Options:
  --version VERSION  Install a release such as 0.1.0 or v0.1.0 (default: latest)
  --prefix DIRECTORY Install under DIRECTORY (default: $HOME/.local)
  -h, --help         Show this help

Requires curl, tar, CMake, a C23-capable C compiler, and sha256sum or shasum.
The default build uses the bundled JPEG and WebP codecs.
EOF
}

fail() {
    printf 'termage installer: %s\n' "$1" >&2
    exit 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --version)
            [ "$#" -ge 2 ] || fail "--version requires a value"
            VERSION=$2
            shift 2
            ;;
        --prefix)
            [ "$#" -ge 2 ] || fail "--prefix requires a directory"
            PREFIX=$2
            shift 2
            ;;
        --help|-h)
            usage
            exit 0
            ;;
        *)
            fail "unknown option: $1 (try --help)"
            ;;
    esac
done

if [ -z "$PREFIX" ]; then
    [ -n "${HOME:-}" ] || fail "HOME is unset; pass --prefix DIRECTORY"
    PREFIX="$HOME/.local"
fi
command -v curl >/dev/null 2>&1 || fail "curl is required"
command -v tar >/dev/null 2>&1 || fail "tar is required"
command -v cmake >/dev/null 2>&1 || fail "CMake is required"

tmp_dir=$(mktemp -d "${TMPDIR:-/tmp}/termage-install.XXXXXX") || fail "could not create a temporary directory"
trap 'rm -rf "$tmp_dir"' 0
trap 'exit 1' HUP INT TERM

if [ "$VERSION" = latest ]; then
    release_url=$(curl -fsSL -o /dev/null -w '%{url_effective}' "$RELEASES_URL/latest") || \
        fail "could not resolve the latest GitHub release"
    release_url=${release_url%/}
    tag=${release_url##*/}
    case "$tag" in
        v[0-9]*) VERSION=${tag#v} ;;
        *) fail "GitHub returned an unexpected latest release URL: $release_url" ;;
    esac
else
    case "$VERSION" in
        v[0-9]*) VERSION=${VERSION#v} ;;
    esac
    case "$VERSION" in
        ''|*[!0-9A-Za-z.+-]*) fail "invalid version: $VERSION" ;;
    esac
    case "$VERSION" in
        *.*.*) ;;
        *) fail "version must look like 1.2.3 (optionally with prerelease/build metadata)" ;;
    esac
    tag="v$VERSION"
fi

archive="termage-$VERSION-source.tar.gz"
checksum="$archive.sha256"
release_base="$RELEASES_URL/download/$tag"
printf 'Installing Termage %s into %s\n' "$VERSION" "$PREFIX"
curl -fsSL "$release_base/$archive" -o "$tmp_dir/$archive" || \
    fail "could not download release archive $archive"
curl -fsSL "$release_base/$checksum" -o "$tmp_dir/$checksum" || \
    fail "could not download checksum file $checksum"

if command -v sha256sum >/dev/null 2>&1; then
    (cd "$tmp_dir" && sha256sum --check --strict "$checksum") || \
        fail "release archive checksum verification failed"
elif command -v shasum >/dev/null 2>&1; then
    (cd "$tmp_dir" && shasum -a 256 -c "$checksum") || \
        fail "release archive checksum verification failed"
else
    fail "sha256sum or shasum is required to verify the release archive"
fi

tar -xzf "$tmp_dir/$archive" -C "$tmp_dir" || fail "could not unpack release archive"
source_dir="$tmp_dir/termage-$VERSION-source"
[ -f "$source_dir/CMakeLists.txt" ] || fail "release archive has an unexpected layout"

cmake -S "$source_dir" -B "$tmp_dir/build" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DTERMAGE_BUILD_TESTS=OFF \
    -DTERMAGE_JPEG=vendor \
    -DTERMAGE_WEBP=vendor
cmake --build "$tmp_dir/build" --parallel
cmake --install "$tmp_dir/build"

printf '\nTermage %s is installed in %s\n' "$VERSION" "$PREFIX"
printf 'C++ header: %s/include/termage/termage.hpp\n' "$PREFIX"
printf 'For pkg-config, add %s/lib/pkgconfig to PKG_CONFIG_PATH if needed.\n' "$PREFIX"
printf 'Link C applications with: pkg-config --cflags --libs termage\n'
