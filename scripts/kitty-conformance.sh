#!/bin/sh

# Optional Kitty graphics protocol conformance check.
# 1. Fake PTY harness: kitty-error profile (E reply must not select Kitty) and
#    non-scroller hygiene.
# 2. probecap --kitty-verbose integration against the same error contract.
# 3. Live smoke when the attached terminal positively reports Kitty graphics.
# Never builds anything: callers must build tools first.
set -eu

skip()
{
    printf 'SKIP: Kitty conformance: %s\n' "$*" >&2
    exit 77
}

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
sample=${TERMAGE_SHOWPNG:-$root/build/showpng_c}
probecap=${TERMAGE_PROBECAP:-$root/build/tools/probecap}
fake=${TERMAGE_FAKE_TERMINAL:-$root/build/tests/termage_fake_terminal}
if [ ! -x "$fake" ] && [ -x "$root/build/termage_fake_terminal" ]; then
    fake=$root/build/termage_fake_terminal
fi
image=${TERMAGE_KITTY_IMAGE:-$root/samples/data/chicky_512.png}
unit=${TERMAGE_KITTY_UNIT:-$root/build/tests/test_kitty_graphics}
if [ ! -x "$unit" ] && [ -x "$root/build/test_kitty_graphics" ]; then
    unit=$root/build/test_kitty_graphics
fi
ran=0

# --- deterministic fake PTY harness --------------------------------------
if [ -x "$fake" ]; then
    printf 'Kitty conformance: fake PTY profile kitty-error\n'
    out=$("$fake" --profile kitty-error) || {
        printf 'FAIL: kitty-error fake profile\n' >&2
        exit 1
    }
    printf '%s\n' "$out"
    case "$out" in
        *'kitty_graphics_error: yes'*|*'\"kitty_graphics_error\":true'*) ;;
        *)
            printf 'FAIL: kitty-error profile did not surface E reply\n' >&2
            exit 1
            ;;
    esac
    printf 'Kitty conformance: fake PTY profile non-scroller\n'
    "$fake" --profile non-scroller
    ran=1
else
    printf 'NOTE: fake PTY harness missing (%s); skipping harness leg\n' "$fake" >&2
fi

# --- unit contracts that the live matrix cannot prove alone --------------
# Static per-id cleanup (d=i, never d=a) and two-context isolation live in
# test_kitty_graphics. Run them when the binary is present so conformance
# scripts keep those contracts visible outside ctest.
if [ -x "$unit" ]; then
    printf 'Kitty conformance: unit contracts (id cleanup + isolation)\n'
    "$unit"
    ran=1
else
    printf 'NOTE: test_kitty_graphics missing (%s); unit leg skipped\n' "$unit" >&2
fi

# --- probecap --kitty-verbose (live or env-only) -------------------------
if [ -x "$probecap" ]; then
    printf 'Kitty conformance: probecap --kitty-verbose\n'
    if [ -t 0 ] && [ -t 1 ]; then
        verbose_json=$($probecap --probe --kitty-verbose --json 2>/dev/null) || \
            verbose_json=$($probecap --kitty-verbose --json 2>/dev/null) || \
            verbose_json=
        if [ -n "$verbose_json" ]; then
            printf '%s\n' "$verbose_json"
            case "$verbose_json" in
                *'"kitty_verbose":true'*) ;;
                *)
                    printf 'FAIL: --kitty-verbose did not set kitty_verbose\n' >&2
                    exit 1
                    ;;
            esac
            ran=1
        else
            printf 'NOTE: probecap --kitty-verbose produced no output\n' >&2
        fi
    else
        # Non-tty: still require the flag to be accepted and reported.
        verbose_json=$($probecap --kitty-verbose --json 2>/dev/null) || verbose_json=
        if [ -n "$verbose_json" ]; then
            printf '%s\n' "$verbose_json"
            case "$verbose_json" in
                *'"kitty_verbose":true'*) ran=1 ;;
                *)
                    printf 'FAIL: --kitty-verbose did not set kitty_verbose\n' >&2
                    exit 1
                    ;;
            esac
        else
            printf 'NOTE: probecap --kitty-verbose unavailable without tty data\n' >&2
        fi
    fi
else
    printf 'NOTE: probecap missing (%s)\n' "$probecap" >&2
fi

# --- live terminal smoke -------------------------------------------------
if [ ! -t 0 ] || [ ! -t 1 ]; then
    if [ "$ran" -eq 0 ]; then
        skip 'no harness/unit/probecap leg and stdin/stdout are not a tty'
    fi
    printf 'NOTE: not a tty; live Kitty smoke skipped\n' >&2
    printf 'Kitty conformance: offline PASS\n'
    exit 0
fi

[ -x "$sample" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "sample is missing or not executable: $sample"
    fi
    printf 'NOTE: sample missing; live Kitty smoke skipped\n' >&2
    printf 'Kitty conformance: offline PASS\n'
    exit 0
}

[ -r "$image" ] || {
    if [ "$ran" -eq 0 ]; then
        skip "image is unavailable: $image"
    fi
    printf 'NOTE: image missing; live Kitty smoke skipped\n' >&2
    exit 0
}

if [ -x "$probecap" ]; then
    capabilities=$($probecap --probe --json 2>/dev/null) || capabilities=
    case "$capabilities" in
        *'"protocol":"kitty-graphics"'*|*'"kitty_graphics_ok":true'*)
            printf '\nKitty live smoke (TERMAGE_PROTOCOL=kitty):\n'
            TERMAGE_PROTOCOL=kitty "$sample" "$image" 40 12
            printf '\nKitty conformance smoke completed; verify placement/z/U visually.\n'
            printf 'After exit, terminal-side images must be gone (per-id d=i teardown).\n'
            exit 0
            ;;
        *)
            if [ "$ran" -eq 0 ]; then
                skip 'terminal did not positively report Kitty graphics support'
            fi
            printf 'NOTE: terminal is not Kitty graphics; live smoke skipped\n' >&2
            printf 'Kitty conformance: offline PASS\n'
            exit 0
            ;;
    esac
fi

if [ "$ran" -eq 0 ]; then
    skip 'no usable harness, unit binary, or live Kitty terminal'
fi

printf 'Kitty conformance: offline PASS\n'
exit 0
