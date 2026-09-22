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

// PixelFormat is a packed frame format accepted by PushFrameCopy.
type PixelFormat int

const (
	PixelFormatRGB24  PixelFormat = PixelFormat(C.TERMAGE_PIXFMT_RGB24)
	PixelFormatRGBA32 PixelFormat = PixelFormat(C.TERMAGE_PIXFMT_RGBA32)
	PixelFormatBGRA32 PixelFormat = PixelFormat(C.TERMAGE_PIXFMT_BGRA32)
)

// DropPolicy controls how a full animation queue handles a new frame.
type DropPolicy int

const (
	DropOldest   DropPolicy = DropPolicy(C.TERMAGE_ANIMATION_DROP_OLDEST)
	DropUntilDue DropPolicy = DropPolicy(C.TERMAGE_ANIMATION_DROP_UNTIL_DUE)
	Backpressure DropPolicy = DropPolicy(C.TERMAGE_ANIMATION_BACKPRESSURE)
)

// AnimationOptions configures the bounded streaming queue.
type AnimationOptions struct {
	QueueDepth         uint32
	WorkingSetBytes    uint32
	DropPolicy         DropPolicy
	MaxLatenessNs      uint64
	PreparedQueueDepth uint32
}

// DefaultAnimationOptions returns the defaults used by a new animation.
func DefaultAnimationOptions() AnimationOptions {
	return AnimationOptions{
		QueueDepth:         uint32(C.TERMAGE_ANIMATION_DEFAULT_QUEUE_DEPTH),
		WorkingSetBytes:    uint32(C.TERMAGE_ANIMATION_DEFAULT_WORKING_SET_BYTES),
		DropPolicy:         DropPolicy(C.TERMAGE_ANIMATION_DROP_OLDEST),
		PreparedQueueDepth: 1,
	}
}

type frameRefState struct {
	pinner    runtime.Pinner
	pixels    []byte
	onRelease func()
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

func frameBytesPerPixel(format PixelFormat) (uint64, error) {
	switch format {
	case PixelFormatRGB24:
		return 3, nil
	case PixelFormatRGBA32, PixelFormatBGRA32:
		return 4, nil
	default:
		return 0, ErrUnsupported
	}
}

func validateFramePixels(pixels []byte, width, height, stride uint32,
	format PixelFormat) error {
	bytesPerPixel, err := frameBytesPerPixel(format)
	if err != nil {
		return err
	}
	rowBytes := uint64(width) * bytesPerPixel
	if width == 0 || height == 0 || uint64(stride) < rowBytes ||
		uint64(stride)*uint64(height) > uint64(len(pixels)) {
		return ErrInvalidArgument
	}
	return nil
}

func animationOptionsToC(options AnimationOptions) C.termage_animation_options {
	return C.termage_animation_options{
		struct_size:          C.uint32_t(C.sizeof_termage_animation_options),
		version:              C.uint32_t(C.TERMAGE_ANIMATION_OPTIONS_VERSION),
		queue_depth:          C.uint32_t(options.QueueDepth),
		working_set_bytes:    C.uint32_t(options.WorkingSetBytes),
		drop_policy:          C.termage_animation_drop_policy(options.DropPolicy),
		max_lateness_ns:      C.uint64_t(options.MaxLatenessNs),
		prepared_queue_depth: C.uint32_t(options.PreparedQueueDepth),
		reserved:             0,
	}
}

func releaseFrameRef(userHandle C.uintptr_t) {
	if userHandle == 0 {
		return
	}
	handle := cgo.Handle(userHandle)
	value := handle.Value()
	handle.Delete()
	state, ok := value.(*frameRefState)
	if !ok || state == nil {
		return
	}
	state.pinner.Unpin()
	state.pixels = nil
	if state.onRelease != nil {
		state.onRelease()
	}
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

// PushFrameCopy copies a packed frame into the bounded streaming queue. The
// borrowed Go slice may be reused as soon as this method returns.
func (anim *Animation) PushFrameCopy(pixels []byte, width, height, stride uint32,
	format PixelFormat, ptsNs, durationNs uint64) error {
	if err := anim.live(); err != nil {
		return err
	}
	if err := validateFramePixels(pixels, width, height, stride, format); err != nil {
		return err
	}
	var pixelsPtr *C.uint8_t
	if len(pixels) != 0 {
		pixelsPtr = (*C.uint8_t)(unsafe.Pointer(&pixels[0]))
	}
	status := C.termage_cgo_push_frame_copy(
		anim.ptr, pixelsPtr, C.uint32_t(width), C.uint32_t(height),
		C.uint32_t(stride), C.termage_pixel_format(format), C.uint64_t(ptsNs),
		C.uint64_t(durationNs))
	runtime.KeepAlive(pixels)
	return statusError(status)
}

// PushFrameRef transfers a pinned pixel slice to the animation queue. The
// release callback runs exactly once when the C layer no longer uses the
// frame, or synchronously when C rejects the transferred reference.
func (anim *Animation) PushFrameRef(pixels []byte, width, height, stride uint32,
	format PixelFormat, ptsNs, durationNs uint64, onRelease func()) error {
	if err := anim.live(); err != nil {
		return err
	}
	if err := validateFramePixels(pixels, width, height, stride, format); err != nil {
		return err
	}

	state := &frameRefState{pixels: pixels, onRelease: onRelease}
	state.pinner.Pin(&pixels[0])
	handle := cgo.NewHandle(state)
	status := C.termage_cgo_push_frame_ref(
		anim.ptr, (*C.uint8_t)(unsafe.Pointer(&pixels[0])), C.uint32_t(width),
		C.uint32_t(height), C.uint32_t(stride), C.termage_pixel_format(format),
		C.uint64_t(ptsNs), C.uint64_t(durationNs),
		C.termage_handle_to_ptr(C.uintptr_t(handle)))
	runtime.KeepAlive(pixels)
	return statusError(status)
}

// EndStream marks the source complete after queued frames are consumed.
func (anim *Animation) EndStream() error {
	if err := anim.live(); err != nil {
		return err
	}
	return statusError(C.termage_animation_end_stream(anim.ptr))
}

// SetOptions replaces the streaming queue configuration. A nil options
// pointer restores the C defaults.
func (anim *Animation) SetOptions(options *AnimationOptions) error {
	if err := anim.live(); err != nil {
		return err
	}
	value := DefaultAnimationOptions()
	if options != nil {
		value = *options
	}
	cOptions := animationOptionsToC(value)
	return statusError(C.termage_animation_set_options(anim.ptr, &cOptions))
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
