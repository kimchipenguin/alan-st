/*
 * clip.h - the GEM clipboard: SCRAP.TXT in the folder scrp_read() names
 */

#ifndef CLIP_H
#define CLIP_H

/* the text to the clipboard (the other contents go); line ends '\n' become
   CR LF; 1 = done */
int clip_put(const char *text, long n);

/* the text of the clipboard (Atari character set, line ends as in the
   file) in memory from malloc(); NULL when there is none */
char *clip_get(long *n);

#endif
