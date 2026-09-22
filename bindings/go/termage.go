// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

// Package termage is the idiomatic Go binding for the termage C library.
//
// It wraps the frozen C ABI (include/termage.h) via cgo and uses the committed
// amalgamation by default. The termage_system build tag opts into linking an
// installed libtermage through pkg-config.
//
// Ownership:
//   - Context and Image are caller-owned. Call Close when finished.
//   - A finalizer logs if Close was skipped (never silent).
//   - Contexts are not thread-safe; one context per goroutine, or serialize.
//
// Build constraint: unix only (linux, darwin, freebsd, …).
package termage

/*
#include "termage_cgo.h"
*/
import "C"

import (
	"runtime/cgo"
	"unsafe"
)

// Version and resource-limit constants mirror the public C header macros.
const (
	VersionMajor             = 0
	VersionMinor             = 1
	VersionPatch             = 0
	VersionString            = "0.1.0"
	DefaultProbeTimeoutMs    = 200
	MaxImageDimension        = uint32(16384)
	MaxImagePixels           = uint32(67108864)
	MaxPngUncompressedBytes  = uint32(268435456)
	DefaultBackgroundRGBA    = uint32(0xFF000000)
	KittyGraphicsMaxChunkRaw = uint32(3072)
)

// Version returns the library version string (static storage in C).
func Version() string {
	return C.GoString(C.termage_version())
}

// StatusString returns the C status name for debugging.
func StatusString(code int) string {
	return C.GoString(C.termage_status_string(C.termage_status(code)))
}

//export termageGoWrite
func termageGoWrite(userHandle C.uintptr_t, data unsafe.Pointer, size C.size_t) (ret C.int) {
	ret = 1
	defer func() {
		if recover() != nil {
			/* A Go panic must never cross the C callback boundary. */
			ret = 1
		}
	}()
	if userHandle == 0 {
		return 1
	}
	h := cgo.Handle(userHandle)
	fn, ok := h.Value().(WriteFunc)
	if !ok || fn == nil {
		return 1
	}
	var buf []byte
	if size > 0 && data != nil {
		buf = unsafe.Slice((*byte)(data), int(size))
	}
	if err := fn(buf); err != nil {
		return 1
	}
	return 0
}

//export termageGoReleaseFrameRef
func termageGoReleaseFrameRef(userHandle C.uintptr_t) {
	defer func() {
		if recover() != nil {
			return
		}
	}()
	releaseFrameRef(userHandle)
}
