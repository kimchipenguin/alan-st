/*
 * Alan for the Atari - pictures: loaded by the helper IMGLOAD.TTP, turned
 * into a bitmap for the screen (from TxtView)
 */

#ifndef PIC_H
#define PIC_H

typedef struct pic PIC;

/* the screen's workstation and planes (once, after opening the VDI) */
void pic_init(short vh, short planes);

/* load a picture: helper = the helper program, tmp = a file name for the
   request and the result, appdir = the program's folder (codecs), at most
   maxw x maxh pixels, for pixels aspw x asph in size (microns: wide or
   tall pixels make it narrower or flatter).  NULL = no picture (*why:
   1 no codec or not read, 2 out of memory, 3 the helper failed in some
   other way - it may have crashed, so the caller should redraw the
   screen) */
PIC *pic_load(const char *helper, const char *tmp, const char *image,
              const char *appdir, short maxw, short maxh, short aspw,
              short asph, short *why);

short pic_w(const PIC *p);
short pic_h(const PIC *p);

/* draw at x, y, only inside clip (raster copies are not clipped by the
   VDI) */
void pic_draw(const PIC *p, short x, short y, const GRECT *clip);

void pic_free(PIC *p);

#endif
