// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

import "errors"

// Sentinel errors corresponding to termage_status values from the C ABI.
// Use errors.Is to match.
var (
	// ErrInvalidArgument maps to TERMAGE_STATUS_INVALID_ARGUMENT.
	ErrInvalidArgument = errors.New("termage: invalid argument")
	// ErrOutOfMemory maps to TERMAGE_STATUS_OUT_OF_MEMORY.
	ErrOutOfMemory = errors.New("termage: out of memory")
	// ErrIO maps to TERMAGE_STATUS_IO.
	ErrIO = errors.New("termage: i/o error")
	// ErrTimeout maps to TERMAGE_STATUS_TIMEOUT.
	ErrTimeout = errors.New("termage: timeout")
	// ErrUnsupported maps to TERMAGE_STATUS_UNSUPPORTED.
	ErrUnsupported = errors.New("termage: unsupported")
	// ErrDecode maps to TERMAGE_STATUS_DECODE.
	ErrDecode = errors.New("termage: decode error")
	// ErrEncode maps to TERMAGE_STATUS_ENCODE.
	ErrEncode = errors.New("termage: encode error")
	// ErrProtocol maps to TERMAGE_STATUS_PROTOCOL.
	ErrProtocol = errors.New("termage: protocol error")
	// ErrWouldBlock maps to TERMAGE_STATUS_WOULD_BLOCK.
	ErrWouldBlock = errors.New("termage: would block")
	// ErrClosed is returned when a method is called on a closed Context, Image,
	// or Animation.
	ErrClosed = errors.New("termage: closed")
	// ErrAnimationLive is returned when a Context is closed before its bound
	// animations have been closed. The C ABI requires animations to be
	// destroyed before their context.
	ErrAnimationLive = errors.New("termage: animation still live")
)
