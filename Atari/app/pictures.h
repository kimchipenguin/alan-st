/*
 * Alan for the Atari - the picture at the top of the text window
 */

#ifndef PICTURES_H
#define PICTURES_H

#include "app.h"

/* once, after the VDI workstation is open */
void pictures_init(short planes, short pixel_w, short pixel_h);

/* the game shows a picture: the Blorb chunk at offset of file */
void pictures_show(const char *file, long offset);
void pictures_clear(void);              /* another game: no picture */
void pictures_check(void);              /* after events: the window's size */

/* Options > Pictures: -1 as the machine suggests, 0 off, 1 on */
void pictures_set(int setting);
int  pictures_setting(void);
int  pictures_on(void);

/* for textwin.c: the height the picture takes in a window of w x h, and
   its drawing into that part of it */
short pictures_height(short w, short h);
void pictures_draw(const RECT *area, const RECT *clip);

#endif
