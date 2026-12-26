#ifndef PS_FONT_H
#define PS_FONT_H

/* The screen's bitmap font, drawn for this instrument. One size is stored:
 * 5 x 8 pixels, capitals 7 high and one row for descenders. Larger sizes are
 * made from it with filled-in diagonals.
 *
 * Portable: no heap, no global state, no floating point, no SDK. */

#include <stdbool.h>

#define FONT_W 5
#define FONT_H 8
#define FONT_ADVANCE 6 /* the glyph and one blank column */
#define FONT_ELLIPSIS '\x7f' /* marks a cut name */

/* The 40 pixels of a character, row by row, '#' lit. Printable ASCII and
 * FONT_ELLIPSIS have their own glyph; anything else gives a placeholder. */
const char *font_glyph(char c);

/* Whether pixel (x, y) of the glyph is lit when drawn at 1 << level times its
 * size, level 0 to 2. Outside the glyph nothing is lit. */
bool font_pixel(const char *glyph, unsigned level, int x, int y);

#endif
