// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix && !termage_system

package termage

/*
#cgo CFLAGS: -std=c17 -I${SRCDIR}/internal/native -Wno-pragmas
#cgo LDFLAGS: -lm
#include "internal/native/termage.c"
*/
import "C"

const vendoredLibrary = true
