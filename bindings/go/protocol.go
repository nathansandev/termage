// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

/*
#include "termage_cgo.h"
*/
import "C"

import "fmt"

// Protocol is a terminal image protocol selected by detection or override.
type Protocol int

// Protocol values mirror termage_protocol.
const (
	ProtocolNone          Protocol = Protocol(C.TERMAGE_PROTOCOL_NONE)
	ProtocolHalfblock     Protocol = Protocol(C.TERMAGE_PROTOCOL_HALFBLOCK)
	ProtocolSixel         Protocol = Protocol(C.TERMAGE_PROTOCOL_SIXEL)
	ProtocolITerm2        Protocol = Protocol(C.TERMAGE_PROTOCOL_ITERM2)
	ProtocolKittyGraphics Protocol = Protocol(C.TERMAGE_PROTOCOL_KITTY_GRAPHICS)
	ProtocolBlockfit      Protocol = Protocol(C.TERMAGE_PROTOCOL_BLOCKFIT)
	ProtocolDotCell       Protocol = Protocol(C.TERMAGE_PROTOCOL_DOT_CELL)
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
	case ProtocolBlockfit:
		return "blockfit"
	case ProtocolDotCell:
		return "dot-cell"
	default:
		return fmt.Sprintf("protocol(%d)", int(p))
	}
}
