/*
 * clip.c - the GEM clipboard: SCRAP.TXT in the folder scrp_read() names
 * (made on the boot drive as \CLIPBRD if there is none), as in TxtView.
 */

#include <gem.h>
#include <mint/osbind.h>
#include <stdlib.h>
#include <string.h>
#include "clip.h"

#ifndef SC_CHANGED
#define SC_CHANGED  80
#endif

#define MAX_CLIP    32000L              /* a command line is short */

static long boot_drive(void)
{
	return *(volatile short *)0x446L;
}

/* the clipboard's folder, ending in a backslash; 0 = none */
static int clip_dir(char *dir)
{
	size_t n;
	short d;

	dir[0] = 0;
	if (!scrp_read(dir) || !dir[0]) {
		strcpy(dir, "C:\\CLIPBRD");
		d = (short)Supexec(boot_drive);
		if (d >= 0 && d < 26)
			dir[0] = (char)('A' + d);
		scrp_write(dir);
	}
	n = strlen(dir);
	if (n < 2 || n > 250)
		return 0;
	if (dir[n - 1] == '\\')
		dir[n - 1] = 0;
	Dcreate(dir);                       /* if it is not there yet */
	strcat(dir, "\\");
	return 1;
}

/* the SCRAP.* files deleted (the old contents) */
static void clip_clear(const char *dir)
{
	char path[300];
	_DTA dta, *old = Fgetdta();
	long r;

	Fsetdta(&dta);
	strcpy(path, dir);
	strcat(path, "SCRAP.*");
	for (r = Fsfirst(path, 0); r == 0; r = Fsnext()) {
		strcpy(path, dir);
		strcat(path, dta.dta_name);
		Fdelete(path);
	}
	Fsetdta(old);
}

/* the other programs are told (AES 4: SC_CHANGED to all, text) */
static void clip_changed(void)
{
	short msg[8], o1, o2, o3, o4;

	if (!(_AESversion >= 0x400 || appl_find("?AGI") == 0) ||
	    !appl_getinfo(10, &o1, &o2, &o3, &o4) || (o1 & 0xFF) < 7)
		return;
	msg[0] = SC_CHANGED;
	msg[1] = gl_apid;
	msg[2] = 0;
	msg[3] = 0x0001;                    /* text */
	msg[4] = 0x2E54;                    /* ".TXT" */
	msg[5] = 0x5854;
	msg[6] = msg[7] = 0;
	shel_write(7, 0, 0, (char *)msg, NULL);
}

int clip_put(const char *text, long n)
{
	char dir[300], path[320], out[512];
	long i, fh, ok = 1;
	short k = 0;

	if (n <= 0 || !clip_dir(dir))
		return 0;
	clip_clear(dir);
	strcpy(path, dir);
	strcat(path, "SCRAP.TXT");
	fh = Fcreate(path, 0);
	if (fh < 0)
		return 0;
	for (i = 0; i < n && ok; i++) {
		if (text[i] == '\n')
			out[k++] = '\r';
		out[k++] = text[i];
		if (k >= (short)sizeof out - 2 || i + 1 == n) {
			ok = Fwrite((short)fh, k, out) == k;
			k = 0;
		}
	}
	Fclose((short)fh);
	if (!ok) {
		Fdelete(path);
		return 0;
	}
	clip_changed();
	return 1;
}

char *clip_get(long *n)
{
	char dir[300], *b;
	long fh, size;

	if (!clip_dir(dir))
		return NULL;
	strcat(dir, "SCRAP.TXT");
	fh = Fopen(dir, 0);
	if (fh < 0)
		return NULL;
	size = Fseek(0, (short)fh, 2);
	Fseek(0, (short)fh, 0);
	if (size <= 0) {
		Fclose((short)fh);
		return NULL;
	}
	if (size > MAX_CLIP)
		size = MAX_CLIP;
	b = malloc(size);
	if (b && Fread((short)fh, size, b) != size) {
		free(b);
		b = NULL;
	}
	Fclose((short)fh);
	if (b)
		*n = size;
	return b;
}
