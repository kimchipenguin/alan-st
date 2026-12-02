/*
 * Alan for the Atari (from the Level 9 port) - word wrap of the text window in pixels
 *
 * A row takes characters until their widths (per attribute and
 * character, from the fonts of textwin.c) are more than the row width;
 * then it is broken at its last space (which goes), or, with none, after
 * as many characters as fit.  With one width for every character this
 * gives the same rows as the column wrap of version 1.0 (cols = width /
 * cell width).
 */

#include <stdlib.h>
#include "wrap.h"

static int new_row(WRAP *w, long start)
{
	if (w->nrows >= w->cap) {
		long n = w->cap * 2;
		ROW *r = realloc(w->rows, n * sizeof *w->rows);

		if (!r)
			return 0;
		w->rows = r;
		w->cap = n;
	}
	w->rows[w->nrows].start = start;
	w->rows[w->nrows].len = 0;
	w->rows[w->nrows].w = 0;
	w->rows[w->nrows].attrs = 0;
	w->nrows++;
	return 1;
}

int wrap_init(WRAP *w)
{
	w->cap = 256;
	w->rows = malloc(w->cap * sizeof *w->rows);
	if (!w->rows)
		return 0;
	wrap_reset(w);
	return 1;
}

void wrap_reset(WRAP *w)
{
	w->nrows = 0;
	new_row(w, 0);
	w->para_row = 0;
}

/* the attribute bits of n characters from p */
static unsigned char attrs_of(const WRAP *w, long p, long n)
{
	unsigned char m = 0;

	while (n-- > 0) {
		m |= 1 << (w->attr[p++] & A_KIND);
	}
	return m;
}

short wrap_cw(const WRAP *w, long p)
{
	return (short)w->wt[w->attr[p] & (WRAP_ATTRS - 1)][(unsigned char)w->buf[p]];
}

short wrap_width(const WRAP *w, long p, long n)
{
	long x = 0;

	while (n-- > 0)
		x += wrap_cw(w, p++);
	return x > 32767 ? 32767 : (short)x;
}

void wrap_char(WRAP *w, long p)
{
	ROW *r;
	long i, end;

	if (w->buf[p] == '\n') {
		if (new_row(w, p + 1))
			w->para_row = w->nrows - 1;
		return;
	}
	r = &w->rows[w->nrows - 1];
	r->len++;
	r->w += wrap_cw(w, p);
	r->attrs |= attrs_of(w, p, 1);
	if (r->w <= w->width && r->len <= MAX_COLS)
		return;

	/* too wide: break at the last space */
	end = r->start + r->len;
	for (i = end - 1; i > r->start; i--)
		if (w->buf[i] == ' ')
			break;
	if (i > r->start) {
		r->len = (short)(i - r->start);
		r->w = wrap_width(w, r->start, r->len);
		r->attrs = attrs_of(w, r->start, r->len);
		if (!new_row(w, i + 1))
			return;
		r = &w->rows[w->nrows - 1];
		r->len = (short)(end - (i + 1));
		r->w = wrap_width(w, r->start, r->len);
		r->attrs = attrs_of(w, r->start, r->len);
	}

	/* a word wider than the row: as many characters as fit (one at
	   least), the rest in the next row */
	while (r->len > 1 && (r->w > w->width || r->len > MAX_COLS)) {
		short k = 0, x = 0, rest;
		long start;

		while (k < r->len && k < MAX_COLS) {
			short c = wrap_cw(w, r->start + k);

			if (x + c > w->width)
				break;
			x += c;
			k++;
		}
		if (k < 1)
			k = 1;
		if (k >= r->len)
			break;
		rest = r->len - k;
		r->len = k;
		r->w = wrap_width(w, r->start, k);
		r->attrs = attrs_of(w, r->start, k);
		start = r->start + k;
		if (!new_row(w, start))
			return;
		r = &w->rows[w->nrows - 1];
		r->len = rest;
		r->w = wrap_width(w, start, rest);
		r->attrs = attrs_of(w, start, rest);
	}
}

void wrap_from(WRAP *w, long row, long len)
{
	long p;

	w->nrows = row + 1;
	w->rows[row].len = 0;
	w->rows[row].w = 0;
	w->rows[row].attrs = 0;
	w->para_row = row;
	/* the first row of a paragraph starts after a '\n' (or at 0) */
	while (w->para_row > 0 && w->buf[w->rows[w->para_row].start - 1] != '\n')
		w->para_row--;
	for (p = w->rows[row].start; p < len; p++)
		wrap_char(w, p);
}

long wrap_row_of(const WRAP *w, long k)
{
	long r = w->nrows - 1;

	while (r > 0 && w->rows[r].start > k)
		r--;
	return r;
}
