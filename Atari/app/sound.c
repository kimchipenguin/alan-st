/*
 * Alan for the Atari - sound samples (WAV, AIFF) via DMA sound, from the
 * Hugo port
 *
 * A sample is a RIFF WAVE or an AIFF file (Alan 3, from the Blorb): PCM, 8
 * or 16 bit, mono or stereo, any rate.
 * It is read once, mixed to mono, resampled (linear) to a rate of the
 * machine and kept in ST-RAM (the DMA reads only that); later plays of the
 * same sound come from there.  Two ways to play, the first the machine has:
 *
 * 1. Falcon sound XBIOS (_SND cookie: CODEC bit): Falcon, CT60, ARAnyM.
 *    16 bit stereo at the lowest Falcon rate not below the WAV's (at most
 *    24585 Hz).  The sound system is locked only while a sample is started
 *    or stopped.
 *
 * 2. STE sound registers at $FF8900 (_SND: DMA bit, an STE, Mega STE or
 *    TT): 8 bit mono at 12517 or 25033 Hz, written with Supexec().
 *
 * A plain ST (YM only) plays no samples: sound_play() says 0.  So does
 * anything that is no WAV file, such as MIDI music.
 */

#include <stdlib.h>
#include <string.h>
#include <mint/osbind.h>
#include <mint/falcon.h>
#include <mint/cookie.h>
#include "sound.h"

#define DMA_CTRL    ((volatile unsigned char *)0xFFFF8901L)
#define DMA_START   ((volatile unsigned char *)0xFFFF8903L)  /* hi, mid, lo */
#define DMA_END     ((volatile unsigned char *)0xFFFF890FL)
#define DMA_MODE    ((volatile unsigned char *)0xFFFF8921L)
#define STE_MONO    0x80

#define SND_DMA8    0x02                /* _SND cookie bits */
#define SND_CODEC   0x04

#define NCACHE      8                   /* samples kept */
#define CACHE_MAX   (512L * 1024)       /* bytes of ST-RAM at most */
#define ST_RESERVE  (128L * 1024)       /* left free in ST-RAM */
#define KEY_LEN     64

enum { OUT_UNKNOWN, OUT_NONE, OUT_DMA, OUT_XBIOS };

typedef struct {
	char key[KEY_LEN];                  /* "" = free */
	short vol;
	char *buf;                          /* ST-RAM */
	long len;                           /* bytes, even */
	short rate;                         /* STE mode bits / Falcon prescale */
	unsigned long age;
} SND;

static short out = OUT_UNKNOWN;
static short volume = 100;
static short playing;
static SND cache[NCACHE];
static long cache_total;
static unsigned long clock_age;

/* for the Supexec() routines */
static unsigned long play_start, play_end;
static unsigned char play_mode, play_ctrl;

/* ---------------------------------------------------------------- */
/* the machine                                                       */
/* ---------------------------------------------------------------- */

static int has_ste_registers(void)
{
	long mch;

	if (Getcookie(C__MCH, &mch) != C_FOUND)
		return 0;
	mch >>= 16;
	return mch == 1 || mch == 2;        /* STE/Mega STE, TT */
}

static void find_output(void)
{
	long snd;

	out = OUT_NONE;
	if (Getcookie(C__SND, &snd) != C_FOUND)
		return;                         /* TOS 1.0x: a plain ST */
	if (snd & SND_CODEC) {
		out = OUT_XBIOS;
		if (Locksnd() == 1) {
			Sndstatus(SND_RESET);
			Unlocksnd();
		}
	} else if ((snd & SND_DMA8) && has_ste_registers())
		out = OUT_DMA;
}

int sound_available(void)
{
	if (out == OUT_UNKNOWN)
		find_output();
	return out != OUT_NONE;
}

/* ---------------------------------------------------------------- */
/* STE registers                                                     */
/* ---------------------------------------------------------------- */

static long dma_stop(void)
{
	*DMA_CTRL = 0;
	return 0;
}

static long dma_play(void)
{
	*DMA_CTRL = 0;
	DMA_START[0] = play_start >> 16;
	DMA_START[2] = play_start >> 8;
	DMA_START[4] = play_start;
	DMA_END[0] = play_end >> 16;
	DMA_END[2] = play_end >> 8;
	DMA_END[4] = play_end;
	*DMA_MODE = STE_MONO | play_mode;
	*DMA_CTRL = play_ctrl;              /* 1 once, 3 loop */
	return 0;
}

/* ---------------------------------------------------------------- */
/* Falcon XBIOS                                                      */
/* ---------------------------------------------------------------- */

static void xbios_play(int loop)
{
	if (Locksnd() != 1)
		return;                         /* another program plays */
	Buffoper(0);
	Settracks(0, 0);
	Setmontracks(0);
	Setmode(MODE_STEREO16);
	Soundcmd(ADDERIN, MATIN);
	Devconnect(DMAPLAY, DAC, CLK25M, play_mode, NO_SHAKE);
	Setbuffer(SR_PLAY, (void *)play_start, (void *)play_end);
	Buffoper(SB_PLA_ENA | (loop ? SB_PLA_RPT : 0));
	Unlocksnd();
}

static void xbios_stop(void)
{
	if (Locksnd() != 1)
		return;
	Buffoper(0);
	Unlocksnd();
}

/* ---------------------------------------------------------------- */
/* the cache                                                         */
/* ---------------------------------------------------------------- */

void sound_stop(void)
{
	if (!playing)
		return;
	if (out == OUT_DMA)
		Supexec(dma_stop);
	else if (out == OUT_XBIOS)
		xbios_stop();
	playing = 0;
}

static void drop(SND *s)
{
	if (s->buf)
		Mfree(s->buf);
	cache_total -= s->len;
	memset(s, 0, sizeof *s);
}

/* the oldest sample out; 0 if there is none */
static int drop_oldest(void)
{
	SND *old = NULL;
	short i;

	for (i = 0; i < NCACHE; i++)
		if (cache[i].buf && (!old || cache[i].age < old->age))
			old = &cache[i];
	if (!old)
		return 0;
	drop(old);
	return 1;
}

static long st_free(void)
{
	long n = (long)Mxalloc(-1, 0);

	if (n < 0)
		n = (long)Malloc(-1);           /* TOS 1.x: no Mxalloc */
	return n;
}

/* len bytes of ST-RAM, older samples out if need be (none plays now) */
static char *st_alloc(long len)
{
	char *p;

	while (cache_total + len > CACHE_MAX && drop_oldest())
		;
	while (st_free() < len + ST_RESERVE && drop_oldest())
		;
	if (st_free() < len + ST_RESERVE)
		return NULL;
	p = (char *)Mxalloc(len, 0);        /* ST-RAM only */
	if ((long)p == -32)                 /* TOS 1.x: no Mxalloc */
		p = (char *)Malloc(len);
	return (long)p > 0 ? p : NULL;
}

void sound_flush(void)
{
	short i;

	sound_stop();
	for (i = 0; i < NCACHE; i++)
		if (cache[i].buf)
			drop(&cache[i]);
	cache_total = 0;
}

void sound_exit(void)
{
	sound_flush();
}

void sound_volume(int vol)
{
	volume = vol < 0 ? 0 : vol > 100 ? 100 : vol;
}

/* ---------------------------------------------------------------- */
/* WAV and AIFF                                                      */
/* ---------------------------------------------------------------- */

static unsigned long le32(const unsigned char *p)
{
	return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 |
	       (unsigned long)p[3] << 24;
}

static unsigned short le16(const unsigned char *p)
{
	return p[0] | p[1] << 8;
}

typedef struct {
	const unsigned char *data;
	long frames;                        /* samples per channel */
	short channels, bits;               /* 8 or 16 */
	short aiff;                         /* big-endian, 8 bit signed */
	long rate;
} WAV;

static int wav_parse(const unsigned char *d, long len, WAV *w)
{
	long at = 12;
	int have_fmt = 0;

	if (len < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4))
		return 0;
	w->aiff = 0;
	while (at + 8 <= len) {
		unsigned long n = le32(d + at + 4);
		const unsigned char *c = d + at + 8;

		if (n > (unsigned long)(len - at - 8))
			n = len - at - 8;           /* a cut file: what there is */
		if (!memcmp(d + at, "fmt ", 4) && n >= 16) {
			if (le16(c) != 1)
				return 0;               /* only PCM */
			w->channels = le16(c + 2);
			w->rate = le32(c + 4);
			w->bits = le16(c + 14);
			if (w->channels < 1 || w->channels > 2 || w->rate < 1000 ||
			    (w->bits != 8 && w->bits != 16))
				return 0;
			have_fmt = 1;
		} else if (!memcmp(d + at, "data", 4) && have_fmt) {
			w->data = c;
			w->frames = n / (w->channels * (w->bits / 8));
			return w->frames > 0;
		}
		at += 8 + n + (n & 1);
	}
	return 0;
}

static unsigned long be32(const unsigned char *p)
{
	return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 |
	       (unsigned long)p[2] << 8 | p[3];
}

static unsigned short be16(const unsigned char *p)
{
	return p[0] << 8 | p[1];
}

/* FORM AIFF (or AIFC without compression): COMM says what, SSND has it.
   Samples of 9 to 16 bits are in two bytes, left-justified. */
static int aiff_parse(const unsigned char *d, long len, WAV *w)
{
	long at = 12, room = 0, frames = 0;
	int have_comm = 0, aifc;

	if (len < 12 || memcmp(d, "FORM", 4))
		return 0;
	aifc = !memcmp(d + 8, "AIFC", 4);
	if (!aifc && memcmp(d + 8, "AIFF", 4))
		return 0;
	w->aiff = 1;
	w->data = NULL;
	while (at + 8 <= len) {
		unsigned long n = be32(d + at + 4);
		const unsigned char *c = d + at + 8;

		if (n > (unsigned long)(len - at - 8))
			n = len - at - 8;           /* a cut file: what there is */
		if (!memcmp(d + at, "COMM", 4) && n >= 18) {
			short bits = be16(c + 6);
			short e = (be16(c + 8) & 0x7fff) - 16383;

			if (aifc && (n < 22 || memcmp(c + 18, "NONE", 4)))
				return 0;
			w->channels = be16(c);
			frames = be32(c + 2);
			w->bits = bits <= 8 ? 8 : 16;
			/* the rate: an 80 bit float; its top 32 bits will do */
			w->rate = e >= 0 && e <= 30 ? (long)(be32(c + 10) >> (31 - e)) : 0;
			if (w->channels < 1 || w->channels > 2 || w->rate < 1000 ||
			    bits < 1 || bits > 16)
				return 0;
			have_comm = 1;
		} else if (!memcmp(d + at, "SSND", 4) && n >= 8) {
			unsigned long skip = be32(c);

			if (skip <= n - 8) {
				w->data = c + 8 + skip;
				room = n - 8 - skip;
			}
		}
		at += 8 + n + (n & 1);
	}
	if (!have_comm || !w->data)
		return 0;
	w->frames = room / (w->channels * (w->bits / 8));
	if (frames > 0 && frames < w->frames)
		w->frames = frames;
	return w->frames > 0;
}

/* sample i as 16 bit mono */
static short wav_get(const WAV *w, long i)
{
	const unsigned char *p;
	short l, r;

	if (w->bits == 8) {
		p = w->data + i * w->channels;
		l = w->aiff ? (signed char)p[0] : p[0] - 128;
		if (w->channels == 1)
			return l << 8;
		r = w->aiff ? (signed char)p[1] : p[1] - 128;
		return (l + r) << 7;
	}
	p = w->data + i * 2 * w->channels;
	l = (short)(w->aiff ? be16(p) : le16(p));
	if (w->channels == 1)
		return l;
	r = (short)(w->aiff ? be16(p + 2) : le16(p + 2));
	return ((long)l + r) >> 1;
}

/* the rate for a WAV: the lowest of the machine not below it, at most
   about 25 kHz; *mode = the bits for the hardware */
static long out_rate(long rate, short *mode)
{
	static const long falcon[] = { 8195, 9834, 12292, 16390, 19668, 24585 };
	static const short pre[] = { CLK8K, CLK10K, CLK12K, CLK16K, CLK20K, CLK25K };
	short i;

	if (out == OUT_XBIOS) {
		for (i = 0; i < 5 && falcon[i] < rate; i++)
			;
		*mode = pre[i];
		return falcon[i];
	}
	if (rate <= 12517) {
		*mode = 1;
		return 12517;
	}
	*mode = 2;
	return 25033;
}

/* convert the WAV into an ST-RAM buffer of the machine's format */
static int convert(const WAV *w, SND *s)
{
	long rate = out_rate(w->rate, &s->rate);
	long n = (long)((long long)w->frames * rate / w->rate), i, idx = 0;
	unsigned long fr = 0, step_f;
	long step_i = w->rate / rate;
	short vol = volume * 256 / 100, a, b, v;
	short bytes = out == OUT_XBIOS ? 4 : 1;

	step_f = ((unsigned long)(w->rate % rate) << 16) / rate;
	n &= ~1L;                           /* even for the DMA */
	if (n < 2)
		return 0;
	s->len = n * bytes;
	s->buf = st_alloc(s->len);
	if (!s->buf)
		return 0;
	for (i = 0; i < n; i++) {
		a = wav_get(w, idx);
		b = idx + 1 < w->frames ? wav_get(w, idx + 1) : a;
		/* linear between a and b; 16 x 16 bit multiplies only */
		v = a + (((long)(short)((b - a) >> 1) * (short)(fr >> 1)) >> 14);
		v = ((long)v * vol) >> 8;
		if (bytes == 1)
			((signed char *)s->buf)[i] = v >> 8;
		else {
			((short *)s->buf)[2 * i] = v;
			((short *)s->buf)[2 * i + 1] = v;
		}
		fr += step_f;
		if (fr >= 0x10000UL) {
			fr -= 0x10000UL;
			idx++;
		}
		idx += step_i;
		if (idx >= w->frames)
			idx = w->frames - 1;
	}
	return 1;
}

/* ---------------------------------------------------------------- */
/* play                                                              */
/* ---------------------------------------------------------------- */

int sound_play(FILE *f, long len, const char *key, int loop)
{
	SND *s = NULL;
	short i;

	if (!sound_available())
		return 0;
	sound_stop();
	for (i = 0; i < NCACHE; i++)
		if (cache[i].buf && cache[i].vol == volume &&
		    !strncmp(cache[i].key, key, KEY_LEN - 1)) {
			s = &cache[i];
			break;
		}
	if (!s) {
		unsigned char *d;
		WAV w;
		int ok = 0;

		if (len < 44 || len > 4L * 1024 * 1024)
			return 0;
		for (i = 0; i < NCACHE && cache[i].buf; i++)
			;
		if (i == NCACHE) {
			drop_oldest();
			for (i = 0; i < NCACHE && cache[i].buf; i++)
				;
		}
		s = &cache[i];
		d = malloc(len);
		if (!d)
			return 0;
		if (fread(d, 1, len, f) == (size_t)len &&
		    (wav_parse(d, len, &w) || aiff_parse(d, len, &w)))
			ok = convert(&w, s);
		free(d);
		if (!ok) {
			memset(s, 0, sizeof *s);
			return 0;
		}
		strncpy(s->key, key, KEY_LEN - 1);
		s->vol = volume;
		cache_total += s->len;
	}
	s->age = ++clock_age;
	play_start = (unsigned long)s->buf;
	play_end = play_start + s->len;
	play_mode = s->rate;
	play_ctrl = loop ? 3 : 1;
	if (out == OUT_DMA)
		Supexec(dma_play);
	else
		xbios_play(loop);
	playing = 1;
	return 1;
}
