package main

import "github.com/nathansandev/termage/bindings/go"

func main() {
	if termage.Version() == "" {
		panic("termage binding version stamp mismatch")
	}
}
