/*
 * recent - a "recent files" list for GEM programs (CF-Lib)
 *
 * - The list: the last RECENT_MAX files, newest first, kept by path.
 *   recent_add() / recent_remove() / recent_clear(); recent_write() and
 *   recent_parse() save it in the program's INF file, one line per file.
 * - The File menu item: recent_attach() hangs the list under a menu item
 *   as a submenu (menu_attach(), if appl_getinfo(AES_MENU) says the AES has
 *   submenus and the extended MN_SELECTED: XaAES, MyAES, MagiC, NAES).  On
 *   an older AES the item opens the same list as a popup menu at the mouse
 *   (CF-Lib's cf_menu_popup()), and "..." is added to its text.  The item
 *   is disabled while the list is empty.
 * - Document History (DHST): recent_dhst() reports a file you opened to the
 *   DHST server (the 'DHST' cookie, e.g. the Start menu of a desktop).
 *
 * Use:
 *   recent_init(8);                         // before the INF is read
 *   recent_parse(line, "REC");              // in the INF reader
 *   recent_attach(menu, MI_RECENT);         // after create_menu()
 *   recent_write(f, "REC");                 // in the INF writer
 *   // in the message handler:
 *   case MN_SELECTED:
 *       if (recent_mine(msg)) {
 *           path = recent_pick(msg);         // NULL: nothing to open
 *           menu_tnormal(menu, msg[3], 1);
 *           if (path) { copy it; open it; recent_add(copy); recent_dhst(...); }
 *       }
 *   case DHST_ACK: recent_ack(msg);
 */

#ifndef RECENT_H
#define RECENT_H

#include <stdio.h>
#include <gem.h>

#define RECENT_MAX  9                   /* the list holds up to 9 files */
#define DHST_ACK    0xDADE

/* at most n files (1 .. RECENT_MAX) */
void recent_init(short n);

void recent_add(const char *path);      /* to the front */
/* to the front, shown as name (up to 63 characters) instead of the file's
   name; NULL keeps the name the file had.  recent_set_name() names an
   entry later (a program that learns the title only after loading).
   recent_write() saves it as "<key> <path><TAB><name>"; lines without a
   TAB still read. */
void recent_add_named(const char *path, const char *name);
void recent_set_name(const char *path, const char *name);
void recent_remove(const char *path);
void recent_clear(void);
short recent_count(void);
const char *recent_path(short i);       /* 0 = newest */

/* one line "<key> <path>" per file, oldest first (so that reading them
   back in order restores the list) / take a line if it starts with
   "<key> " (returns 1) */
void recent_write(FILE *f, const char *key);
int recent_parse(const char *line, const char *key);

/* hang the list under menu item item; returns 1 for a submenu, 0 when the
   item opens a popup */
short recent_attach(OBJECT *menu, short item);

/* the list changed: the entries and the menu item (add/remove/clear call
   it themselves) */
void recent_update(void);

/* is this MN_SELECTED message for the item (or its submenu)? */
int recent_mine(const short *msg);

/* MN_SELECTED for the item: the file the user picked, or NULL (also after
   "Clear List", which empties the list); the path is valid until the next
   change of the list, so copy it */
const char *recent_pick(const short *msg);

/* Document History: tell the DHST server we opened path */
void recent_dhst(const char *appname, const char *apppath, const char *path);

/* DHST_ACK: free the block; returns 1 if the message was DHST_ACK */
int recent_ack(const short *msg);

#endif
