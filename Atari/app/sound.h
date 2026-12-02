/*
 * Alan for the Atari - sound samples (WAV, AIFF) via DMA sound (from the Hugo port)
 */

#ifndef SOUND_H
#define SOUND_H

#include <stdio.h>

int  sound_available(void);             /* DMA sound there? */
/* the WAV or AIFF data at the file position (len bytes); key names it for
   the cache; loop: until stopped.  0 if it cannot be played */
int  sound_play(FILE *f, long len, const char *key, int loop);
void sound_volume(int vol);             /* 0 .. 100, for the next play */
void sound_stop(void);
void sound_flush(void);                 /* stop, forget the cache (new game) */
void sound_exit(void);

#endif
