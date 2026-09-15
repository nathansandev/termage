package main

import (
	"bytes"
	"errors"
	"fmt"
	"os"

	"github.com/nathansandev/termage/bindings/go/termage"
)

var frame0 = []byte{
	255, 0, 0, 255, 0, 255, 0, 255,
	0, 0, 255, 255, 255, 255, 0, 255,
}

var frame1 = []byte{
	0, 255, 255, 255, 255, 0, 255, 255,
	255, 255, 255, 255, 0, 0, 0, 255,
}

func exerciseABI() error {
	ctx, err := termage.NewContext(&termage.Config{
		WriteFD:          -1,
		ProtocolOverride: termage.ProtocolHalfblock,
	})
	if err != nil {
		return err
	}
	if passthrough, err := ctx.ProbeReadPassthrough(0); err != nil || len(passthrough) != 0 {
		if err != nil {
			return err
		}
		return fmt.Errorf("passthrough capacity-zero read was not empty")
	}
	if _, err := ctx.LoadGIF([]byte("not a gif")); !errors.Is(err, termage.ErrDecode) {
		return fmt.Errorf("invalid GIF error = %v", err)
	}

	image, err := ctx.CreateRGBA(frame0, 2, 2, 8)
	if err != nil {
		_ = ctx.Close()
		return err
	}
	if width, height, sizeErr := image.Size(); sizeErr != nil || width != 2 || height != 2 {
		_ = image.Close()
		_ = ctx.Close()
		if sizeErr != nil {
			return sizeErr
		}
		return fmt.Errorf("image size mismatch")
	}

	animation, err := ctx.CreateAnimation()
	if err != nil {
		_ = image.Close()
		_ = ctx.Close()
		return err
	}
	if err := animation.FeedFrame(frame0, 2, 2, 8, 40); err != nil {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		return err
	}
	if err := animation.FeedFrame(frame1, 2, 2, 8, 0); err != nil {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		return err
	}
	if err := animation.SetLoop(2); err != nil {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		return err
	}
	count, err := animation.FrameCount()
	if err != nil || count != 2 {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		if err != nil {
			return err
		}
		return fmt.Errorf("animation count mismatch")
	}
	width, height, err := animation.Size()
	if err != nil || width != 2 || height != 2 {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		if err != nil {
			return err
		}
		return fmt.Errorf("animation size mismatch")
	}
	delay0, err := animation.FrameDelay(0)
	if err != nil || delay0 != 40 {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		if err != nil {
			return err
		}
		return fmt.Errorf("first delay mismatch")
	}
	delay1, err := animation.FrameDelay(1)
	if err != nil || delay1 != 100 {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		if err != nil {
			return err
		}
		return fmt.Errorf("normalized delay mismatch")
	}
	pixels, stride, err := animation.FramePixels(1)
	if err != nil || stride != 8 || !bytes.Equal(pixels, frame1) {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		if err != nil {
			return err
		}
		return fmt.Errorf("animation pixels mismatch")
	}
	if err := animation.Stop(); err != nil {
		_ = animation.Close()
		_ = image.Close()
		_ = ctx.Close()
		return err
	}
	_ = animation.Close()
	_ = image.Close()
	return ctx.Close()
}

func main() {
	if err := exerciseABI(); err != nil {
		fmt.Fprintln(os.Stderr, "crosslang go:", err)
		os.Exit(1)
	}
	_, _ = os.Stdout.Write([]byte("hello world"))
}
