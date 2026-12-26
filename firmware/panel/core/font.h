#ifndef PS_FONT_H
#define PS_FONT_H

/* The screen's bitmap font, drawn for this instrument. One size is stored:
 * 5 x 8 pixels, capitals 7 high and one row for descenders. Larger sizes are
 * made from it with filled-in diagonals.
 *
 * Portable: no heap, no global state, no floating point, no SDK. */

#include <stdint.h>

#define FONT_W 5
#define FONT_H 8
#define FONT_ADVANCE 6 /* the glyph and one blank column */
#define FONT_ELLIPSIS '\x7f' /* marks a cut name */

/* The 40 pixels of a character, row by row, '#' lit. Printable ASCII and
 * FONT_ELLIPSIS have their own glyph; anything else gives a placeholder. */
const char *font_glyph(char c);

#define FONT_ROWS_MAX (FONT_H << 2)

/* The character at 1 << level times its size, level 0 to 2: FONT_H << level
 * rows, bit x of a row lit for column x. */
void font_rows(char c, unsigned level, uint32_t rows[FONT_ROWS_MAX]);

#endif
