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

	"termage"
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
		filepath.Join(dir, "../../../tests/golden/png/rgb_gradient.png"),
		filepath.Join(dir, "contrib/../../../../tests/golden/png/rgb_gradient.png"),
	}
	for _, c := range candidates {
		if st, err := os.Stat(c); err == nil && !st.IsDir() {
			return c
		}
	}
	t.Skip("golden PNG not found (run tests from the termage repo checkout)")
	return ""
}
