// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix && termage_system

package termage

/*
#cgo pkg-config: termage
#cgo CFLAGS: -std=c17 -D_POSIX_C_SOURCE=200809L
*/
import "C"

const vendoredLibrary = false
