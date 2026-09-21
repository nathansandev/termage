// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

// Placement controls how an image is fitted into the terminal grid.
// A nil Placement in Draw selects C defaults (natural size, aspect preserved).
type Placement struct {
	Cols           uint32 // 0 = natural size
	Rows           uint32
	PreserveAspect bool   // default true when using DefaultPlacement
	HAlign         int32  // -1 left, 0 center, 1 right
	VAlign         int32  // -1 top, 0 middle, 1 bottom
	ZIndex         int32  // Kitty graphics protocol only; 0 = text layer
	OffsetXPx      uint32 // Kitty graphics protocol precise placement
	OffsetYPx      uint32
}

// DefaultPlacement returns a placement with preserve-aspect enabled and
// the given column width (rows = 0 = natural).
func DefaultPlacement(cols uint32) Placement {
	return Placement{
		Cols:           cols,
		PreserveAspect: true,
	}
}
