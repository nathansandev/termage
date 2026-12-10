# Generated native implementation

`termage.c` and `termage.h` are the deterministic amalgamation generated from
the repository sources and vendored codecs by `tools/amalgamate.py`. The Go
package compiles this translation unit by default, so consumers need only cgo
and a C17 compiler.

Refresh the snapshot from the repository root with:

```sh
bash scripts/sync-go-amalgamation.sh
```

Check byte identity and version coupling with:

```sh
bash scripts/check-go-amalgamation.sh
```

The snapshot includes code covered by the Apache-2.0 license and vendored miniz,
stb_image, and libwebp code. Their notices are in
[THIRD_PARTY_LICENSES.txt](../../THIRD_PARTY_LICENSES.txt) at the Go module root.
