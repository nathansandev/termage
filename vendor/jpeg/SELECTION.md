# JPEG decoder selection and provenance

## Selected implementation

termage vendors the JPEG portion of **stb_image** from the `nothings/stb`
repository. The exact source is:

| Item | Value | | --- | --- | | Repository | <https://github.com/nothings/stb>
| | Pinned commit | `2c980bb59875b0d32144a71867fbdebb2f77cd20` | | Pinned file |
`stb_image.h` (upstream version 2.30) | | Immutable source URL |
<https://raw.githubusercontent.com/nothings/stb/2c980bb59875b0d32144a71867fbdebb2f77cd20/stb_image.h>
| | License | MIT or public domain, as stated in `LICENSE` | | Retrieved |
2026-09-07 |

The repository keeps the complete upstream header rather than maintaining a
locally extracted JPEG fork. `STBI_ONLY_JPEG`, `STBI_NO_STDIO`, `STBI_NO_SIMD`,
and `STBI_MAX_DIMENSIONS=16384` select the supported portion at compile time;
`stb_image_impl.c` is only the small termage implementation translation-unit
wrapper around that unchanged header. The amalgamation uses the same four
feature settings. The system build omits this implementation unit and selects
`src/codec/jpeg_backend_system.c` through the internal `jpeg_backend.h` seam;
the public image API does not change.

## Selection checklist

| Requirement | Result | | --- | --- | | Baseline JPEG | Supported by the pinned
decoder | | Progressive JPEG | Supported by the pinned decoder | | Pure C / no
assembly | Yes; termage disables the optional SIMD path | | Decode-only
integration | Yes; only memory-to-RGBA APIs are called | | Permissive license |
Yes; MIT/public-domain alternatives are reproduced verbatim in `LICENSE` | |
Amalgamation-friendly | Yes; one header plus one implementation TU | |
Header/limits gate | `stbi_info_from_memory` runs before decode and termage
enforces dimension and pixel limits | | Fuzz lineage | stb_image is widely used
in fuzzing ecosystems; termage makes no upstream coverage claim and maintains
its own `fuzz_jpeg` corpus and CI target |

Alternatives considered were libjpeg-turbo, classic libjpeg, and a new
purpose-written decoder. libjpeg-turbo and classic libjpeg add a larger
multi-library build and optional assembly surface to the default/amalgamated
path. A new decoder would move baseline/progressive correctness and fuzzing
responsibility into termage. stb_image meets the decode-only, pure-C,
single-file requirement while leaving a documented system-library escape hatch
for distributors.

## Files committed under this directory

| File | Provenance / role | | --- | --- | | `stb_image.h` | Unmodified pinned
upstream source listed above | | `stb_image_impl.c` | termage build wrapper;
defines the feature-selection macros and includes `stb_image.h` | | `LICENSE` |
Verbatim license notice shipped by the pinned upstream source | | `README.md` |
Human-readable pin and integration notes | | `SELECTION.md` | This decision
record |

The default CMake build compiles exactly `stb_image_impl.c` from this directory
for JPEG. No other file here is a separately compiled decoder source;
`src/codec/jpeg_decode.c` owns the limits, EXIF policy, and image allocation
around the selected backend.

Do not edit `stb_image.h` in place. A version bump must update this file,
`README.md`, the license if upstream changes it, the JPEG corpus, and the
parity/fuzz review together.
