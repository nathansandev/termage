// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

// Package termage is the idiomatic Go binding for the termage C library.
//
// It wraps the frozen C ABI (include/termage.h) via cgo and links the
// installed libtermage through pkg-config — the same model termage-sys uses
// by default. Install the library first (`cmake --install build`) or point
// PKG_CONFIG_PATH at a staging prefix; the package contains no C sources.
//
// Ownership:
//   - Context and Image are caller-owned. Call Close when finished.
//   - A finalizer logs if Close was skipped (never silent).
//   - Contexts are not thread-safe; one context per goroutine, or serialize.
//
// Build constraint: unix only (linux, darwin, freebsd, …).
package termage

/*
#cgo pkg-config: termage
#cgo CFLAGS: -std=c17 -D_POSIX_C_SOURCE=200809L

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

// Version and resource-limit constants mirror the public C header macros.
const (
	VersionMajor              = 0
	VersionMinor              = 1
	VersionPatch              = 0
	VersionString             = "0.1.0"
	DefaultProbeTimeoutMs     = 200
	MaxImageDimension         = uint32(16384)
	MaxImagePixels            = uint32(67108864)
	MaxPngUncompressedBytes   = uint32(268435456)
	DefaultBackgroundRGBA     = uint32(0xFF000000)
	KittyGraphicsMaxChunkRaw  = uint32(3072)
)

// Status mirrors termage_status values from the C ABI.
type Status int

// Status values mirror TERMAGE_STATUS_*.
const (
	StatusOK              Status = Status(C.TERMAGE_STATUS_OK)
	StatusInvalidArgument Status = Status(C.TERMAGE_STATUS_INVALID_ARGUMENT)
	StatusOutOfMemory     Status = Status(C.TERMAGE_STATUS_OUT_OF_MEMORY)
	StatusIO              Status = Status(C.TERMAGE_STATUS_IO)
	StatusTimeout         Status = Status(C.TERMAGE_STATUS_TIMEOUT)
	StatusUnsupported     Status = Status(C.TERMAGE_STATUS_UNSUPPORTED)
	StatusDecode          Status = Status(C.TERMAGE_STATUS_DECODE)
	StatusEncode          Status = Status(C.TERMAGE_STATUS_ENCODE)
	StatusProtocol        Status = Status(C.TERMAGE_STATUS_PROTOCOL)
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
	ptr              *C.termage_context
	closed           atomic.Uint32
	writeHandle      cgo.Handle // 0 if unused
	activeAnimations atomic.Int64
}

// Image is an owning handle around termage_image (RGBA8 canonical form).
type Image struct {
	ptr    *C.termage_image
	closed atomic.Uint32
}

// Animation is an owning handle around termage_animation.
//
// An Animation keeps its Context reachable and must be closed before the
// Context. Context.Close returns ErrAnimationLive rather than violating the C
// ABI's bound-handle lifetime rule.
type Animation struct {
	ptr    *C.termage_animation
	closed atomic.Uint32
	ctx    *Context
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
	if ptr == nil {
		if handle != 0 {
			handle.Delete()
		}
		return nil, ErrOutOfMemory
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
	if ctx.activeAnimations.Load() != 0 {
		// Finalizer order is not guaranteed. Keep the finalizer installed so an
		// Animation finalizer can release its C handle first and the context can
		// then be reclaimed without leaking the bound C context.
		log.Print("termage: Context finalized with live Animation; deferring destroy")
		runtime.SetFinalizer(ctx, contextFinalizer)
		return
	}
	log.Print("termage: Context finalized without Close; destroying")
	_ = ctx.Close()
}

// Close destroys the context. It is safe to call more than once, but returns
// ErrAnimationLive until all animations created from it are closed.
func (ctx *Context) Close() error {
	if ctx == nil {
		return nil
	}
	if ctx.activeAnimations.Load() != 0 {
		return ErrAnimationLive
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

// ProbeReadPassthrough reads and consumes bytes which were not capability
// replies. Call after ProbeEnd to recover mixed-stream input losslessly.
func (ctx *Context) ProbeReadPassthrough(capacity int) ([]byte, error) {
	if err := ctx.live(); err != nil {
		return nil, err
	}
	if capacity < 0 {
		return nil, ErrInvalidArgument
	}
	buf := make([]byte, capacity)
	var ptr unsafe.Pointer
	if len(buf) != 0 {
		ptr = unsafe.Pointer(&buf[0])
	}
	var n C.size_t
	st := C.termage_probe_read_passthrough(ctx.ptr, ptr, C.size_t(len(buf)), &n)
	if err := statusError(st); err != nil {
		return nil, err
	}
	return buf[:int(n)], nil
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

// LoadGIF decodes the first/composited GIF frame into an Image.
func (ctx *Context) LoadGIF(data []byte) (*Image, error) {
	return ctx.load(func(out **C.termage_image) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_image_load_gif(ctx.ptr, ptr, n, out)
	})
}

// CreateRGBA copies an RGBA8 buffer into a new Image.
// stride is bytes per row; pass width*4 for tightly packed pixels.
func (ctx *Context) CreateRGBA(rgba []byte, width, height, stride uint32) (*Image, error) {
	if width == 0 || height == 0 || uint64(stride) < uint64(width)*4 {
		return nil, ErrInvalidArgument
	}
	// Check the complete source span before handing the borrowed Go slice to C.
	// This prevents Image_CreateRgba's row copy from reading beyond rgba.
	needed := uint64(stride) * uint64(height)
	if uint64(len(rgba)) < needed {
		return nil, ErrInvalidArgument
	}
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
	if ptr == nil {
		return nil, ErrOutOfMemory
	}
	img := &Image{ptr: ptr}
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

// CreateAnimation creates an empty animation bound to ctx.
func (ctx *Context) CreateAnimation() (*Animation, error) {
	if err := ctx.live(); err != nil {
		return nil, err
	}
	var ptr *C.termage_animation
	st := C.termage_animation_create(ctx.ptr, &ptr)
	if err := statusError(st); err != nil {
		return nil, err
	}
	if ptr == nil {
		return nil, ErrOutOfMemory
	}
	ctx.activeAnimations.Add(1)
	anim := &Animation{ptr: ptr, ctx: ctx}
	runtime.SetFinalizer(anim, animationFinalizer)
	return anim, nil
}

// LoadGIFAnimation decodes all GIF frames into an animation bound to ctx.
func (ctx *Context) LoadGIFAnimation(data []byte) (*Animation, error) {
	return ctx.loadAnimation(func(out **C.termage_animation) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_animation_load_gif(ctx.ptr, ptr, n, out)
	})
}

// LoadWebPAnimation decodes all animated WebP frames into an animation bound
// to ctx.
func (ctx *Context) LoadWebPAnimation(data []byte) (*Animation, error) {
	return ctx.loadAnimation(func(out **C.termage_animation) C.termage_status {
		var ptr unsafe.Pointer
		var n C.size_t
		if len(data) > 0 {
			ptr = unsafe.Pointer(&data[0])
			n = C.size_t(len(data))
		}
		return C.termage_animation_load_webp(ctx.ptr, ptr, n, out)
	})
}

func (ctx *Context) loadAnimation(fn func(**C.termage_animation) C.termage_status) (*Animation, error) {
	if err := ctx.live(); err != nil {
		return nil, err
	}
	var ptr *C.termage_animation
	st := fn(&ptr)
	if err := statusError(st); err != nil {
		return nil, err
	}
	if ptr == nil {
		return nil, ErrOutOfMemory
	}
	ctx.activeAnimations.Add(1)
	anim := &Animation{ptr: ptr, ctx: ctx}
	runtime.SetFinalizer(anim, animationFinalizer)
	return anim, nil
}

func animationFinalizer(anim *Animation) {
	if anim == nil {
		return
	}
	if anim.closed.Load() != 0 {
		return
	}
	log.Print("termage: Animation finalized without Close; destroying")
	_ = anim.Close()
}

// Close destroys the animation. It is safe to call more than once.
func (anim *Animation) Close() error {
	if anim == nil {
		return nil
	}
	if !anim.closed.CompareAndSwap(0, 1) {
		return nil
	}
	runtime.SetFinalizer(anim, nil)
	if anim.ptr != nil {
		C.termage_animation_destroy(anim.ptr)
		anim.ptr = nil
	}
	if anim.ctx != nil {
		anim.ctx.activeAnimations.Add(-1)
		anim.ctx = nil
	}
	return nil
}

func (anim *Animation) live() error {
	if anim == nil || anim.closed.Load() != 0 || anim.ptr == nil || anim.ctx == nil {
		return ErrClosed
	}
	return anim.ctx.live()
}

// FeedFrame copies an RGBA8 frame into the animation.
func (anim *Animation) FeedFrame(rgba []byte, width, height, stride, delayMs uint32) error {
	if err := anim.live(); err != nil {
		return err
	}
	rowBytes := uint64(width) * 4
	if uint64(stride) < rowBytes || uint64(stride)*uint64(height) > uint64(len(rgba)) {
		return ErrInvalidArgument
	}
	var ptr *C.uint8_t
	if len(rgba) != 0 {
		ptr = (*C.uint8_t)(unsafe.Pointer(&rgba[0]))
	}
	return statusError(C.termage_animation_feed_frame(anim.ptr, ptr,
		C.uint32_t(width), C.uint32_t(height), C.uint32_t(stride), C.uint32_t(delayMs)))
}

// SetLoop sets the playback loop count; zero means infinite.
func (anim *Animation) SetLoop(loopCount uint32) error {
	if err := anim.live(); err != nil {
		return err
	}
	return statusError(C.termage_animation_set_loop(anim.ptr, C.uint32_t(loopCount)))
}

// FrameCount returns the number of copied frames.
func (anim *Animation) FrameCount() (uint32, error) {
	if err := anim.live(); err != nil {
		return 0, err
	}
	var count C.uint32_t
	if err := statusError(C.termage_animation_get_frame_count(anim.ptr, &count)); err != nil {
		return 0, err
	}
	return uint32(count), nil
}

// Size returns the common frame dimensions in pixels.
func (anim *Animation) Size() (width, height uint32, err error) {
	if e := anim.live(); e != nil {
		return 0, 0, e
	}
	var w, h C.uint32_t
	if e := statusError(C.termage_animation_get_size(anim.ptr, &w, &h)); e != nil {
		return 0, 0, e
	}
	return uint32(w), uint32(h), nil
}

// FrameDelay returns a frame delay in milliseconds.
func (anim *Animation) FrameDelay(index uint32) (uint32, error) {
	if err := anim.live(); err != nil {
		return 0, err
	}
	var delay C.uint32_t
	if err := statusError(C.termage_animation_get_frame_delay(anim.ptr,
		C.uint32_t(index), &delay)); err != nil {
		return 0, err
	}
	return uint32(delay), nil
}

// FramePixels borrows a frame's RGBA8 bytes until the animation is mutated or
// closed. The returned stride is bytes per row.
func (anim *Animation) FramePixels(index uint32) ([]byte, uint32, error) {
	if err := anim.live(); err != nil {
		return nil, 0, err
	}
	var ptr *C.uint8_t
	var stride C.uint32_t
	if err := statusError(C.termage_animation_get_frame_pixels(anim.ptr,
		C.uint32_t(index), &ptr, &stride)); err != nil {
		return nil, 0, err
	}
	_, height, err := anim.Size()
	if err != nil {
		return nil, 0, err
	}
	length := uint64(stride) * uint64(height)
	maxInt := uint64(^uint(0) >> 1)
	if length > maxInt || (length != 0 && ptr == nil) {
		return nil, 0, ErrProtocol
	}
	if length == 0 {
		return []byte{}, uint32(stride), nil
	}
	return unsafe.Slice((*byte)(unsafe.Pointer(ptr)), int(length)), uint32(stride), nil
}

// Play starts playback and returns the next host deadline. Zero means the
// terminal is driving playback or a finite animation has stopped.
func (anim *Animation) Play(placement *Placement, nowMs uint64) (uint64, error) {
	if err := anim.live(); err != nil {
		return 0, err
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
	var next C.uint64_t
	if err := statusError(C.termage_animation_play(anim.ptr, cPlacePtr,
		C.uint64_t(nowMs), &next)); err != nil {
		return 0, err
	}
	return uint64(next), nil
}

// Tick advances host-driven playback and returns the next host deadline.
func (anim *Animation) Tick(nowMs uint64) (uint64, error) {
	if err := anim.live(); err != nil {
		return 0, err
	}
	var next C.uint64_t
	if err := statusError(C.termage_animation_tick(anim.ptr, C.uint64_t(nowMs), &next)); err != nil {
		return 0, err
	}
	return uint64(next), nil
}

// Stop stops playback.
func (anim *Animation) Stop() error {
	if err := anim.live(); err != nil {
		return err
	}
	return statusError(C.termage_animation_stop(anim.ptr))
}

// Flush pushes bytes emitted by host-driven playback through the bound context.
func (anim *Animation) Flush() error {
	if err := anim.live(); err != nil {
		return err
	}
	return statusError(C.termage_flush(anim.ctx.ptr))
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
