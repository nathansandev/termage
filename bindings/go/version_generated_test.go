// Copyright 2026 Davidson Nathan
// SPDX-License-Identifier: Apache-2.0

//go:build unix && termage_version_generated && !termage_system

package termage

import "testing"

func TestGeneratedVersionMatchesNativeLibrary(t *testing.T) {
	if actual := Version(); actual != generatedVersion {
		t.Fatalf("Version() = %q, generated version = %q", actual, generatedVersion)
	}
}
