package main

import (
	"bytes"
	"testing"

	"github.com/nathansandev/termage/bindings/go"
)

func TestVersionStampAndRender(t *testing.T) {
	if termage.VersionString != versionStamp {
		t.Fatalf("VersionString = %q, want %q", termage.VersionString, versionStamp)
	}

	var output bytes.Buffer
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD: -1,
		WriteFunc: func(p []byte) error {
			_, writeErr := output.Write(p)
			return writeErr
		},
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}

	pixels := []byte{
		255, 0, 0, 255, 0, 255, 0, 255,
		0, 0, 255, 255, 255, 255, 0, 255,
	}
	image, err := ctx.CreateRGBA(pixels, 2, 2, 8)
	if err != nil {
		_ = ctx.Close()
		t.Fatalf("CreateRGBA: %v", err)
	}
	if err := ctx.Draw(image, &termage.Placement{
		Cols:           4,
		PreserveAspect: true,
	}); err != nil {
		_ = image.Close()
		_ = ctx.Close()
		t.Fatalf("Draw: %v", err)
	}
	if err := ctx.Flush(); err != nil {
		_ = image.Close()
		_ = ctx.Close()
		t.Fatalf("Flush: %v", err)
	}
	if output.Len() == 0 {
		_ = image.Close()
		_ = ctx.Close()
		t.Fatal("expected rendered output")
	}
	if err := image.Close(); err != nil {
		_ = ctx.Close()
		t.Fatalf("Image.Close: %v", err)
	}
	if err := ctx.Close(); err != nil {
		t.Fatalf("Context.Close: %v", err)
	}
}

func TestAnimationOptionsAndFrameReference(t *testing.T) {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}

	animation, err := ctx.CreateAnimation()
	if err != nil {
		_ = ctx.Close()
		t.Fatalf("CreateAnimation: %v", err)
	}
	options := termage.DefaultAnimationOptions()
	options.QueueDepth = 4
	if err := animation.SetOptions(&options); err != nil {
		_ = animation.Close()
		_ = ctx.Close()
		t.Fatalf("SetOptions: %v", err)
	}

	released := 0
	frame := []byte{255, 255, 255, 255}
	if err := animation.PushFrameRef(frame, 1, 1, 4,
		termage.PixelFormatRGBA32, 0, 0, func() { released++ }); err != nil {
		_ = animation.Close()
		_ = ctx.Close()
		t.Fatalf("PushFrameRef: %v", err)
	}
	if released != 0 {
		_ = animation.Close()
		_ = ctx.Close()
		t.Fatalf("release count before close = %d, want 0", released)
	}
	if err := animation.Close(); err != nil {
		_ = ctx.Close()
		t.Fatalf("Animation.Close: %v", err)
	}
	if released != 1 {
		_ = ctx.Close()
		t.Fatalf("release count after close = %d, want 1", released)
	}
	if err := ctx.Close(); err != nil {
		t.Fatalf("Context.Close: %v", err)
	}
}
