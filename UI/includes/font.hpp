#ifndef ANGELOS_FONT_HPP
#define ANGELOS_FONT_HPP

/* 8x16 bitmap font used by the graphical renderer.
   256 glyphs, 1 bit per pixel, MSB = leftmost column. */

#ifdef __cplusplus
extern "C" {
#endif

#define FONT_GLYPH_WIDTH  8
#define FONT_GLYPH_HEIGHT 16

extern const unsigned char font8x16[4096];

/* Points at the 16 row bytes of glyph `c` (0..255). */
const unsigned char *font8x16_glyph(int c);

#ifdef __cplusplus
}
#endif

#endif
