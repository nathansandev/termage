// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

// Package termage is the idiomatic Go binding for the termage C library.
//
// It wraps the frozen C ABI (include/termage.h) via cgo, compiling the
// library sources from contrib/ directly into the package — no external
// libtermage install is required.
//
// Ownership:
//   - Context and Image are caller-owned. Call Close when finished.
//   - A finalizer logs if Close was skipped (never silent).
//   - Contexts are not thread-safe; one context per goroutine, or serialize.
//
// Build constraint: unix only (linux, darwin, freebsd, …).
package termage

/*
#cgo CFLAGS: -std=c17 -D_POSIX_C_SOURCE=200809L -DHAVE_CONFIG_H
#cgo CFLAGS: -I${SRCDIR}/contrib -I${SRCDIR}/contrib/include
#cgo CFLAGS: -I${SRCDIR}/contrib/src -I${SRCDIR}/contrib/src/core
#cgo CFLAGS: -I${SRCDIR}/contrib/src/backends -I${SRCDIR}/contrib/src/codec
#cgo CFLAGS: -I${SRCDIR}/contrib/src/detect -I${SRCDIR}/contrib/src/passthrough
#cgo CFLAGS: -I${SRCDIR}/contrib/vendor/miniz -I${SRCDIR}/contrib/vendor/jpeg
#cgo CFLAGS: -I${SRCDIR}/contrib/vendor/webp
#cgo LDFLAGS: -lm

#include <stdint.h>
#include <stdlib.h>
#include "termage.h"

extern int termageGoWrite(uintptr_t user_handle, void *data, size_t size);

// Cast Handle values in C so Go checkptr does not see uintptr→pointer.
static void *termage_handle_to_ptr(uintptr_t h)
{
	return (void *)h;
}

static uintptr_t termage_ptr_to_handle(void *p)
{
	return (uintptr_t)p;
}

static int termage_cgo_write(void *user_data, const void *data, size_t size)
{
	return termageGoWrite(termage_ptr_to_handle(user_data), (void *)data, size);
}

static termage_write_fn termage_cgo_write_fn(void)
{
	return termage_cgo_write;
}
*/
import "C"

import (
	"fmt"
	"log"
	"runtime"
	"runtime/cgo"
	"sync/atomic"
	"unsafe"
)

// Protocol is a terminal image protocol selected by detection or override.
type Protocol int

// Protocol values mirror termage_protocol.
const (
	ProtocolNone      Protocol = Protocol(C.TERMAGE_PROTOCOL_NONE)
	ProtocolHalfblock Protocol = Protocol(C.TERMAGE_PROTOCOL_HALFBLOCK)
	ProtocolSixel     Protocol = Protocol(C.TERMAGE_PROTOCOL_SIXEL)
	ProtocolITerm2    Protocol = Protocol(C.TERMAGE_PROTOCOL_ITERM2)
	ProtocolKittyGraphics     Protocol = Protocol(C.TERMAGE_PROTOCOL_KITTY_GRAPHICS)
)

// String returns a stable name for the protocol.
func (p Protocol) String() string {
	switch p {
	case ProtocolNone:
		return "none"
	case ProtocolHalfblock:
		return "halfblock"
	case ProtocolSixel:
		return "sixel"
	case ProtocolITerm2:
		return "iterm2"
	case ProtocolKittyGraphics:
		return "kitty-graphics"
	default:
		return fmt.Sprintf("protocol(%d)", int(p))
	}
}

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
}

// CellMetrics holds terminal cell geometry cached on a Context after detection.
type CellMetrics struct {
	CellWidthPx  uint32
	CellHeightPx uint32
	GridCols     uint32
	GridRows     uint32
}

// Placement controls how an image is fitted into the terminal grid.
// A nil Placement in Draw selects C defaults (natural size, aspect preserved).
type Placement struct {
	Cols           uint32 // 0 = natural size
	Rows           uint32
	PreserveAspect bool   // default true when using DefaultPlacement
	HAlign         int32  // -1 left, 0 center, 1 right
	VAlign         int32  // -1 top, 0 middle, 1 bottom
	ZIndex         int32  // Kitty graphics protocol only; 0 = text layer
	OffsetXPx      uint32 // Kitty graphics protocol precise placement
	OffsetYPx      uint32
}

// DefaultPlacement returns a placement with preserve-aspect enabled and
// the given column width (rows = 0 = natural).
func DefaultPlacement(cols uint32) Placement {
	return Placement{
		Cols:           cols,
		PreserveAspect: true,
	}
}

// Context is an owning handle around termage_context.
// It is not safe for concurrent use.
type Context struct {
	ptr         *C.termage_context
	closed      atomic.Uint32
	writeHandle cgo.Handle // 0 if unused
}

// Image is an owning handle around termage_image (RGBA8 canonical form).
type Image struct {
	ptr    *C.termage_image
	closed atomic.Uint32
	// ctx keeps the creating Context reachable while the image is live so
	// callers can Draw without the context being collected early. The C
	// implementation currently treats images as independently owned.
	ctx *Context
}

// Version returns the library version string (static storage in C).
func Version() string {
	return C.GoString(C.termage_version())
}

// StatusString returns the C status name for debugging.
func StatusString(code int) string {
	return C.GoString(C.termage_status_string(C.termage_status(code)))
}

// NewContext creates a termage context. cfg may be nil for defaults.
// The returned Context must be Close'd; a finalizer logs if Close is skipped.
func NewContext(cfg *Config) (*Context, error) {
	var cCfg C.termage_config
	var cCfgPtr *C.termage_config
	var handle cgo.Handle

	if cfg != nil {
		cCfg.write_fd = C.int(-1)
		if cfg.WriteFunc != nil {
			handle = cgo.NewHandle(cfg.WriteFunc)
			cCfg.write_fn = C.termage_cgo_write_fn()
			// Convert via C to avoid Go checkptr uintptr→pointer diagnostics.
			cCfg.write_user_data = C.termage_handle_to_ptr(C.uintptr_t(handle))
		} else {
			cCfg.write_fd = C.int(cfg.WriteFD)
			cCfg.write_fn = nil
			cCfg.write_user_data = nil
		}
		cCfg.probe_timeout_ms = C.int(cfg.ProbeTimeoutMs)
		cCfg.protocol_override = C.int(cfg.ProtocolOverride)
		cCfg.color_depth_hint = C.int(cfg.ColorDepthHint)
		cCfg.background_rgba = C.uint32_t(cfg.BackgroundRGBA)
		if cfg.SixelDither {
			cCfg.sixel_dither = 1
		}
		cCfgPtr = &cCfg
	}

	var ptr *C.termage_context
	st := C.termage_context_create(&ptr, cCfgPtr)
	if err := statusError(st); err != nil {
		if handle != 0 {
			handle.Delete()
		}
		return nil, err
	}

	ctx := &Context{ptr: ptr, writeHandle: handle}
	runtime.SetFinalizer(ctx, contextFinalizer)
	return ctx, nil
}

func contextFinalizer(ctx *Context) {
	if ctx == nil {
		return
	}
	if ctx.closed.Load() != 0 {
		return
	}
	log.Print("termage: Context finalized without Close; destroying")
	_ = ctx.Close()
}

// Close destroys the context. It is safe to call more than once.
func (ctx *Context) Close() error {
	if ctx == nil {
		return nil
	}
	if !ctx.closed.CompareAndSwap(0, 1) {
		return nil
	}
	runtime.SetFinalizer(ctx, nil)
	if ctx.ptr != nil {
		C.termage_context_destroy(ctx.ptr)
		ctx.ptr = nil
	}
	if ctx.writeHandle != 0 {
		ctx.writeHandle.Delete()
		ctx.writeHandle = 0
	}
	return nil
}

func (ctx *Context) live() error {
	if ctx == nil || ctx.closed.Load() != 0 || ctx.ptr == nil {
		return ErrClosed
	}
	return nil
}

// Detect probes ttyFd and caches the negotiated protocol on the context.
func (ctx *Context) Detect(ttyFd int) (Protocol, error) {
	if err := ctx.live(); err != nil {
		return ProtocolNone, err
	}
	st := C.termage_detect(ctx.ptr, C.int(ttyFd))
	if err := statusError(st); err != nil {
		return ProtocolNone, err
	}
	return ctx.Protocol()
}

// Protocol returns the currently resolved protocol (None until detect/override).
func (ctx *Context) Protocol() (Protocol, error) {
	if err := ctx.live(); err != nil {
		return ProtocolNone, err
	}
	var p C.termage_protocol
	st := C.termage_context_get_protocol(ctx.ptr, &p)
	if err := statusError(st); err != nil {
		return ProtocolNone, err
	}
	return Protocol(p), nil
}

// CellMetrics returns cached cell geometry.
func (ctx *Context) CellMetrics() (CellMetrics, error) {
	var out CellMetrics
	if err := ctx.live(); err != nil {
		return out, err
	}
	var m C.termage_cell_metrics
	st := C.termage_context_get_cell_metrics(ctx.ptr, &m)
	if err := statusError(st); err != nil {
		return out, err
	}
	out = CellMetrics{
		CellWidthPx:  uint32(m.cell_width_px),
		CellHeightPx: uint32(m.cell_height_px),
		GridCols:     uint32(m.grid_cols),
		GridRows:     uint32(m.grid_rows),
	}
	return out, nil
}

// ProbeBegin starts host-driven capability probing.
func (ctx *Context) ProbeBegin() error {
	if err := ctx.live(); err != nil {
		return err
	}
	return statusError(C.termage_probe_begin(ctx.ptr))
}

// ProbeFeed forwards terminal response bytes during host-driven probing.
func (ctx *Context) ProbeFeed(data []byte) error {
	if err := ctx.live(); err != nil {
		return err
	}
	var ptr unsafe.Pointer
	var n C.size_t
	if len(data) > 0 {
		ptr = unsafe.Pointer(&data[0])
		n = C.size_t(len(data))
	}
	return statusError(C.termage_probe_feed(ctx.ptr, ptr, n))
}

// ProbeEnd finishes host-driven probing and returns the resolved protocol.
func (ctx *Context) ProbeEnd() (Protocol, error) {
	if err := ctx.live(); err != nil {
		return ProtocolNone, err
	}
	var p C.termage_protocol
	st := C.termage_probe_end(ctx.ptr, &p)
	if err := statusError(st); err != nil {
		return ProtocolNone, err
	}
	return Protocol(p), nil
}

// Load sniffs image format from magic bytes and decodes into an Image.
func (ctx *Context) Load(data []byte) (*Image, error) {
	return ctx.load(func(out **C.termage_image) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_image_load(ctx.ptr, ptr, n, out)
	})
}

// LoadFile reads path and sniffs/decodes the image.
func (ctx *Context) LoadFile(path string) (*Image, error) {
	cPath := C.CString(path)
	defer C.free(unsafe.Pointer(cPath))
	return ctx.load(func(out **C.termage_image) C.termage_status {
		return C.termage_image_load_file(ctx.ptr, cPath, out)
	})
}

// LoadPNG decodes PNG bytes (format mismatch → ErrDecode).
func (ctx *Context) LoadPNG(data []byte) (*Image, error) {
	return ctx.load(func(out **C.termage_image) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_image_load_png(ctx.ptr, ptr, n, out)
	})
}

// LoadPNGFile loads a PNG from path.
func (ctx *Context) LoadPNGFile(path string) (*Image, error) {
	cPath := C.CString(path)
	defer C.free(unsafe.Pointer(cPath))
	return ctx.load(func(out **C.termage_image) C.termage_status {
		return C.termage_image_load_png_file(ctx.ptr, cPath, out)
	})
}

// LoadJPEG decodes JPEG bytes.
func (ctx *Context) LoadJPEG(data []byte) (*Image, error) {
	return ctx.load(func(out **C.termage_image) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_image_load_jpeg(ctx.ptr, ptr, n, out)
	})
}

// LoadWebP decodes WebP bytes.
func (ctx *Context) LoadWebP(data []byte) (*Image, error) {
	return ctx.load(func(out **C.termage_image) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_image_load_webp(ctx.ptr, ptr, n, out)
	})
}

// CreateRGBA copies an RGBA8 buffer into a new Image.
// stride is bytes per row; pass width*4 for tightly packed pixels.
func (ctx *Context) CreateRGBA(rgba []byte, width, height, stride uint32) (*Image, error) {
	return ctx.load(func(out **C.termage_image) C.termage_status {
		var ptr *C.uint8_t
		if len(rgba) > 0 {
			ptr = (*C.uint8_t)(unsafe.Pointer(&rgba[0]))
		}
		return C.termage_image_create_rgba(ctx.ptr, ptr,
			C.uint32_t(width), C.uint32_t(height), C.uint32_t(stride), out)
	})
}

func (ctx *Context) load(fn func(**C.termage_image) C.termage_status) (*Image, error) {
	if err := ctx.live(); err != nil {
		return nil, err
	}
	var ptr *C.termage_image
	st := fn(&ptr)
	if err := statusError(st); err != nil {
		return nil, err
	}
	img := &Image{ptr: ptr, ctx: ctx}
	runtime.SetFinalizer(img, imageFinalizer)
	return img, nil
}

func imageFinalizer(img *Image) {
	if img == nil {
		return
	}
	if img.closed.Load() != 0 {
		return
	}
	log.Print("termage: Image finalized without Close; destroying")
	_ = img.Close()
}

// Close destroys the image. Safe to call more than once.
func (img *Image) Close() error {
	if img == nil {
		return nil
	}
	if !img.closed.CompareAndSwap(0, 1) {
		return nil
	}
	runtime.SetFinalizer(img, nil)
	if img.ptr != nil {
		C.termage_image_destroy(img.ptr)
		img.ptr = nil
	}
	img.ctx = nil
	return nil
}

// Size returns the image dimensions in pixels.
func (img *Image) Size() (width, height uint32, err error) {
	if img == nil || img.closed.Load() != 0 || img.ptr == nil {
		return 0, 0, ErrClosed
	}
	var w, h C.uint32_t
	st := C.termage_image_get_size(img.ptr, &w, &h)
	if e := statusError(st); e != nil {
		return 0, 0, e
	}
	return uint32(w), uint32(h), nil
}

// Draw renders img using placement (nil = C defaults).
func (ctx *Context) Draw(img *Image, placement *Placement) error {
	if err := ctx.live(); err != nil {
		return err
	}
	if img == nil || img.closed.Load() != 0 || img.ptr == nil {
		return ErrClosed
	}
	var cPlace C.termage_placement
	var cPlacePtr *C.termage_placement
	if placement != nil {
		cPlace.cols = C.uint32_t(placement.Cols)
		cPlace.rows = C.uint32_t(placement.Rows)
		if placement.PreserveAspect {
			cPlace.preserve_aspect = 1
		}
		cPlace.halign = C.int32_t(placement.HAlign)
		cPlace.valign = C.int32_t(placement.VAlign)
		cPlace.z_index = C.int32_t(placement.ZIndex)
		cPlace.offset_x_px = C.uint32_t(placement.OffsetXPx)
		cPlace.offset_y_px = C.uint32_t(placement.OffsetYPx)
		cPlacePtr = &cPlace
	}
	return statusError(C.termage_draw(ctx.ptr, img.ptr, cPlacePtr))
}

// ClearScreen clears the terminal image layer via the active backend.
func (ctx *Context) ClearScreen() error {
	if err := ctx.live(); err != nil {
		return err
	}
	return statusError(C.termage_clear_screen(ctx.ptr))
}

// ClearRegion clears a rectangular cell region.
func (ctx *Context) ClearRegion(col, row, cols, rows uint32) error {
	if err := ctx.live(); err != nil {
		return err
	}
	return statusError(C.termage_clear_region(ctx.ptr,
		C.uint32_t(col), C.uint32_t(row), C.uint32_t(cols), C.uint32_t(rows)))
}

// Flush pushes buffered output to the configured sink.
func (ctx *Context) Flush() error {
	if err := ctx.live(); err != nil {
		return err
	}
	return statusError(C.termage_flush(ctx.ptr))
}

//export termageGoWrite
func termageGoWrite(userHandle C.uintptr_t, data unsafe.Pointer, size C.size_t) C.int {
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

type statusErrorCode struct {
	sentinel error
	code     C.termage_status
	msg      string
}

func (e *statusErrorCode) Error() string {
	if e.msg != "" {
		return e.msg
	}
	return e.sentinel.Error()
}

func (e *statusErrorCode) Unwrap() error {
	return e.sentinel
}

func statusError(st C.termage_status) error {
	if st == C.TERMAGE_STATUS_OK {
		return nil
	}
	sentinel := mapStatus(st)
	msg := C.GoString(C.termage_status_string(st))
	return &statusErrorCode{
		sentinel: sentinel,
		code:     st,
		msg:      fmt.Sprintf("termage: %s", msg),
	}
}

func mapStatus(st C.termage_status) error {
	switch st {
	case C.TERMAGE_STATUS_INVALID_ARGUMENT:
		return ErrInvalidArgument
	case C.TERMAGE_STATUS_OUT_OF_MEMORY:
		return ErrOutOfMemory
	case C.TERMAGE_STATUS_IO:
		return ErrIO
	case C.TERMAGE_STATUS_TIMEOUT:
		return ErrTimeout
	case C.TERMAGE_STATUS_UNSUPPORTED:
		return ErrUnsupported
	case C.TERMAGE_STATUS_DECODE:
		return ErrDecode
	case C.TERMAGE_STATUS_ENCODE:
		return ErrEncode
	case C.TERMAGE_STATUS_PROTOCOL:
		return ErrProtocol
	default:
		return fmt.Errorf("termage: status %d", int(st))
	}
}
