#!/usr/bin/env bash
# Cross-language byte-parity check for the showpng samples (unified tier).
#
# Renders samples/data/chicky_512.png at 40 columns with every forced
# protocol plus piped fallback / none / empty-env runs, and byte-compares
# stdout+stderr across the C, C++, Rust, and Go samples (cmp). Scenarios:
#
#   TERMAGE_PROTOCOL=halfblock|kitty|sixel|iterm2   -> forced protocol
#   kitty is the short selector for the Kitty graphics protocol.
#   TERMAGE_PROTOCOL=none                           -> halfblock (fallback)
#   TERMAGE_PROTOCOL="" (empty, env present)        -> halfblock (TERMAGE_PROTOCOL)
#   (no TERMAGE_PROTOCOL, stdout piped)             -> halfblock (fallback)
#   (no TERMAGE_PROTOCOL, under `script` pty)       -> halfblock (detected)
#     [skipped when util-linux `script` is unavailable]
#
# Exit 0 when every language is byte-identical in every scenario and the
# stderr report matches; exit 1 on any mismatch.
#
# Builds (mirrors the manual verification commands):
#   C:    cc -std=c17 -Wall -Iinclude samples/c/showpng.c build/libtermage.a -lm
#   C++:  g++ -std=c++20 -Wall -Iinclude -Ibindings/cpp/include samples/cpp/showpng.cpp build/libtermage.a -lm
#   Rust: cargo build -q -p termage --example showpng   (workdir bindings/rust)
#   Go:   go build .                                    (workdir samples/go/showpng)
#
# Usage:
#   tools/parity-showpng.sh
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMG="$ROOT/samples/data/chicky_512.png"
COLS=40
WORK="$(mktemp -d "${TMPDIR:-/tmp}/parity-showpng.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

if [[ ! -f "$ROOT/build/libtermage.a" ]]; then
    echo "error: $ROOT/build/libtermage.a not found (run: cmake -B build && cmake --build build -j)" >&2
    exit 1
fi

# The Go binding links the installed library via pkg-config; stage an install
# from the existing build tree so the sample builds without a system install.
STAGE="$WORK/stage"
cmake --install "$ROOT/build" --prefix "$STAGE" >/dev/null
export PKG_CONFIG_PATH="$STAGE/lib/pkgconfig"
export LD_LIBRARY_PATH="$STAGE/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# Go toolchain: prefer ~/.local/bin/go (repo convention), fall back to PATH.
GO_BIN="go"
if [[ -x "$HOME/.local/bin/go" ]]; then
    GO_BIN="$HOME/.local/bin/go"
fi
for tool in cc g++ cargo; do
    command -v "$tool" >/dev/null 2>&1 || { echo "error: required tool not found: $tool" >&2; exit 1; }
done
command -v "$GO_BIN" >/dev/null 2>&1 || { echo "error: go toolchain not found (set GO_BIN)" >&2; exit 1; }

# --- build phase -----------------------------------------------------------

echo "==> building showpng samples"
echo "    c:   cc -std=c17 -Wall -Iinclude samples/c/showpng.c build/libtermage.a -lm"
cc -std=c17 -Wall -Wextra -Wpedantic -Werror -Iinclude samples/c/showpng.c "$ROOT/build/libtermage.a" -lm \
    -o "$WORK/sp_c" || { echo "error: C build failed" >&2; exit 1; }

echo "    cpp: g++ -std=c++20 -Wall -Iinclude -Ibindings/cpp/include samples/cpp/showpng.cpp build/libtermage.a -lm"
g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude -Ibindings/cpp/include samples/cpp/showpng.cpp \
    "$ROOT/build/libtermage.a" -lm -o "$WORK/sp_cpp" || { echo "error: C++ build failed" >&2; exit 1; }

echo "    rust: cargo build -q -p termage --example showpng   (workdir bindings/rust)"
if ! (cd "$ROOT/bindings/rust" && cargo build -q -p termage --example showpng); then
    echo "error: Rust build failed" >&2
    exit 1
fi

echo "    go:  go build -o <tmp>/sp_go .   (workdir samples/go/showpng)"
if ! (cd "$ROOT/samples/go/showpng" && "$GO_BIN" build -o "$WORK/sp_go" .); then
    echo "error: Go build failed" >&2
    exit 1
fi

# --- run phase -------------------------------------------------------------

# Scenarios -> expected "name (source)" in each sample's stderr report.
# "empty" sets TERMAGE_PROTOCOL to the empty string (env present).
# "tty" runs under util-linux `script` when available.
SCENARIOS=(halfblock kitty sixel iterm2 fallback none empty)
declare -A PROTO=( [halfblock]="halfblock (TERMAGE_PROTOCOL)"
                   [kitty]="kitty-graphics (TERMAGE_PROTOCOL)"
                   [sixel]="sixel (TERMAGE_PROTOCOL)"
                   [iterm2]="iterm2 (TERMAGE_PROTOCOL)"
                   [fallback]="halfblock (fallback)"
                   [none]="halfblock (fallback)"
                   [empty]="halfblock (TERMAGE_PROTOCOL)"
                   [tty]="halfblock (detected)" )

HAVE_SCRIPT=0
if command -v script >/dev/null 2>&1; then
    # util-linux script supports -qec; BSD script does not — probe quietly.
    if script -qec "true" /dev/null >/dev/null 2>&1; then
        HAVE_SCRIPT=1
        SCENARIOS+=(tty)
    else
        echo "note: script found but lacks -qec (util-linux); skipping tty scenario"
    fi
else
    echo "note: util-linux script not available; skipping tty scenario"
fi

# Terminal env vars would let detection pick a protocol for the piped
# fallback run; scrub them plus TERMAGE_CELL so every scenario is driven
# solely by TERMAGE_PROTOCOL (TERM=dumb guarantees no env candidate).
SCRUB="TERM_PROGRAM COLORTERM KITTY_WINDOW_ID WEZTERM_EXECUTABLE ITERM_SESSION_ID ALACRITTY_WINDOW_ID GHOSTTY_RESOURCES_PATH KONSOLE_VERSION TMUX STY TERMAGE_CELL TERMAGE_PROTOCOL"

run_example() { # $1=scenario  $2=lang (c|cpp|rust|go)
    local scenario="$1" lang="$2" out="$WORK/$scenario.$lang" dir="" img="" cmd=()
    case "$lang" in
        c)    dir="$ROOT";                      img="$IMG";                                  cmd=("$WORK/sp_c" "$img" "$COLS") ;;
        cpp)  dir="$ROOT";                      img="$IMG";                                  cmd=("$WORK/sp_cpp" "$img" "$COLS") ;;
        rust) dir="$ROOT";                      img="$IMG";                                  cmd=("$ROOT/build/rust/debug/examples/showpng" "$img" "$COLS") ;;
        go)   dir="$ROOT";                      img="$IMG";                                  cmd=("$WORK/sp_go" "$img" "$COLS") ;;
    esac
    (
        cd "$dir" || exit 1
        # shellcheck disable=SC2086
        unset $SCRUB
        export TERM=dumb
        case "$scenario" in
            fallback)
                "${cmd[@]}"
                ;;
            empty)
                export TERMAGE_PROTOCOL=""
                "${cmd[@]}"
                ;;
            none|halfblock|kitty|sixel|iterm2)
                export TERMAGE_PROTOCOL="$scenario"
                "${cmd[@]}"
                ;;
            tty)
                # Pty via util-linux script: probes time out on dumb pty → halfblock (detected).
                # Keep TERMAGE_PROTOCOL unset so detection runs.
                script -qec "TERM=dumb ${cmd[*]}" /dev/null
                ;;
            *)
                echo "error: unknown scenario: $scenario" >&2
                exit 1
                ;;
        esac
    ) >"$out" 2>&1
    echo $? >"$WORK/rc.$scenario.$lang"
}

for scenario in "${SCENARIOS[@]}"; do
    for lang in c cpp rust go; do
        run_example "$scenario" "$lang"
    done
done

# --- compare phase ---------------------------------------------------------

printf '\n%-10s %-6s %-6s %-6s %-6s\n' "scenario" "c" "cpp" "rust" "go"
fail=0
for scenario in "${SCENARIOS[@]}"; do
    expected="showpng: protocol: ${PROTO[$scenario]}"
    row=""
    scenario_ok=1
    for lang in c cpp rust go; do
        out="$WORK/$scenario.$lang"
        ok=1
        [[ "$(cat "$WORK/rc.$scenario.$lang")" == "0" ]] || ok=0
        # For tty, script may wrap output; still require the protocol line and
        # byte-identical across languages. Compare against C as baseline.
        [[ "$lang" == "c" ]] || cmp -s "$WORK/$scenario.c" "$out" || ok=0
        grep -Fq "$expected" "$out" || ok=0
        if [[ "$ok" == "1" ]]; then
            row+="PASS  "
        else
            row+="FAIL  "
            scenario_ok=0
            fail=1
        fi
    done
    printf '%-10s %s\n' "$scenario" "$row"
    if [[ "$scenario_ok" == "1" ]]; then
        printf '%-10s %s\n' "" "$expected"
    else
        # Helpful diagnostics on failure
        for lang in c cpp rust go; do
            echo "  --- $scenario.$lang (rc=$(cat "$WORK/rc.$scenario.$lang")) ---" >&2
            # Show first few lines of stderr-ish content
            head -n 5 "$WORK/$scenario.$lang" >&2 || true
        done
    fi
done

echo
if [[ "$fail" == "0" ]]; then
    echo "parity: all ${#SCENARIOS[@]} scenarios PASS across c/cpp/rust/go (byte-identical)"
    exit 0
fi
echo "parity: FAIL — mismatching scenario outputs kept in $WORK"
# Keep WORK for inspection: disable trap cleanup by copying note
echo "parity: outputs at $WORK (cleaned on shell exit; copy now if needed)"
exit 1
