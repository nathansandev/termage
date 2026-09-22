// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix && !termage_system

package termage

/*
#cgo CFLAGS: -std=c17 -I${SRCDIR}/contrib -Wno-pragmas
#cgo LDFLAGS: -lm
#include "contrib/termage.c"
*/
import "C"
