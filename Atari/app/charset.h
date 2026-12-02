/*
 * charset.h - Atari characters and Unicode
 */

#ifndef CHARSET_H
#define CHARSET_H

#include <stdint.h>

/* a Unicode character as 0..3 Atari characters; *lossy set if it is not
   in the Atari set */
int tl_from_unicode(uint32_t cp, unsigned char *out, int *lossy);
/* an Atari character as UTF-8: 1..3 bytes */
int tl_to_utf8(int c, unsigned char *out);
/* the sequence at p (n bytes left): its length, 0 if invalid */
int tl_utf8_seq(const unsigned char *p, int32_t n, uint32_t *cp);

#endif
