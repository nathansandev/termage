#ifndef TERMAGE_BLOCKFIT_H
#define TERMAGE_BLOCKFIT_H

#include "core.h"

typedef struct BlockfitGlyph
{
    uint32_t codepoint;
    uint64_t mask;
    uint8_t coverage;
} BlockfitGlyph;

size_t Blockfit_GetCandidates(termage_blockfit_glyphs set, const BlockfitGlyph **out);
const BackendVTable *Blockfit_GetVTable(void);

#endif
