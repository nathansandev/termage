#!/bin/sh

# Optional iTerm2 / OSC 1337 conformance check.
# Uses the fake PTY harness when available, then a live smoke path when the
# attached terminal positively reports iTerm2. Never builds anything: callers
# must build the sample, probecap, and (for the harness) termage_fake_terminal.
set -eu

skip()
{
    printf 'SKIP: iTerm2 conformance: %s\n' "$*" >&2
    exit 77
}

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
sample=${TERMAGE_SHOWPNG:-$root/build/showpng_c}
probecap=${TERMAGE_PROBECAP:-$root/build/tools/probecap}
fake=${TERMAGE_FAKE_TERMINAL:-$root/build/tests/termage_fake_terminal}
if [ ! -x "$fake" ] && [ -x "$root/build/termage_fake_terminal" ]; then
    fake=$root/build/termage_fake_terminal
fi
image=${TERMAGE_ITERM_IMAGE:-$root/samples/data/gradient.png}
ran=0

# --- deterministic fake PTY harness (optional build) ---------------------
if [ -x "$fake" ]; then
    # iTerm2 has no dedicated fake profile; the shared non-scroller profile
    # still exercises probe/passthrough hygiene that OSC 1337 draws rely on.
    printf 'iTerm2 conformance: fake PTY profile non-scroller\n'
    "$fake" --profile non-scroller
    ran=1
else
    printf 'NOTE: fake PTY harness missing (%s); skipping harness leg\n' "$fake" >&2
fi

# --- live terminal smoke (optional) --------------------------------------
if [ ! -t 0 ] || [ ! -t 1 ]; then
    if [ "$ran" -eq 0 ]; then
        skip 'no fake harness and stdin/stdout are not a tty'
    fi
    printf 'NOTE: not a tty; live iTerm2 smoke skipped\n' >&2
    printf 'iTerm2 conformance: harness-only PASS\n'
    exit 0
fi

[ -n "${TERM:-}" ] || {
    if [ "$ran" -eq 0 ]; then
        skip 'TERM is unset'
    fi
    printf 'NOTE: TERM unset; live iTerm2 smoke skipped\n' >&2
    exit 0
}

[ -x "$sample" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "sample is missing or not executable: $sample"
    fi
    printf 'NOTE: sample missing; live iTerm2 smoke skipped\n' >&2
    exit 0
}

[ -x "$probecap" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "probecap is missing or not executable: $probecap"
    fi
    printf 'NOTE: probecap missing; live iTerm2 smoke skipped\n' >&2
    exit 0
}

[ -r "$image" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "image is unavailable: $image"
    fi
    printf 'NOTE: image missing; live iTerm2 smoke skipped\n' >&2
    exit 0
}

capabilities=$($probecap --probe --json 2>/dev/null) || {
    if [ "$ran" -eq 0 ]; then
        skip 'probecap could not query this terminal'
    fi
    printf 'NOTE: probecap probe failed; live iTerm2 smoke skipped\n' >&2
    exit 0
}

case "$capabilities" in
    *'"protocol":"iterm2"'*) ;;
    *)
        # Env-only hint when probe did not select iterm2 (common under SSH).
        case "${TERM_PROGRAM:-}:${ITERM_SESSION_ID:-}" in
            iTerm.app:*|*:?*)
                printf 'NOTE: env suggests iTerm2 but probe selected another protocol\n' >&2
                printf '      capabilities=%s\n' "$capabilities" >&2
                ;;
            *)
                if [ "$ran" -eq 0 ]; then
                    skip 'terminal did not resolve to iTerm2 (OSC 1337)'
                fi
                printf 'NOTE: terminal is not iTerm2; live smoke skipped\n' >&2
                printf 'iTerm2 conformance: harness-only PASS\n'
                exit 0
                ;;
        esac
        ;;
esac

printf '\niTerm2 live smoke (TERMAGE_PROTOCOL=iterm2):\n'
TERMAGE_PROTOCOL=iterm2 "$sample" "$image" 40 12
printf '\niTerm2 conformance smoke completed; compare sizing/cells visually.\n'
printf 'Record terminal name/version in docs/terminals.md feature verification.\n'
exit 0
