#include "core.h"

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

static termage_status Backend_StubDraw(Context *context, const Image *image,
                                       const termage_placement *placement)
{
    (void)context;
    (void)image;
    (void)placement;
    return TERMAGE_STATUS_UNSUPPORTED;
}

static termage_status Backend_StubClearScreen(Context *context)
{
    (void)context;
    return TERMAGE_STATUS_UNSUPPORTED;
}

static termage_status Backend_StubClearRegion(Context *context, uint32_t col,
                                              uint32_t row, uint32_t cols,
                                              uint32_t rows)
{
    (void)context;
    (void)col;
    (void)row;
    (void)cols;
    (void)rows;
    return TERMAGE_STATUS_UNSUPPORTED;
}

static termage_status Backend_StubDeleteAll(Context *context)
{
    (void)context;
    return TERMAGE_STATUS_OK;
}

/* Per-protocol vtable. Backends replace these in later implementation waves;
 * until then every protocol reports UNSUPPORTED. */
static const BackendVTable s_noneBackend = {
    TERMAGE_PROTOCOL_NONE,
    Backend_StubDraw,
    Backend_StubClearScreen,
    Backend_StubClearRegion,
    Backend_StubDeleteAll,
    {false, false, false, false, false, false, false, false, false, false,
     false, false, false, false},
    NULL,
    NULL
};

/* Real backend vtables (implemented in later waves). */
extern const BackendVTable *Halfblock_GetVTable(void);
extern const BackendVTable *Blockfit_GetVTable(void);
extern const BackendVTable *DotCell_GetVTable(void);
extern const BackendVTable *Sixel_GetVTable(void);
extern const BackendVTable *Iterm2_GetVTable(void);
extern const BackendVTable *KittyGraphics_GetVTable(void);

const BackendVTable *Backend_Get(termage_protocol protocol)
{
    switch (protocol)
    {
    case TERMAGE_PROTOCOL_NONE:
        return &s_noneBackend;
    case TERMAGE_PROTOCOL_HALFBLOCK:
        return Halfblock_GetVTable();
    case TERMAGE_PROTOCOL_BLOCKFIT:
        return Blockfit_GetVTable();
    case TERMAGE_PROTOCOL_SIXEL:
        return Sixel_GetVTable();
    case TERMAGE_PROTOCOL_ITERM2:
        return Iterm2_GetVTable();
    case TERMAGE_PROTOCOL_KITTY_GRAPHICS:
        return KittyGraphics_GetVTable();
    case TERMAGE_PROTOCOL_DOT_CELL:
        return DotCell_GetVTable();
    default:
        return NULL;
    }
}
