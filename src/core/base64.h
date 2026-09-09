#ifndef TERMAGE_BASE64_H
#define TERMAGE_BASE64_H

/* RFC 4648 base64 encoding (no line breaks). Used by the iTerm2 and Kitty
 * graphics protocol backends. */

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

bool Base64_Encode(Buffer *out, const uint8_t *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_BASE64_H */
