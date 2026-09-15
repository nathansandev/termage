// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

// Command showpng renders an image file to the terminal via termage.
//
// It auto-detects the terminal graphics protocol (Kitty graphics / iTerm2 / SIXEL /
// halfblock), honoring TERMAGE_PROTOCOL when set (presence check — empty
// string still counts). If the resolved protocol is none, detection fails,
// or stdout is not a tty, it falls back to a forced halfblock context so
// piped/CI output stays deterministic.
//
// Viewer layout: writes a fresh newline before drawing so the image starts
// below existing content, then another newline after a successful flush so
// the shell prompt lands below the image (not on top of it).
//
//	showpng <file> [cols] [rows]
package main

import (
	"fmt"
	"os"
	"runtime"
	"strconv"

	"github.com/nathansandev/termage/bindings/go/termage"
)

// stdoutIsTTY reports whether stdout is a character device (presence-style
// isatty). Pure Go — no x/term dependency — matching C isatty(STDOUT_FILENO).
func stdoutIsTTY() bool {
	fi, err := os.Stdout.Stat()
	if err != nil {
		return false
	}
	return fi.Mode()&os.ModeCharDevice != 0
}

func main() {
	if len(os.Args) < 2 {
		fmt.Fprintf(os.Stderr, "usage: showpng <file> [cols] [rows]\n")
		os.Exit(1)
	}
	path := os.Args[1]
	cols := uint32(40)
	rows := uint32(0)
	if len(os.Args) >= 3 {
		v, err := strconv.ParseUint(os.Args[2], 10, 32)
		if err != nil {
			fmt.Fprintf(os.Stderr, "showpng: bad cols: %v\n", err)
			os.Exit(1)
		}
		cols = uint32(v)
	}
	if len(os.Args) >= 4 {
		v, err := strconv.ParseUint(os.Args[3], 10, 32)
		if err != nil {
			fmt.Fprintf(os.Stderr, "showpng: bad rows: %v\n", err)
			os.Exit(1)
		}
		rows = uint32(v)
	}

	// Auto-detect (ProtocolOverride 0). The library honors the
	// TERMAGE_PROTOCOL environment variable when it is set.
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: int(os.Stdout.Fd()),
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "showpng: context: %v\n", err)
		os.Exit(1)
	}

	// Presence check: empty TERMAGE_PROTOCOL="" still counts as set.
	// os.LookupEnv — NOT os.Getenv, which treats "" as unset.
	_, envSet := os.LookupEnv("TERMAGE_PROTOCOL")

	_, detectErr := ctx.Detect(int(os.Stdout.Fd()))
	proto := termage.ProtocolNone
	if p, perr := ctx.Protocol(); perr == nil {
		proto = p
	}

	// Unified fallback/source rule (C/C++/Rust/Go):
	// - env set: honor resolved protocol; None → halfblock fallback.
	// - env unset: detect; fallback if detect failed, resolved None, or
	//   stdout is not a tty. Keep halfblock when it was genuinely detected.
	var source string
	if proto == termage.ProtocolNone ||
		(!envSet && (detectErr != nil || !stdoutIsTTY())) {
		_ = ctx.Close()
		ctx, err = termage.NewContext(&termage.Config{
			WriteFD:          int(os.Stdout.Fd()),
			ProtocolOverride: termage.ProtocolHalfblock,
		})
		if err != nil {
			fmt.Fprintf(os.Stderr, "showpng: context: %v\n", err)
			os.Exit(1)
		}
		proto = termage.ProtocolHalfblock
		source = "fallback"
	} else if envSet {
		source = "TERMAGE_PROTOCOL"
	} else {
		source = "detected"
	}

	fmt.Fprintf(os.Stderr, "showpng: protocol: %s (%s)\n", proto, source)

	img, err := ctx.LoadFile(path)
	if err != nil {
		fmt.Fprintf(os.Stderr, "showpng: load: %v\n", err)
		os.Exit(1)
	}
	defer img.Close()

	place := termage.Placement{
		Cols:           cols,
		Rows:           rows,
		PreserveAspect: true,
	}

	// Fresh line below existing content before the image.
	fmt.Println()
	_ = os.Stdout.Sync()

	if err := ctx.Draw(img, &place); err != nil {
		fmt.Fprintf(os.Stderr, "showpng: draw: %v\n", err)
		os.Exit(1)
	}
	if err := ctx.Flush(); err != nil {
		fmt.Fprintf(os.Stderr, "showpng: flush: %v\n", err)
		os.Exit(1)
	}

	// Leave the cursor below the image for the shell prompt.
	fmt.Println()
	_ = os.Stdout.Sync()

	// Viewer semantics: do NOT Close the context on the success path.
	// Close removes the Kitty IDs owned by this context and flushes the cleanup
	// to the terminal, which would erase the image we just drew. Like
	// `kitty +kitten icat`, the image must persist after we exit; the OS
	// reclaims the context at process exit. KeepAlive pins the context so the
	// finalizer cannot run before exit (Go never runs finalizers at exit).
	// The error paths above still Close the context — nothing was drawn yet,
	// so the cleanup is harmless there.
	runtime.KeepAlive(ctx)
}
