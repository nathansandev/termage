// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

// WriteFunc receives emitted terminal bytes. Return a non-nil error to
// surface TERMAGE_STATUS_IO from the library.
type WriteFunc func(p []byte) error

// Config configures a Context. A nil Config in NewContext selects C defaults.
type Config struct {
	// WriteFD is the file descriptor used when WriteFunc is nil.
	// Use -1 for none. Ignored when WriteFunc is set.
	WriteFD int

	// WriteFunc, if non-nil, receives all emitted bytes (preferred over WriteFD).
	WriteFunc WriteFunc

	// ProbeTimeoutMs is the detection probe timeout. 0 selects the C default
	// (TERMAGE_DEFAULT_PROBE_TIMEOUT_MS, 200).
	ProbeTimeoutMs int

	// ProtocolOverride forces a backend; ProtocolNone (0) means auto-detect.
	ProtocolOverride Protocol

	// ColorDepthHint is 0 (auto), 24, 256, or 16.
	ColorDepthHint int

	// BackgroundRGBA is the alpha-composite target. 0 selects opaque black.
	BackgroundRGBA uint32

	// SixelDither enables dithering for the sixel backend.
	SixelDither bool

	// CellResolution selects a cell-renderer preset: 0 inherit, 1 low,
	// 2 medium, 3 high, or 4 extra.
	CellResolution int

	// CellDither selects cell dithering: 0 inherit, 1 off, or 2 Floyd-Steinberg.
	CellDither int

	// BlockfitGrid selects the BlockFit grid size: 0 inherit, or 2, 4, or 8.
	BlockfitGrid uint32

	// BlockfitGlyphs selects the BlockFit glyph set: 0 inherit, 1 minimal,
	// 2 standard, or 3 full.
	BlockfitGlyphs int
}
