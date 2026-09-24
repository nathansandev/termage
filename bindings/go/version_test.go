// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix

package termage

import "testing"

func TestVersionMetadataMatchesNativeLibrary(t *testing.T) {
	version := Version()
	if version == "" {
		t.Fatal("Version() returned an empty version")
	}
	if VersionString != version {
		t.Fatalf("VersionString = %q, Version() = %q", VersionString, version)
	}
}
