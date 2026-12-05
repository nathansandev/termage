#ifndef TERMAGE_CELL_COMMON_H
#define TERMAGE_CELL_COMMON_H

#include "core.h"
#include "core/color.h"

typedef TermageColorSpec CellColorSpec;

void CellCommon_AverageSpan(const Image *sample, uint32_t x0, uint32_t x1, uint32_t y,
                            uint8_t *outRgb);
void CellCommon_Quantize256(uint8_t r, uint8_t g, uint8_t b, uint8_t *index, uint8_t *outRgb);
void CellCommon_Dither(Image *image, int depth);
bool CellCommon_CellEqual(const termage_cell *left, const termage_cell *right);
size_t CellCommon_CountChanges(const termage_cell *current, const termage_cell *previous,
                               size_t count);
bool CellCommon_IsDense(size_t changed, size_t count);
termage_status CellCommon_AppendSgr(Buffer *buffer, const CellColorSpec *fg,
                                    const CellColorSpec *bg);
termage_status CellCommon_AppendMove(Buffer *buffer, uint32_t row, uint32_t col);
termage_status CellCommon_AppendNextRow(Buffer *buffer, uint32_t cols);

#endif
