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
	"sync/atomic"
)

// Image is an owning handle around termage_image (RGBA8 canonical form).
type Image struct {
	ptr    *C.termage_image
	closed atomic.Uint32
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
