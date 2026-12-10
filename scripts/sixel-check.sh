#!/bin/sh

# Optional live SIXEL smoke/conformance check. This intentionally does not
# build anything: callers must build the sample and probecap first.
set -eu

skip()
{
    printf 'SKIP: SIXEL conformance: %s\n' "$*" >&2
    exit 77
}

[ -t 0 ] || skip 'stdin is not a tty'
[ -t 1 ] || skip 'stdout is not a tty'
[ -n "${TERM:-}" ] || skip 'TERM is unset'

sample=${TERMAGE_SHOWPNG:-build/showpng_c}
probecap=${TERMAGE_PROBECAP:-build/tools/probecap}
image=${TERMAGE_SIXEL_IMAGE:-samples/data/gradient.png}
reference=${TERMAGE_SIXEL_TOOL:-img2sixel}

[ -x "$sample" ] || skip "sample is missing or not executable: $sample"
[ -x "$probecap" ] || skip "probecap is missing or not executable: $probecap"
command -v "$reference" >/dev/null 2>&1 ||
    skip "reference SIXEL tool is unavailable: $reference"
[ -r "$image" ] || skip "image is unavailable: $image"

capabilities=$($probecap --probe --json 2>/dev/null) ||
    skip 'probecap could not query this terminal'

case "$capabilities" in
    *'"sixel_ok":true'*) ;;
    *) skip 'terminal did not positively report SIXEL support' ;;
esac

printf '\nSIXEL reference (%s):\n' "$reference"
"$reference" "$image"
printf '\ntermage SIXEL (dither on):\n'
TERMAGE_PROTOCOL=sixel "$sample" --dither "$image" 40 12
printf '\nSIXEL conformance smoke completed; compare the two images visually.\n'
