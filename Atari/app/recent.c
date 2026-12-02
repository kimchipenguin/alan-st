/*
 * recent - a "recent files" list for GEM programs, see recent.h
 */

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <osbind.h>
#include <mint/cookie.h>
#include <cflib.h>
#include "recent.h"

#define DHST_ADD    0xDADD
#define LABEL_MAX   28                  /* longest file name shown */
#define CLEAR_TEXT  "Clear List"
#define NAME_MAX_LEN 63

typedef struct {
	char *appname, *apppath, *docname, *docpath;
} DHSTINFO;

static char list[RECENT_MAX][260];
static char names[RECENT_MAX][NAME_MAX_LEN + 1];    /* shown instead of the file name */
static short count, limit = 8;

/* the submenu / popup: the root box, one string per file, a divider and
   "Clear List" */
static OBJECT tree[RECENT_MAX + 3];
static char label[RECENT_MAX + 2][LABEL_MAX + 8];
static OBJECT *menu_tree;
static short menu_item = -1;
static short attached;
static short width;

static const char *base_of(const char *p)
{
	const char *b = strrchr(p, '\\'), *c = strrchr(p, '/');

	if (c && (!b || c > b))
		b = c;
	return b ? b + 1 : p;
}

static int same_path(const char *a, const char *b)
{
	while (*a && *b && toupper((unsigned char)*a) == toupper((unsigned char)*b))
		a++, b++;
	return *a == 0 && *b == 0;
}

void recent_init(short n)
{
	limit = n < 1 ? 1 : n > RECENT_MAX ? RECENT_MAX : n;
	count = 0;
}

short recent_count(void)
{
	return count;
}

const char *recent_path(short i)
{
	return i >= 0 && i < count ? list[i] : NULL;
}

void recent_remove(const char *path)
{
	short i;

	for (i = 0; i < count; i++)
		if (same_path(list[i], path)) {
			memmove(list[i], list[i + 1], (size_t)(count - i - 1) * sizeof list[0]);
			memmove(names[i], names[i + 1], (size_t)(count - i - 1) * sizeof names[0]);
			count--;
			break;
		}
	recent_update();
}

/* to the front; the name (NULL: keep the one the file had, else none) */
void recent_add_named(const char *path, const char *name)
{
	char copy[sizeof list[0]], nm[NAME_MAX_LEN + 1];
	short i;

	if (!path || !path[0] || strlen(path) >= sizeof copy)
		return;
	strcpy(copy, path);                 /* path may be an entry of the list */
	nm[0] = 0;
	if (name)
		strncat(nm, name, NAME_MAX_LEN);
	for (i = 0; i < count; i++)
		if (same_path(list[i], copy)) {
			if (!name)
				strcpy(nm, names[i]);
			memmove(list[i], list[i + 1], (size_t)(count - i - 1) * sizeof list[0]);
			memmove(names[i], names[i + 1], (size_t)(count - i - 1) * sizeof names[0]);
			count--;
			break;
		}
	if (count >= limit)
		count = limit - 1;
	memmove(list[1], list[0], (size_t)count * sizeof list[0]);
	memmove(names[1], names[0], (size_t)count * sizeof names[0]);
	strcpy(list[0], copy);
	strcpy(names[0], nm);
	count++;
	recent_update();
}

void recent_add(const char *path)
{
	recent_add_named(path, NULL);
}

void recent_set_name(const char *path, const char *name)
{
	short i;

	for (i = 0; i < count; i++)
		if (same_path(list[i], path)) {
			names[i][0] = 0;
			strncat(names[i], name ? name : "", NAME_MAX_LEN);
			recent_update();
			return;
		}
}

void recent_clear(void)
{
	count = 0;
	recent_update();
}

void recent_write(FILE *f, const char *key)
{
	short i;

	for (i = count - 1; i >= 0; i--)
		if (names[i][0])
			fprintf(f, "%s %s\t%s\n", key, list[i], names[i]);
		else
			fprintf(f, "%s %s\n", key, list[i]);
}

int recent_parse(const char *line, const char *key)
{
	size_t n = strlen(key);

	if (strncmp(line, key, n) != 0 || line[n] != ' ' || !line[n + 1])
		return 0;
	{
		/* "<path>" or "<path><tab><name>" */
		char path[sizeof list[0]];
		const char *tab = strchr(line + n + 1, '\t');
		size_t l = tab ? (size_t)(tab - (line + n + 1)) : strlen(line + n + 1);

		if (l == 0 || l >= sizeof path)
			return 1;
		memcpy(path, line + n + 1, l);
		path[l] = 0;
		recent_add_named(path, tab ? tab + 1 : NULL);
	}
	return 1;
}

/* ---------------------------------------------------------------- */
/* the menu                                                          */
/* ---------------------------------------------------------------- */

/* link the root box and the entries for the current list */
static void build_tree(void)
{
	short i, n = count, last, nobj;
	size_t l;

	width = (short)strlen(CLEAR_TEXT) + 2;
	for (i = 0; i < n; i++) {
		const char *b = names[i][0] ? names[i] : base_of(list[i]);

		l = strlen(b);
		if (l > LABEL_MAX && names[i][0]) {     /* a name: keep the start */
			sprintf(label[i], " %d  %.*s... ", i + 1, LABEL_MAX - 3, b);
		} else if (l > LABEL_MAX) {     /* keep the end: the extension */
			sprintf(label[i], " %d  %.12s...%s ", i + 1, b, b + l - 12);
		} else
			sprintf(label[i], " %d  %s ", i + 1, b);
		if ((short)strlen(label[i]) > width)
			width = (short)strlen(label[i]);
	}
	nobj = n + 2;                       /* + divider + Clear List */
	memset(tree, 0, sizeof tree);
	tree[0].ob_next = -1;
	tree[0].ob_head = 1;
	tree[0].ob_tail = nobj;
	tree[0].ob_type = G_BOX;
	tree[0].ob_flags = OF_FL3DBAK;
	tree[0].ob_state = OS_SHADOWED;
	tree[0].ob_spec.index = 0x00FF1100L;
	tree[0].ob_width = width;
	tree[0].ob_height = nobj;
	for (i = 1; i <= nobj; i++) {
		OBJECT *o = &tree[i];

		last = i == nobj;
		o->ob_next = last ? 0 : i + 1;
		o->ob_head = o->ob_tail = -1;
		o->ob_type = G_STRING;
		o->ob_flags = (last ? OF_LASTOB : 0) | OF_SELECTABLE;
		o->ob_state = OS_NORMAL;
		o->ob_y = i - 1;
		o->ob_width = width;
		o->ob_height = 1;
		if (i <= n) {
			o->ob_spec.free_string = label[i - 1];
		} else if (i == n + 1) {
			memset(label[RECENT_MAX], '-', LABEL_MAX + 7);
			label[RECENT_MAX][width] = 0;
			o->ob_spec.free_string = label[RECENT_MAX];
			o->ob_flags = 0;
			o->ob_state = OS_DISABLED;
		} else {
			sprintf(label[RECENT_MAX + 1], " %s", CLEAR_TEXT);
			o->ob_spec.free_string = label[RECENT_MAX + 1];
		}
	}
	tree[nobj].ob_flags |= OF_LASTOB;
	for (i = 0; i <= nobj; i++)         /* characters -> pixels */
		rsrc_obfix(tree, i);
}

void recent_update(void)
{
	build_tree();
	if (menu_tree && menu_item >= 0)
		menu_ienable(menu_tree, menu_item, count > 0);
}

/* Does the AES have submenus (menu_attach) and the extended MN_SELECTED
   message that says which one was picked?  appl_getinfo(AES_MENU) knows:
   word 1 = MultiTOS submenus, word 4 = tree info in msg[5..7].  The AES
   version is no help: MagiC reports 3.99 and has both.  appl_getinfo()
   itself exists in AES 4.0 and up and where "?AGI" is found. */
static int has_submenus(void)
{
	short sub = 0, pop, scroll, ext = 0;

	if (_AESversion < 0x400 && appl_find("?AGI") != 0)
		return 0;
	if (!appl_getinfo(AES_MENU, &sub, &pop, &scroll, &ext))
		return 0;
	return sub == 1 && ext == 1;
}

short recent_attach(OBJECT *menu, short item)
{
	MENU m;
	char *s;

	menu_tree = menu;
	menu_item = item;
	build_tree();
	m.mn_tree = tree;
	m.mn_menu = ROOT;
	m.mn_item = 1;
	m.mn_scroll = 0;
	m.mn_keystate = 0;
	attached = 0;
	if (has_submenus() && menu_attach(ME_ATTACH, menu, item, &m) != 0)
		attached = 1;
	if (!attached) {
		/* "Open Recent" -> "Open Recent...": the dots over the spaces
		   after the text */
		s = menu[item].ob_spec.free_string;
		if (s) {
			size_t l = strlen(s);

			while (l > 0 && s[l - 1] == ' ')
				l--;
			if (s[l] == ' ' && s[l + 1] == ' ' && s[l + 2] == ' ') {
				s[l] = s[l + 1] = s[l + 2] = '.';
				l = 0;
			}
		}
	}
	recent_update();
	return attached;
}

/* the submenu tree an MN_SELECTED message names (words 5 and 6) */
static int tree_msg(const short *msg)
{
	return (msg[5] || msg[6]) &&
	       (((unsigned long)(unsigned short)msg[5] << 16) | (unsigned short)msg[6]) ==
	       (unsigned long)tree;
}

int recent_mine(const short *msg)
{
	return msg[0] == MN_SELECTED && menu_item >= 0 &&
	       ((attached && tree_msg(msg)) || msg[4] == menu_item);
}

const char *recent_pick(const short *msg)
{
	short sub = 0, n = count;

	if (!recent_mine(msg) || n <= 0)
		return NULL;
	if (attached && tree_msg(msg)) {
		/* the item in the submenu is word 4 (MagiC, XaAES); word 7 is
		   its parent object */
		sub = msg[4];
		if (sub < 1 || sub > n + 2)
			sub = msg[7];
	} else {
		POPUP p;

		p.tree = tree;
		p.max_item = RECENT_MAX;
		p.akt_item = n;
		p.item_len = width;
		sub = do_popup(&p, 1);
	}
	if (sub >= 1 && sub <= n)
		return list[sub - 1];
	if (sub == n + 2)
		recent_clear();
	return NULL;
}

/* ---------------------------------------------------------------- */
/* Document History protocol                                         */
/* ---------------------------------------------------------------- */

/* memory the server may read (global under MiNT and MagiC) */
static void *global_alloc(long size)
{
	long v;
	void *p;

	if (Getcookie(0x4D616758L, &v) == C_FOUND ||    /* MagX */
	    Getcookie(0x4D694E54L, &v) == C_FOUND)      /* MiNT */
		p = (void *)Mxalloc(size, 0x20);        /* readable by all */
	else
		p = (void *)Malloc(size);
	return (long)p > 0 ? p : NULL;
}

void recent_dhst(const char *appname, const char *apppath, const char *path)
{
	long id;
	size_t n;
	DHSTINFO *di;
	char *s;
	short msg[8];

	if (Getcookie(0x44485354L, &id) != C_FOUND || id < 0 || (short)id == gl_apid)
		return;
	n = sizeof *di + strlen(appname) + strlen(apppath) + 2 * (strlen(path) + 1) + 4;
	di = global_alloc((long)n);
	if (!di)
		return;
	s = (char *)(di + 1);
	di->appname = s;
	strcpy(s, appname);
	s += strlen(s) + 1;
	di->apppath = s;
	strcpy(s, apppath);
	s += strlen(s) + 1;
	di->docpath = s;
	strcpy(s, path);
	s += strlen(s) + 1;
	di->docname = s;
	strcpy(s, base_of(path));
	msg[0] = (short)DHST_ADD;
	msg[1] = gl_apid;
	msg[2] = 0;
	msg[3] = (short)((unsigned long)di >> 16);
	msg[4] = (short)(unsigned long)di;
	msg[5] = msg[6] = msg[7] = 0;
	if (!appl_write((short)id, 16, msg))
		Mfree(di);
}

int recent_ack(const short *msg)
{
	if ((unsigned short)msg[0] != DHST_ACK)
		return 0;
	Mfree((void *)(((unsigned long)(unsigned short)msg[3] << 16) | (unsigned short)msg[4]));
	return 1;
}
