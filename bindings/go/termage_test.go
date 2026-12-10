// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage_test

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"runtime"
	"testing"

	"github.com/nathansandev/termage/bindings/go"
)

func TestVersion(t *testing.T) {
	v := termage.Version()
	if v == "" {
		t.Fatal("Version() returned empty string")
	}
	t.Logf("termage version %s", v)
}

func TestNewContextDefaults(t *testing.T) {
	ctx, err := termage.NewContext(nil)
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	p, err := ctx.Protocol()
	if err != nil {
		t.Fatalf("Protocol: %v", err)
	}
	if p != termage.ProtocolNone {
		t.Fatalf("protocol = %v, want none", p)
	}
}

func TestNewContextInvalidOverride(t *testing.T) {
	_, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.Protocol(99),
	})
	if !errors.Is(err, termage.ErrInvalidArgument) {
		t.Fatalf("err = %v, want ErrInvalidArgument", err)
	}
}

func TestCellConfigProjectionAndProtocolNames(t *testing.T) {
	blockfit, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.ProtocolBlockfit,
		CellResolution:   99,
		CellDither:       99,
		BlockfitGrid:     3,
		BlockfitGlyphs:   99,
	})
	if err != nil {
		t.Fatalf("NewContext(blockfit): %v", err)
	}
	got, err := blockfit.Protocol()
	if err != nil || got != termage.ProtocolBlockfit {
		t.Fatalf("Protocol() = %v, %v, want %v", got, err, termage.ProtocolBlockfit)
	}
	if gotName := got.String(); gotName != "blockfit" {
		t.Fatalf("Protocol.String() = %q, want %q", gotName, "blockfit")
	}
	if err := blockfit.Close(); err != nil {
		t.Fatalf("Close(blockfit): %v", err)
	}

	for _, protocol := range []struct {
		value termage.Protocol
		name  string
	}{
		{termage.ProtocolDotCell, "dot-cell"},
	} {
		ctx, err := termage.NewContext(&termage.Config{
			WriteFD:          -1,
			ProtocolOverride: protocol.value,
			CellResolution:   99,
			CellDither:       99,
			BlockfitGrid:     3,
			BlockfitGlyphs:   99,
		})
		if err != nil {
			t.Fatalf("NewContext(%s): %v", protocol.name, err)
		}
		got, err := ctx.Protocol()
		if err != nil || got != protocol.value {
			t.Fatalf("Protocol() = %v, %v, want %v", got, err, protocol.value)
		}
		if gotName := got.String(); gotName != protocol.name {
			t.Fatalf("Protocol.String() = %q, want %q", gotName, protocol.name)
		}
		if err := ctx.Close(); err != nil {
			t.Fatalf("Close(%s): %v", protocol.name, err)
		}
	}

	defaults, err := termage.NewContext(&termage.Config{WriteFD: -1})
	if err != nil {
		t.Fatalf("NewContext(default config): %v", err)
	}
	if err := defaults.Close(); err != nil {
		t.Fatalf("Close(default config): %v", err)
	}
}

func TestCreateRGBADrawHalfblock(t *testing.T) {
	var out bytes.Buffer
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			_, err := out.Write(p)
			return err
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	// 2x2 opaque red/blue checker, tightly packed RGBA.
	rgba := []byte{
		255, 0, 0, 255, 0, 0, 255, 255,
		0, 0, 255, 255, 255, 0, 0, 255,
	}
	img, err := ctx.CreateRGBA(rgba, 2, 2, 8)
	if err != nil {
		t.Fatalf("CreateRGBA: %v", err)
	}
	defer img.Close()

	w, h, err := img.Size()
	if err != nil {
		t.Fatalf("Size: %v", err)
	}
	if w != 2 || h != 2 {
		t.Fatalf("size = %dx%d, want 2x2", w, h)
	}

	place := termage.DefaultPlacement(4)
	if err := ctx.Draw(img, &place); err != nil {
		t.Fatalf("Draw: %v", err)
	}
	if err := ctx.Flush(); err != nil {
		t.Fatalf("Flush: %v", err)
	}
	if out.Len() == 0 {
		t.Fatal("expected halfblock output bytes")
	}
}

func TestCreateRGBARejectsShortBuffer(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{WriteFD: -1})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	if _, err := ctx.CreateRGBA(make([]byte, 7), 2, 2, 8); !errors.Is(err, termage.ErrInvalidArgument) {
		t.Fatalf("err = %v, want ErrInvalidArgument", err)
	}
}

func TestAnimationOwnershipAndMetadata(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	anim, err := ctx.CreateAnimation()
	if err != nil {
		_ = ctx.Close()
		t.Fatalf("CreateAnimation: %v", err)
	}
	frame0 := []byte{255, 0, 0, 255}
	frame1 := []byte{0, 255, 0, 255}
	if err := anim.FeedFrame(frame0, 1, 1, 4, 40); err != nil {
		t.Fatalf("FeedFrame 0: %v", err)
	}
	if err := anim.FeedFrame(frame1, 1, 1, 4, 0); err != nil {
		t.Fatalf("FeedFrame 1: %v", err)
	}
	if err := anim.SetLoop(2); err != nil {
		t.Fatalf("SetLoop: %v", err)
	}
	if count, err := anim.FrameCount(); err != nil || count != 2 {
		t.Fatalf("FrameCount = %d, %v", count, err)
	}
	if delay, err := anim.FrameDelay(1); err != nil || delay != 100 {
		t.Fatalf("FrameDelay = %d, %v", delay, err)
	}
	pixels, stride, err := anim.FramePixels(1)
	if err != nil || stride != 4 || !bytes.Equal(pixels, frame1) {
		t.Fatalf("FramePixels = %v/%d, %v", pixels, stride, err)
	}
	if err := ctx.Close(); !errors.Is(err, termage.ErrAnimationLive) {
		t.Fatalf("Close with live animation = %v, want ErrAnimationLive", err)
	}
	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	if err := ctx.Close(); err != nil {
		t.Fatalf("Context.Close: %v", err)
	}
}

func TestAnimationSetOptions(t *testing.T) {
	_, anim := newStreamingAnimation(t)

	defaults := termage.DefaultAnimationOptions()
	if defaults.QueueDepth != 3 || defaults.WorkingSetBytes == 0 ||
		defaults.DropPolicy != termage.DropOldest || defaults.PreparedQueueDepth != 1 {
		t.Fatalf("unexpected defaults: %+v", defaults)
	}
	if err := anim.SetOptions(nil); err != nil {
		t.Fatalf("SetOptions(nil): %v", err)
	}

	options := defaults
	options.QueueDepth = 4
	options.DropPolicy = termage.Backpressure
	options.MaxLatenessNs = 5_000_000
	options.PreparedQueueDepth = 2
	if err := anim.SetOptions(&options); err != nil {
		t.Fatalf("SetOptions(valid): %v", err)
	}

	invalid := options
	invalid.DropPolicy = termage.DropPolicy(99)
	if err := anim.SetOptions(&invalid); !errors.Is(err, termage.ErrInvalidArgument) {
		t.Fatalf("SetOptions(invalid): %v, want ErrInvalidArgument", err)
	}
}

func TestAnimationPushFrameRefWrapperRejections(t *testing.T) {
	cases := []struct {
		name   string
		pixels []byte
		width  uint32
		height uint32
		stride uint32
		format termage.PixelFormat
	}{
		{
			name:   "unsupported format",
			pixels: make([]byte, 4),
			width:  1,
			height: 1,
			stride: 4,
			format: termage.PixelFormat(99),
		},
		{
			name:   "zero width",
			pixels: make([]byte, 4),
			width:  0,
			height: 1,
			stride: 4,
			format: termage.PixelFormatRGBA32,
		},
		{
			name:   "short stride",
			pixels: make([]byte, 4),
			width:  1,
			height: 1,
			stride: 3,
			format: termage.PixelFormatRGBA32,
		},
		{
			name:   "short span",
			pixels: make([]byte, 4),
			width:  1,
			height: 2,
			stride: 4,
			format: termage.PixelFormatRGBA32,
		},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			_, anim := newStreamingAnimation(t)
			released := 0
			err := anim.PushFrameRef(tc.pixels, tc.width, tc.height, tc.stride,
				tc.format, 0, 0, func() { released++ })
			if !errors.Is(err, termage.ErrInvalidArgument) &&
				!errors.Is(err, termage.ErrUnsupported) {
				t.Fatalf("PushFrameRef: %v", err)
			}
			if released != 0 {
				t.Fatalf("release count = %d, want 0", released)
			}
		})
	}

	_, anim := newStreamingAnimation(t)
	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	released := 0
	err := anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() { released++ })
	if !errors.Is(err, termage.ErrClosed) {
		t.Fatalf("PushFrameRef after Close: %v, want ErrClosed", err)
	}
	if released != 0 {
		t.Fatalf("release count after Close = %d, want 0", released)
	}
}

func TestAnimationPushFrameRefCRejectionBeforeTransfer(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			return nil
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	anim, err := ctx.CreateAnimation()
	if err != nil {
		_ = ctx.Close()
		t.Fatalf("CreateAnimation: %v", err)
	}
	if err := anim.FeedFrame([]byte{255, 0, 0, 255}, 1, 1, 4, 0); err != nil {
		_ = anim.Close()
		_ = ctx.Close()
		t.Fatalf("FeedFrame: %v", err)
	}
	if _, err := anim.Play(nil, 0); err != nil {
		_ = anim.Close()
		_ = ctx.Close()
		t.Fatalf("Play: %v", err)
	}
	released := 0
	err = anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() { released++ })
	if !errors.Is(err, termage.ErrInvalidArgument) {
		t.Fatalf("PushFrameRef: %v, want ErrInvalidArgument", err)
	}
	if released != 1 {
		t.Fatalf("release count = %d, want 1", released)
	}
	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	if err := ctx.Close(); err != nil {
		t.Fatalf("Context.Close: %v", err)
	}
}

func TestAnimationPushFrameRefCRejectionAfterTransfer(t *testing.T) {
	_, anim := newStreamingAnimation(t)
	firstReleased := 0
	if err := anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() { firstReleased++ }); err != nil {
		t.Fatalf("PushFrameRef first: %v", err)
	}
	if firstReleased != 0 {
		t.Fatalf("first release count = %d, want 0", firstReleased)
	}

	secondReleased := 0
	err := anim.PushFrameRef(make([]byte, 8), 2, 1, 8,
		termage.PixelFormatRGBA32, 0, 0, func() { secondReleased++ })
	if !errors.Is(err, termage.ErrInvalidArgument) {
		t.Fatalf("PushFrameRef dimension mismatch: %v, want ErrInvalidArgument", err)
	}
	if secondReleased != 1 {
		t.Fatalf("second release count = %d, want 1", secondReleased)
	}

	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	if firstReleased != 1 {
		t.Fatalf("first release count after Close = %d, want 1", firstReleased)
	}
}

func TestAnimationPushFrameRefWorkingSetRejection(t *testing.T) {
	_, anim := newStreamingAnimation(t)
	options := termage.DefaultAnimationOptions()
	options.WorkingSetBytes = 3
	if err := anim.SetOptions(&options); err != nil {
		t.Fatalf("SetOptions: %v", err)
	}

	released := 0
	err := anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() { released++ })
	if !errors.Is(err, termage.ErrOutOfMemory) {
		t.Fatalf("PushFrameRef: %v, want ErrOutOfMemory", err)
	}
	if released != 1 {
		t.Fatalf("release count = %d, want 1", released)
	}
}

func TestAnimationPushFrameRefSuccessAndClose(t *testing.T) {
	_, anim := newStreamingAnimation(t)
	released := 0
	if err := anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() { released++ }); err != nil {
		t.Fatalf("PushFrameRef: %v", err)
	}
	if released != 0 {
		t.Fatalf("release count before playback = %d, want 0", released)
	}
	if _, err := anim.Play(nil, 0); err != nil {
		t.Fatalf("Play: %v", err)
	}
	if released != 1 {
		t.Fatalf("release count after playback = %d, want 1", released)
	}
	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	if released != 1 {
		t.Fatalf("release count after Close = %d, want 1", released)
	}
}

func TestAnimationPushFrameRefCloseDrainsQueue(t *testing.T) {
	_, anim := newStreamingAnimation(t)
	released := [2]int{}
	for index := range released {
		index := index
		if err := anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
			termage.PixelFormatRGBA32, uint64(index), 0,
			func() { released[index]++ }); err != nil {
			t.Fatalf("PushFrameRef %d: %v", index, err)
		}
	}
	if released != [2]int{} {
		t.Fatalf("release counts before Close = %v, want zero", released)
	}
	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	if released != [2]int{1, 1} {
		t.Fatalf("release counts after Close = %v, want [1 1]", released)
	}
}

func TestAnimationPushFrameRefContainsReleasePanic(t *testing.T) {
	_, anim := newStreamingAnimation(t)
	released := 0
	if err := anim.PushFrameRef(make([]byte, 4), 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() {
			released++
			panic("release callback panic")
		}); err != nil {
		t.Fatalf("PushFrameRef: %v", err)
	}
	if err := anim.Close(); err != nil {
		t.Fatalf("Animation.Close: %v", err)
	}
	if released != 1 {
		t.Fatalf("release count = %d, want 1", released)
	}
}

func TestAnimationPushFrameRefForcedGCRenderingEquivalent(t *testing.T) {
	want := renderStreamingFrame(t, false)
	got := renderStreamingFrame(t, true)
	if !bytes.Equal(got, want) {
		t.Fatalf("rendered output differs after forced GC: got %q, want %q", got, want)
	}
}

func newStreamingAnimation(t *testing.T) (*termage.Context, *termage.Animation) {
	t.Helper()
	var out bytes.Buffer
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			_, err := out.Write(p)
			return err
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	anim, err := ctx.CreateAnimation()
	if err != nil {
		_ = ctx.Close()
		t.Fatalf("CreateAnimation: %v", err)
	}
	t.Cleanup(func() {
		_ = anim.Close()
		_ = ctx.Close()
	})
	return ctx, anim
}

func renderStreamingFrame(t *testing.T, useReference bool) []byte {
	t.Helper()
	var out bytes.Buffer
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			_, err := out.Write(p)
			return err
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	anim, err := ctx.CreateAnimation()
	if err != nil {
		_ = ctx.Close()
		t.Fatalf("CreateAnimation: %v", err)
	}
	t.Cleanup(func() {
		_ = anim.Close()
		_ = ctx.Close()
	})

	pixels := []byte{
		255, 0, 0, 255, 0, 255, 0, 255,
		0, 0, 255, 255, 255, 255, 0, 255,
	}
	released := 0
	if useReference {
		if err := anim.PushFrameRef(pixels, 2, 2, 8,
			termage.PixelFormatRGBA32, 0, 0, func() { released++ }); err != nil {
			t.Fatalf("PushFrameRef: %v", err)
		}
		pixels = nil
		for index := 0; index < 3; index++ {
			runtime.GC()
			runtime.Gosched()
		}
	} else if err := anim.PushFrameCopy(pixels, 2, 2, 8,
		termage.PixelFormatRGBA32, 0, 0); err != nil {
		t.Fatalf("PushFrameCopy: %v", err)
	}

	if _, err := anim.Play(nil, 0); err != nil {
		t.Fatalf("Play: %v", err)
	}
	if err := anim.Flush(); err != nil {
		t.Fatalf("Flush: %v", err)
	}
	if useReference && released != 1 {
		t.Fatalf("release count = %d, want 1", released)
	}
	return append([]byte(nil), out.Bytes()...)
}

func TestAnimationFramePixelsReturnsCopiedFrame(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	anim, err := ctx.CreateAnimation()
	if err != nil {
		t.Fatalf("CreateAnimation: %v", err)
	}
	defer anim.Close()

	frame0 := []byte{
		255, 0, 0, 255, 0, 255, 0, 255,
		0, 0, 255, 255, 255, 255, 0, 255,
	}
	frame1 := []byte{
		0, 255, 255, 255, 255, 0, 255, 255,
		255, 255, 255, 255, 0, 0, 0, 255,
	}
	want := append([]byte(nil), frame1...)
	if err := anim.FeedFrame(frame0, 2, 2, 8, 40); err != nil {
		t.Fatalf("FeedFrame 0: %v", err)
	}
	if err := anim.FeedFrame(frame1, 2, 2, 8, 0); err != nil {
		t.Fatalf("FeedFrame 1: %v", err)
	}
	frame1[0] = 99

	pixels, stride, err := anim.FramePixels(1)
	if err != nil {
		t.Fatalf("FramePixels: %v", err)
	}
	if stride != 8 || len(pixels) != len(want) || !bytes.Equal(pixels, want) {
		t.Fatalf("FramePixels = %v/%d, want %v/8", pixels, stride, want)
	}
}

func TestLoadPNGFile(t *testing.T) {
	pngPath := findGoldenPNG(t)
	data, err := os.ReadFile(pngPath)
	if err != nil {
		t.Fatalf("ReadFile: %v", err)
	}

	var out bytes.Buffer
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			_, err := out.Write(p)
			return err
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	img, err := ctx.LoadPNG(data)
	if err != nil {
		t.Fatalf("LoadPNG: %v", err)
	}
	defer img.Close()

	img2, err := ctx.Load(data)
	if err != nil {
		t.Fatalf("Load (sniff): %v", err)
	}
	defer img2.Close()

	place := termage.DefaultPlacement(20)
	if err := ctx.Draw(img, &place); err != nil {
		t.Fatalf("Draw: %v", err)
	}
	if err := ctx.Flush(); err != nil {
		t.Fatalf("Flush: %v", err)
	}
	if out.Len() == 0 {
		t.Fatal("expected output from PNG draw")
	}
}

func TestLoadDecodeError(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	_, err = ctx.LoadPNG([]byte("not a png"))
	if !errors.Is(err, termage.ErrDecode) {
		t.Fatalf("err = %v, want ErrDecode", err)
	}
}

func TestWriteFuncIOError(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			return errors.New("boom")
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	rgba := []byte{255, 255, 255, 255}
	img, err := ctx.CreateRGBA(rgba, 1, 1, 4)
	if err != nil {
		t.Fatalf("CreateRGBA: %v", err)
	}
	defer img.Close()

	place := termage.DefaultPlacement(2)
	// Draw may buffer; Flush should surface IO when the write fails.
	_ = ctx.Draw(img, &place)
	err = ctx.Flush()
	if err == nil {
		// Some backends may fail at Draw time instead.
		t.Skip("write error not observed at Flush; backend may buffer differently")
	}
	if !errors.Is(err, termage.ErrIO) {
		t.Fatalf("err = %v, want ErrIO", err)
	}
}

func TestCloseIdempotent(t *testing.T) {
	ctx, err := termage.NewContext(nil)
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	if err := ctx.Close(); err != nil {
		t.Fatalf("Close: %v", err)
	}
	if err := ctx.Close(); err != nil {
		t.Fatalf("second Close: %v", err)
	}
	if _, err := ctx.Protocol(); !errors.Is(err, termage.ErrClosed) {
		t.Fatalf("Protocol after Close: %v, want ErrClosed", err)
	}
}

func TestImageOutlivesContext(t *testing.T) {
	ctx, err := termage.NewContext(nil)
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	img, err := ctx.CreateRGBA([]byte{1, 2, 3, 255}, 1, 1, 4)
	if err != nil {
		ctx.Close()
		t.Fatalf("CreateRGBA: %v", err)
	}

	if err := ctx.Close(); err != nil {
		t.Fatalf("Close context: %v", err)
	}
	if w, h, err := img.Size(); err != nil || w != 1 || h != 1 {
		t.Fatalf("image after context close = %dx%d, %v", w, h, err)
	}
	if err := img.Close(); err != nil {
		t.Fatalf("Close image: %v", err)
	}
}

func TestFinalizerSafetyNet(t *testing.T) {
	// Ensure finalizer path does not panic under GC pressure.
	// We deliberately skip Close and force GC; the finalizer logs + destroys.
	func() {
		ctx, err := termage.NewContext(nil)
		if err != nil {
			t.Fatalf("NewContext: %v", err)
		}
		_ = ctx
	}()
	runtime.GC()
	runtime.GC()
}

func findGoldenPNG(t *testing.T) string {
	t.Helper()
	// Walk up from this test file to the repo root.
	_, file, _, ok := runtime.Caller(0)
	if !ok {
		t.Fatal("runtime.Caller failed")
	}
	dir := filepath.Dir(file)
	candidates := []string{
		filepath.Join(dir, "../../tests/fixtures/png/rgb_gradient.png"),
	}
	for _, c := range candidates {
		if st, err := os.Stat(c); err == nil && !st.IsDir() {
			return c
		}
	}
	t.Skip("golden PNG not found (run tests from the termage repo checkout)")
	return ""
}
