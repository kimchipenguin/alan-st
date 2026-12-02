/*
 * textwin.c comes from the Level 9 port, which has a picture window and a
 * full screen.  This port has no full screen (the picture at the top of
 * the text window is in pictures.c): these stand in for what it did.
 */

#ifndef NOPIC_H
#define NOPIC_H

#include "app.h"

static inline int fs_split(void) { return 0; }
static inline short fs_pic_height(void) { return 0; }
static inline void fs_set_split(short h) { (void)h; }
static inline void fs_picture(short h) { (void)h; }
static inline void fs_text_colours(short f, short b) { (void)f; (void)b; }
#define fs_fill(x, y, w, h, c)          ((void)0)
#define fs_text(x, y, s, n, b, o)       ((void)0)
#define fs_move_up(to, from, h)         ((void)0)

#endif
