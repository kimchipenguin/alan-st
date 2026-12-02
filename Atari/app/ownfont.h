/*
 * ownfont.h - a proportional font built into the program (bitmaps made from
 * a TrueType font, see fonts/FONTLIC.TXT), drawn with vrt_cpyfm; the font of
 * spareNOTES' note list.  It needs no GDOS.
 */

#ifndef OWNFONT_H
#define OWNFONT_H

/* its ID in the font lists and in ALAN.INF; no GDOS font has it */
#define OWNFONT_ID      32001
#define OWNFONT_NAME    "Sans (built in)"

#define OWNFONT_HEIGHT  18              /* of a line */
#define OWNFONT_BASE    14              /* the baseline in it */

/* planes of the screen: from 16 colours on black text on white is smoothed, from 256 any colours */
void ownfont_init(short planes);

/* the advance width of one character (Atari character set); effects: 1 bold */
short ownfont_width(unsigned char c, short effects);

/* the rectangle drawing stays in (x1, y1, x2, y2, as vs_clip()); NULL:
   none.  vrt_cpyfm() does not follow vs_clip(), so this does it. */
void ownfont_clip(const short *xy);

/*
 * Draw n characters on vh, y the top of the line; what is there stays.
 * effects: 1 bold, 4 italics, 8 underline.  colour and ground are VDI pens.
 */
void ownfont_draw(short vh, short x, short y, const char *s, short n,
                  short effects, short colour, short ground);

#endif
