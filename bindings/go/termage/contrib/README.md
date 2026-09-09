# termage Go contrib snapshot

Populated by `scripts/sync-amalgamation.sh`.

| Path | Role |
| --- | --- |
| `termage.h` | Public C ABI header |
| `termage.c` | Single-file amalgamation of `src/` (reference / future single-TU) |
| `include/` | Public header for `-I` |
| `src/` | Library sources compiled as separate cgo TUs |
| `vendor/` | miniz, stb_image (JPEG), libwebp decode subset |

`termage.c` is a complete standalone link unit (vendored codecs inlined;
static/typedef collisions renamed). cgo still compiles `src/*.c` + `vendor/*`
via the generated `native_*.c` wrappers for faster incremental builds.
