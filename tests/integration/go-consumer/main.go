package main

import "github.com/nathansandev/termage/bindings/go"

const versionStamp = "0.1.0"

func main() {
	if termage.VersionString != versionStamp {
		panic("termage binding version stamp mismatch")
	}
}
