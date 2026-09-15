/* stb_image implementation translation unit (vendored).
 *
 * Compiled as vendor code (no -Werror / strict warnings). JPEG-only,
 * no stdio, dimensions capped at TERMAGE_MAX_IMAGE_DIMENSION.
 * SIMD is not used; stb_image is scalar C.
 */

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
/* Matches TERMAGE_MAX_IMAGE_DIMENSION in include/termage.h (16384). */
#define STBI_MAX_DIMENSIONS 16384

#include "stb_image.h"
