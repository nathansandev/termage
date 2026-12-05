#!/usr/bin/env bash

set -euo pipefail

usage() {
    printf 'Usage: %s [--sixel-dither] [COLS [ROWS]]\n' "${0##*/}"
    printf '       %s --margin N --gap N [--sixel-dither] [COLS [ROWS]]\n' "${0##*/}"
    printf '\n'
    printf 'Build and run a two-row terminal image gallery of bundled sample photos.\n'
    printf 'Images: building.jpg, fruits.jpg, chicky_512.png, home.jpg, butterfly.jpg, gradient.png\n'
    printf 'under samples/data/.\n'
    printf '\n'
    printf 'COLS and ROWS set the exact size of every top image. Images in each\n'
    printf 'row share dimensions; the two feature images are larger.\n'
    printf 'When omitted, the gallery fits the terminal.\n'
    printf 'Four compact images sit above two larger feature tiles; dark gutters and a frame\n'
    printf 'visually separate the photos.\n'
    printf 'Optional --margin and --gap (non-negative integers) are forwarded to\n'
    printf 'the sample; defaults are a 1-cell margin and 2-cell minimum gap.\n'
    printf 'SIXEL uses the fast palette by default; --sixel-dither improves photo\n'
    printf 'quality at additional cost.\n'
    printf '\n'
    printf 'Prerequisites: make, CMake, and a C compiler. Run in an interactive\n'
    printf 'terminal for native graphics protocols (Kitty, iTerm2, SIXEL).\n'
    printf 'Set TERMAGE_PROTOCOL=kitty, iterm2, sixel, halfblock, blockfit, dot-cell, or auto.\n'
    printf 'For example: TERMAGE_PROTOCOL=halfblock %s\n' "${0##*/}"
    printf 'Use auto for normal detection; a forced graphics protocol requires a\n'
    printf 'terminal that supports that protocol.\n'
    printf 'The terminal cell size is detected automatically when available.\n'
    printf 'Works from any working directory; paths resolve from the repository root.\n'
}

fail() {
    printf 'gallery: %s\n' "$*" >&2
    exit 2
}

run_args=()
positional=()
positional_count=0

while [ "$#" -gt 0 ]; do
    case "$1" in
        -h|--help)
            [ "$#" -eq 1 ] || fail 'help does not accept additional arguments'
            usage
            exit 0
            ;;
        --margin)
            [ "$#" -ge 2 ] || fail '--margin requires a non-negative integer'
            case "$2" in
                ''|*[!0-9]*) fail '--margin requires a non-negative integer' ;;
            esac
            run_args+=(--margin "$2")
            shift 2
            ;;
        --margin=*)
            value=${1#--margin=}
            case "$value" in
                ''|*[!0-9]*) fail '--margin requires a non-negative integer' ;;
            esac
            run_args+=(--margin "$value")
            shift
            ;;
        --gap)
            [ "$#" -ge 2 ] || fail '--gap requires a non-negative integer'
            case "$2" in
                ''|*[!0-9]*) fail '--gap requires a non-negative integer' ;;
            esac
            run_args+=(--gap "$2")
            shift 2
            ;;
        --gap=*)
            value=${1#--gap=}
            case "$value" in
                ''|*[!0-9]*) fail '--gap requires a non-negative integer' ;;
            esac
            run_args+=(--gap "$value")
            shift
            ;;
        --sixel-dither)
            run_args+=("$1")
            shift
            ;;
        --)
            shift
            while [ "$#" -gt 0 ]; do
                positional+=("$1")
                positional_count=$((positional_count + 1))
                shift
            done
            break
            ;;
        -*)
            fail "unknown option: $1"
            ;;
        *)
            positional+=("$1")
            positional_count=$((positional_count + 1))
            shift
            ;;
    esac
done

[ "$positional_count" -le 2 ] || fail 'too many arguments; use --help for usage'

cols=
rows=
if [ "$positional_count" -ge 1 ]; then
    cols=${positional[0]}
fi
if [ "$positional_count" -ge 2 ]; then
    rows=${positional[1]}
fi

if [ -n "$cols" ]; then
    case "$cols" in
        *[!0-9]*) fail 'cols must be a non-negative integer' ;;
    esac
fi

if [ -n "$rows" ]; then
    case "$rows" in
        *[!0-9]*) fail 'rows must be a non-negative integer' ;;
    esac
fi

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
repo_root=$(CDPATH='' cd -- "$script_dir/.." && pwd)
data_dir=$repo_root/samples/data

images=(
    "$data_dir/building.jpg"
    "$data_dir/fruits.jpg"
    "$data_dir/chicky_512.png"
    "$data_dir/home.jpg"
    "$data_dir/butterfly.jpg"
    "$data_dir/gradient.png"
)

for image in "${images[@]}"; do
    [ -r "$image" ] || fail "image is not readable: $image"
done

if [ ! -t 0 ] || [ ! -t 1 ]; then
    printf 'gallery: stdin or stdout is not a TTY; set TERMAGE_PROTOCOL=halfblock, blockfit, or dot-cell to force text output\n' >&2
fi

make -C "$repo_root" c-gallery-build

run_args+=("${images[@]}")
if [ -n "$cols" ]; then
    run_args+=("$cols")
fi
if [ -n "$rows" ]; then
    run_args+=("$rows")
fi

cd "$repo_root"
exec build/gallery_c "${run_args[@]}"
