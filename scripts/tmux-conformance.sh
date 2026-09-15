#!/bin/sh

# Optional tmux passthrough conformance check for graphics backends.
# Uses the fake PTY scroller profile (screen/tmux-like env) when available,
# then a live tmux session only when tmux and a graphics-capable outer
# terminal are present. Never builds anything.
set -eu

skip()
{
    printf 'SKIP: tmux conformance: %s\n' "$*" >&2
    exit 77
}

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
sample=${TERMAGE_SHOWPNG:-$root/build/showpng_c}
probecap=${TERMAGE_PROBECAP:-$root/build/tools/probecap}
fake=${TERMAGE_FAKE_TERMINAL:-$root/build/tests/termage_fake_terminal}
if [ ! -x "$fake" ] && [ -x "$root/build/termage_fake_terminal" ]; then
    fake=$root/build/termage_fake_terminal
fi
image=${TERMAGE_TMUX_IMAGE:-$root/samples/data/gradient.png}
unit=${TERMAGE_KITTY_UNIT:-$root/build/tests/test_kitty_graphics}
if [ ! -x "$unit" ] && [ -x "$root/build/test_kitty_graphics" ]; then
    unit=$root/build/test_kitty_graphics
fi
ran=0

# --- deterministic fake PTY scroller profile -----------------------------
if [ -x "$fake" ]; then
    printf 'tmux conformance: fake PTY profile scroller\n'
    "$fake" --profile scroller
    ran=1
else
    printf 'NOTE: fake PTY harness missing (%s); skipping harness leg\n' "$fake" >&2
fi

# U=1 placeholder emission under tmux wrap is covered by unit goldens.
if [ -x "$unit" ]; then
    printf 'tmux conformance: Kitty U=1 / teardown unit contracts\n'
    "$unit"
    ran=1
else
    printf 'NOTE: test_kitty_graphics missing (%s); unit leg skipped\n' "$unit" >&2
fi

# --- live tmux (optional) ------------------------------------------------
if ! command -v tmux >/dev/null 2>&1; then
    if [ "$ran" -eq 0 ]; then
        skip 'tmux is not installed'
    fi
    printf 'NOTE: tmux unavailable; live leg skipped\n' >&2
    printf 'tmux conformance: offline PASS\n'
    exit 0
fi

if [ ! -t 0 ] || [ ! -t 1 ]; then
    if [ "$ran" -eq 0 ]; then
        skip 'no harness and stdin/stdout are not a tty'
    fi
    printf 'NOTE: not a tty; live tmux smoke skipped\n' >&2
    printf 'tmux conformance: offline PASS\n'
    exit 0
fi

[ -x "$sample" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "sample is missing or not executable: $sample"
    fi
    printf 'NOTE: sample missing; live tmux smoke skipped\n' >&2
    exit 0
}

[ -r "$image" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "image is unavailable: $image"
    fi
    printf 'NOTE: image missing; live tmux smoke skipped\n' >&2
    exit 0
}

# Refuse to nest blindly when already inside tmux without passthrough proof.
if [ -n "${TMUX:-}" ]; then
    printf 'tmux conformance: already inside tmux (TMUX is set)\n'
    if [ -x "$probecap" ]; then
        caps=$($probecap --probe --json 2>/dev/null) || caps=
        printf 'probecap: %s\n' "$caps"
    fi
    printf 'Drawing with forced protocol under current session…\n'
    TERMAGE_PROTOCOL="${TERMAGE_PROTOCOL:-kitty}" "$sample" "$image" 32 10
    printf 'tmux live smoke completed; confirm allow-passthrough and U=1 alignment.\n'
    printf 'Detach/exit must leave no leftover APC/OSC garbage on the outer tty.\n'
    exit 0
fi

session="termage-tmux-conf-$$"
cleanup()
{
    tmux -f /dev/null kill-session -t "$session" >/dev/null 2>&1 || true
}
trap cleanup EXIT INT TERM

# Minimal config: passthrough on (tmux 3.3+). Older tmux may ignore the option.
cfg=$(mktemp)
printf 'set -g allow-passthrough on\nset -g status off\n' >"$cfg"

printf 'tmux conformance: live session %s (allow-passthrough on)\n' "$session"
tmux -f "$cfg" new-session -d -s "$session" -x 80 -y 24 \
    "TERMAGE_PROTOCOL=${TERMAGE_PROTOCOL:-kitty} $sample $image 32 10; sleep 2"
# Capture pane bytes for leftover-escape inspection (best-effort).
sleep 1
pane=$(tmux -f "$cfg" capture-pane -t "$session" -p -e 2>/dev/null || true)
tmux -f "$cfg" kill-session -t "$session" >/dev/null 2>&1 || true
trap - EXIT INT TERM
rm -f "$cfg"

printf 'tmux pane capture (truncated):\n'
printf '%s\n' "$pane" | head -n 20
printf '\ntmux conformance smoke completed; inspect capture for stray ESC garbage.\n'
printf 'Record outer terminal + tmux version in docs/terminals.md.\n'
exit 0
