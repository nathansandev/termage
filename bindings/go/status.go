// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

/*
#include "termage_cgo.h"
*/
import "C"

import "fmt"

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
	StatusWouldBlock      Status = Status(C.TERMAGE_STATUS_WOULD_BLOCK)
)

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
	case C.TERMAGE_STATUS_WOULD_BLOCK:
		return ErrWouldBlock
	default:
		return fmt.Errorf("termage: status %d", int(st))
	}
}
