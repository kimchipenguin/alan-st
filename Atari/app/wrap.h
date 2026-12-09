/*
 * Alan for the Atari (from the Level 9 port) - word wrap of the text window in pixels
 *
 * No GEM in here, so it can be checked on the host (make wraptest).
 */

#ifndef WRAP_H
#define WRAP_H

#define MAX_COLS    255         /* most characters in a row */
/* an attribute byte: bits 0, 1 the kind of text (0 the game's, 1 prompt
   and commands, 2 [More]), bits 2 to 4 the game's bold, italics and
   underline */
#define WRAP_ATTRS  32
#define A_KIND      3
#define A_BOLD      4
#define A_ITALIC    8
#define A_UNDER     16

/* the widths of single characters are in 1/16 pixel: those of a vector
   font are not whole pixels, and rounded ones add up along a row */
#define WRAP_SHIFT  4
#define WRAP_ONE    (1 << WRAP_SHIFT)
#define WRAP_PX(f)  (((f) + WRAP_ONE / 2) >> WRAP_SHIFT)

typedef struct {
	long start;                 /* offset in buf */
	short len;                  /* characters shown */
	short w;                    /* their width in pixels */
	long fx;                    /* and in 1/16 pixel */
	unsigned char attrs;        /* 1 << the attribute of each of them */
} ROW;

typedef struct {
	const char *buf;            /* the text, paragraphs end in '\n' */
	const unsigned char *attr;  /* an attribute byte per character */
	ROW *rows;
	long nrows, cap;
	long para_row;              /* first row of the last paragraph */
	short width;                /* pixels a row may have */
	/* the width of each character per attribute byte, 1/16 pixel */
	const unsigned short *wt[WRAP_ATTRS];
} WRAP;

/* the rows (set w->buf and w->attr first); 0 = no memory */
int  wrap_init(WRAP *w);
/* no text: one empty row */
void wrap_reset(WRAP *w);
/* the character at buf[p] has been added to the last row */
void wrap_char(WRAP *w, long p);
/* the rows again from row on, up to len characters */
void wrap_from(WRAP *w, long row, long len);
/* the last row that starts at or before offset k */
long wrap_row_of(const WRAP *w, long k);
/* the width of the character at p in 1/16 pixel; in pixels that of it
   and of n characters from p */
long wrap_fx(const WRAP *w, long p);
short wrap_cw(const WRAP *w, long p);
short wrap_width(const WRAP *w, long p, long n);

#endif
