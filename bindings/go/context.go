// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

/*
#include "termage_cgo.h"
*/
import "C"

import (
	"log"
	"runtime"
	"runtime/cgo"
	"sync/atomic"
	"unsafe"
)

// CellMetrics holds terminal cell geometry cached on a Context after detection.
type CellMetrics struct {
	CellWidthPx  uint32
	CellHeightPx uint32
	GridCols     uint32
	GridRows     uint32
}

// Context is an owning handle around termage_context.
// It is not safe for concurrent use.
type Context struct {
	ptr              *C.termage_context
	closed           atomic.Uint32
	writeHandle      cgo.Handle // 0 if unused
	activeAnimations atomic.Int64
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
		cCfg.cell_resolution = C.termage_cell_resolution(cfg.CellResolution)
		cCfg.cell_dither = C.termage_cell_dither(cfg.CellDither)
		cCfg.blockfit_grid = C.uint32_t(cfg.BlockfitGrid)
		cCfg.blockfit_glyphs = C.termage_blockfit_glyphs(cfg.BlockfitGlyphs)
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
