#!/usr/bin/env python3
"""
Alan for the Atari - build the resource file ALAN.RSC and alan_rsc.h

    tools/mkrsc.py <out.rsc> <out.h>     write both files
    tools/mkrsc.py --dump <file.rsc>     list what is in a resource file

All texts of the user interface are in ALAN.RSC, so the program can be
translated with a resource editor without touching the source: keep the
trees and the order of the objects, change the texts.  The trees:

    0 MENU, 1 ABOUT, 2 SETTINGS (tab bar and an empty page frame),
    3, 4 the tab pages of Settings (one tree each, in tab order),
    5 STRINGS

STRINGS is one dialog tree of G_STRING objects: window titles, messages
and alerts, each a named object (rs_str(n) is the text of object n).  The
program puts the page trees behind the objects of Settings and makes their
roots children of the frame S_PAGES (merge_pages() in main.c); the object
numbers in alan_rsc.h are the ones of that merged tree.  (The writer is
the one of Pong, CHIP-8 and Frotz.)

Coordinates are in characters; a value can also be given as (chars, pixels),
stored as pixels * 256 + chars.  The program sets the final rows of the
About dialog itself (layout_dialog() in main.c), so that buttons are at
least 17 pixels high in every resolution.
"""

import struct
import sys

# ---------------------------------------------------------------- types

G_BOX, G_TEXT, G_BOXTEXT, G_IMAGE, G_USERDEF, G_IBOX, G_BUTTON, \
    G_BOXCHAR, G_STRING, G_FTEXT, G_FBOXTEXT, G_ICON, G_TITLE = range(20, 33)

NONE = 0x0000
SELECTABLE, DEFAULT, EXIT, EDITABLE, RBUTTON, LASTOB, TOUCHEXIT = \
    0x0001, 0x0002, 0x0004, 0x0008, 0x0010, 0x0020, 0x0040
FL3DBAK, FL3DACT, FLAG11 = 0x0400, 0x0600, 0x0800      # FLAG11: Undo key

NORMAL, SELECTED, DISABLED, OUTLINED, WHITEBAK = 0x00, 0x01, 0x08, 0x10, 0x40
SHADOWED = 0x20

# MagiC object types (CF-Lib emulates them where MagiC is missing)
MX_TITLE = WHITEBAK | 0xFF00            # underlined title (G_STRING)
MX_FRAME = WHITEBAK | 0xFE00            # group frame (G_BUTTON)
def MX_SC(pos):                         # exit button with shortcut
    return WHITEBAK | (pos << 8)

TEXT_TYPES = (G_BUTTON, G_STRING, G_TITLE)
TED_TYPES = (G_TEXT, G_BOXTEXT, G_FTEXT, G_FBOXTEXT)
IBM, TE_LEFT, TE_CNTR = 3, 0, 2


def ted(text, just=TE_LEFT, color=0x1180, thickness=-1, tmplt='', valid=''):
    return dict(text=text, just=just, color=color, thickness=thickness,
                tmplt=tmplt, valid=valid)


def obj(name, type_, flags, state, spec, x, y, w, h, children=()):
    return dict(name=name, type=type_, flags=flags, state=state, spec=spec,
                x=x, y=y, w=w, h=h, children=list(children))


def string(name, text, x, y, w, state=NORMAL, flags=NONE):
    return obj(name, G_STRING, flags, state, text, x, y, w, 1)


# ---------------------------------------------------------------- menu

def menu_tree():
    bar_h = (1, 2)
    title_h = (1, 3)
    acc = [string(None, '  Desk Accessory %d  ' % i, 0, 1 + i, 20)
           for i in range(1, 7)]
    return obj('MENU', G_IBOX, NONE, NORMAL, 0, 0, 0, 80, 25, [
        obj(None, G_BOX, NONE, NORMAL, 0x00001100, 0, 0, 80, bar_h, [
            obj(None, G_IBOX, NONE, NORMAL, 0, 2, 0, 27, title_h, [
                obj('T_DESK', G_TITLE, NONE, NORMAL, ' ALAN ', 0, 0, 6, title_h),
                obj('T_FILE', G_TITLE, NONE, NORMAL, ' File ', 6, 0, 6, title_h),
                obj('T_EDIT', G_TITLE, NONE, NORMAL, ' Edit ', 12, 0, 6, title_h),
                obj('T_OPT', G_TITLE, NONE, NORMAL, ' Options ', 18, 0, 9, title_h),
            ]),
        ]),
        obj(None, G_IBOX, NONE, NORMAL, 0, 0, title_h, 80, 19, [
            obj(None, G_BOX, NONE, NORMAL, 0x00FF1100, 2, 0, 20, 8, [
                string('MI_ABOUT', '  About Alan...   ', 0, 0, 20),
                string(None, '--------------------', 0, 1, 20, DISABLED),
            ] + acc),
            obj(None, G_BOX, NONE, NORMAL, 0x00FF1100, 8, 0, 22, 9, [
                string('MI_OPEN', '  Open...          ^O ', 0, 0, 22),
                string('MI_RECENT', '  Open Recent         ', 0, 1, 22),
                string('MI_RESTART', '  Restart game     ^N ', 0, 2, 22),
                string(None, '----------------------', 0, 3, 22, DISABLED),
                string('MI_SAVE', '  Save position... ^S ', 0, 4, 22),
                string('MI_RESTORE', '  Restore...       ^R ', 0, 5, 22),
                string('MI_UNDO', '  Undo turn        ^Z ', 0, 6, 22),
                string(None, '----------------------', 0, 7, 22, DISABLED),
                string('MI_QUIT', '  Quit             ^Q ', 0, 8, 22),
            ]),
            obj(None, G_BOX, NONE, NORMAL, 0x00FF1100, 14, 0, 22, 3, [
                string('MI_COPY', '  Copy             ^C ', 0, 0, 22),
                string('MI_PASTE', '  Paste            ^V ', 0, 1, 22),
                string('MI_ALL', '  Select all       ^A ', 0, 2, 22),
            ]),
            obj(None, G_BOX, NONE, NORMAL, 0x00FF1100, 20, 0, 21, 3, [
                string('MI_PICTURES', '  Pictures        ^P ', 0, 0, 21),
                string('MI_SETTINGS', '  Settings...     ^E ', 0, 1, 21),
                string('MI_FONT', '  Font...         ^F ', 0, 2, 21),
            ]),
        ]),
    ])


# ---------------------------------------------------------------- About

EXITBUT = SELECTABLE | EXIT | FL3DACT


def about_tree():
    # Object 1 is a MagiC title: CF-Lib makes it the window title.  The
    # program sets the rows and centres the lines (layout_about() in
    # main.c).
    def line(name, text, y):
        return obj(name, G_STRING, NONE, NORMAL, text, 1, y, len(text), 1)
    return obj('ABOUT', G_BOX, FL3DBAK, NORMAL, 0x00001100, 0, 0, 34, 13, [
        obj('A_TITLE', G_STRING, FL3DBAK, MX_TITLE, 'About Alan', 1, 1, 32, (1, 2)),
        line('A_LINE1', 'Alan 2.8 and Alan 3 interpreters', 3),
        line('A_LINE2', 'Copyright (c) Thomas Nilsson,', 4),
        line('A_LINE3', 'the Alan developers', 5),
        line('A_LINE4', 'Artistic Licence 2; GPL 2 (Glk)', 6),
        line('A_LINE5', 'Atari GEM version 0.7', 7),
        line('A_LINE6', 'Port by Mia Jaap', 8),
        line('A_LINE7', 'www.mia-jaap.de', 9),
        obj('A_OK', G_BUTTON, EXITBUT | DEFAULT | FLAG11, MX_SC(0), 'OK', 12, 11, 10, 1),
    ])


# ---------------------------------------------------------------- Settings

CHECK = SELECTABLE | TOUCHEXIT | FL3DBAK
TAB = TOUCHEXIT
POPBOX = TOUCHEXIT | FL3DBAK            # popup box (handle_popup)
KEYSTR = TOUCHEXIT                      # label that cycles its popup
FONT_TEXT_LEN = 23                      # "  name " of the font popup
def MX_CHECK(pos):                      # check box with shortcut
    return WHITEBAK | 0x8000 | (pos << 8)


def settings_trees():
    # Returns the Settings tree and the pages as trees of their own.
    # Object 1 is a MagiC title (the window name).  Tab cards (cftabs.c):
    # the bar S_BAR and the page frame S_PAGES, which is empty here: the
    # program makes the page trees its children when it starts
    # (merge_pages() in main.c), page n for tab n.  The y values are rows
    # (0 = first); layout_settings() in main.c sets the pixels for the
    # resolution, places the frame, the pages and the Close button.
    # Objects in the same row of a page share it (Text, its popup, ...).
    # S_FONT, S_PFONTBOX: popup boxes of the fonts (main.c
    # makes the popup); their text is FONT_TEXT_LEN characters, a long
    # name ends in "...".  The light buttons ("...", Reset) have no
    # indicator flag.
    LIGHT = SELECTABLE | EXIT | FL3DBAK
    fonts = obj('PAGE_FONTS', G_IBOX, NONE, NORMAL, 0, 1, 1, 34, 4, [
        obj('S_FONTLBL', G_STRING, KEYSTR, MX_SC(0), 'Text', 0, 0, 6, 1),
        obj('S_FONT', G_BOXTEXT, POPBOX, SHADOWED, ted(' ' * FONT_TEXT_LEN), 7, 0, 23, 1),
        obj('S_FONTSEL', G_BUTTON, LIGHT, NORMAL, '...', 31, 0, 3, 1),
        obj('S_TBOLD', G_BUTTON, CHECK, MX_CHECK(0), 'Bold', 7, 1, 10, 1),
        obj('S_TITALIC', G_BUTTON, CHECK, MX_CHECK(0), 'Italics', 18, 1, 12, 1),
        obj('S_PFONTLBL', G_STRING, KEYSTR, MX_SC(0), 'Prompt', 0, 2, 6, 1),
        obj('S_PFONTBOX', G_BOXTEXT, POPBOX, SHADOWED, ted(' ' * FONT_TEXT_LEN), 7, 2, 23, 1),
        obj('S_PFONTSEL', G_BUTTON, LIGHT, NORMAL, '...', 31, 2, 3, 1),
        obj('S_BOLD', G_BUTTON, CHECK, MX_CHECK(1), 'Bold', 7, 3, 10, 1),
        obj('S_ITALIC', G_BUTTON, CHECK, MX_CHECK(2), 'Italics', 18, 3, 12, 1),
    ])
    # colour buttons: colsel_button() (src/colsel.c) makes them USERDEFs
    colours = obj('PAGE_COLOURS', G_IBOX, NONE, NORMAL, 0, 1, 1, 34, 4, [
        obj('S_COLTLBL', G_STRING, KEYSTR, MX_SC(0), 'Text', 0, 0, 10, 1),
        obj('S_COLT', G_BUTTON, TOUCHEXIT, NORMAL, '', 12, 0, 8, 1),
        obj('S_COLBLBL', G_STRING, KEYSTR, MX_SC(0), 'Background', 0, 1, 10, 1),
        obj('S_COLB', G_BUTTON, TOUCHEXIT, NORMAL, '', 12, 1, 8, 1),
        obj('S_COLPLBL', G_STRING, KEYSTR, MX_SC(1), 'Prompt', 0, 2, 10, 1),
        obj('S_COLP', G_BUTTON, TOUCHEXIT, NORMAL, '', 12, 2, 8, 1),
        obj('S_RESET', G_BUTTON, LIGHT, NORMAL, 'Reset', 0, 3, 8, 1),
        obj('S_GAMECOL', G_BUTTON, CHECK, MX_CHECK(0), "Game's colours", 12, 3, 20, 1),
    ])
    # Fonts Alt+N (Alt+F is Fullscreen, Alt+O Own colours), Colours
    # Alt+L (Alt+C is Close)
    tabs = obj('S_BAR', G_IBOX, NONE, NORMAL, 0, 1, 2, 36, 1, [
        obj('S_TFONT', G_BUTTON, TAB, MX_SC(2), 'Fonts', 1, 0, 7, 1),
        obj('S_TCOL', G_BUTTON, TAB, MX_SC(2), 'Colours', 8, 0, 9, 1),
    ])
    return obj('SETTINGS', G_BOX, FL3DBAK, NORMAL, 0x00001100, 0, 0, 38, 12, [
        obj('S_TITLE', G_STRING, FL3DBAK, MX_TITLE, 'Settings', 1, 0, 36, (1, 2)),
        obj('S_PAGES', G_BOX, FL3DBAK, NORMAL, 0x00011100, 1, 3, 36, 6),
        tabs,
        obj('S_CLOSE', G_BUTTON, EXITBUT | FLAG11 | DEFAULT, MX_SC(0), 'Close', 27, 10, 10, 1),
    ]), [fonts, colours]


# ---------------------------------------------------------------- strings
#
# All texts the program shows (window titles, messages, alerts) are
# G_STRING objects of one tree, STRINGS; the program takes object n's text
# with rs_str(n) (main.c).  The order of this list is the order of the
# objects.

TEXTS = [
    ('FS_APPNAME', '  Alan'),
    ('FS_WINTITLE', ' Alan '),
    ('FS_TITLEGAME', ' Alan - '),
    ('FS_WELCOME1', 'Alan, an interpreter for Alan adventures'),
    ('FS_WELCOME2', 'No game loaded. File > Open... (Control+O) loads one: '
                    'an Alan game file (.ACD or .A3C).'),
    ('FS_LOADING', 'Loading'),
    ('FS_ENDED', 'The game has ended. Control+O opens a game, Control+N '
                 'starts this one again.'),
    ('FS_SAVED', '[Position saved.]'),
    ('FS_NOTSAVED', '[Not saved.]'),
    ('FS_RESTORED', '[Position restored.]'),
    ('FS_NOTRESTORED', '[Not restored.]'),
    ('FS_UNDONE', '[The last turn is undone.]'),
    ('FS_NOUNDO', '[Nothing to undo.]'),
    ('FS_FSEL_OPEN', 'Open an Alan game'),
    ('FS_FSEL_SAVE', 'Save the position'),
    ('FS_FSEL_LOAD', 'Restore a position'),
    ('FS_FONTSEL', 'Font of the text window'),
    ('FS_PFONTSEL', 'Font of the prompt'),
    ('FS_ICON', 'Alan'),
    ('FS_SCORE', 'Score:'),
    ('FS_TURNS', 'Turns:'),
    ('AL_NOVDI', '[3][Alan:|No VDI workstation.][Cancel]'),
    ('AL_SMALL', '[3][Alan needs a screen of|at least 320 x 200 pixels.][Cancel]'),
    ('AL_NOWINDOW', '[3][Alan:|No window left.|Please close one|and try again.][Cancel]'),
    ('AL_NOMEM', '[3][Alan:|Not enough memory.|The program has to stop.][Cancel]'),
    ('AL_NOFONTSEL', '[1][No font selector is running.|Start one, or name it in|the FONTSELECT variable.][OK]'),
    ('AL_NOFONT', '[1][This font is not|available.][OK]'),
    ('AL_RECENT', '[1][This game is not there any more.|It is removed from the list.][Cancel]'),
    ('AL_NOGAME', '[3][The game file could|not be opened.][Cancel]'),
    ('AL_NOENGINE', '[3][The engine could not be loaded:|ENGINES\\...\\ALAN2.LDG next to|the program, and enough memory,|are needed.][Cancel]'),
    ('AL_NOTGAME', '[3][This is not an Alan game|that Alan can read.][Cancel]'),
    ('AL_GAMEMEM', '[3][Not enough memory for|this game.][Cancel]'),
    ('AL_FATAL', '[3][The interpreter cannot go on|with this game.][Cancel]'),
    ('AL_NOCLIP', '[3][The clipboard is not available.|Is its folder there?][Cancel]'),
    ('AL_NOSAVE', '[3][The saved game could not|be opened or written.][Cancel]'),
    ('AL_ASK_QUIT', '[2][Leave the game?][Yes|No]'),
    ('AL_ASK_RESTART', '[2][Start the game again?][Yes|No]'),
    ('AL_ASK_SAVE', '[2][Save the position?][Yes|No]'),
    ('AL_ASK_RESTORE', '[2][Restore a saved position?][Yes|No]'),
    ('AL_ASK_HINTS', '[2][Look at the hints?][Yes|No]'),
    ('AL_HINT_GENTLE', '[2][Show a gentle hint?][Yes|Next|Stop]'),
    ('AL_HINT_ANSWER', '[2][Show the answer?][Yes|No|Stop]'),
]


def strings_tree():
    kids = [obj(name, G_STRING, NONE, NORMAL, text, 0, i, min(len(text), 100), 1)
            for i, (name, text) in enumerate(TEXTS)]
    return obj('STRINGS', G_BOX, NONE, NORMAL, 0x00001100, 0, 0, 100, len(kids), kids)


settings, pages = settings_trees()
# the trees in the file: Settings, its pages (tab n = page tree PAGE_TREE0 +
# n), the strings last
TREES = [menu_tree(), about_tree(), settings] + pages
TREES.append(strings_tree())
PAGE_TREE0 = 3                          # index of the first page tree
NPAGES = len(pages)


# ---------------------------------------------------------------- writer

def flatten(root):
    """Objects of a tree in resource order (depth first), with links."""
    out = []

    def add(o):
        i = len(out)
        out.append(o)
        o['next'] = o['head'] = o['tail'] = -1
        prev = None
        for c in o['children']:
            j = add(c)
            if prev is None:
                o['head'] = j
            else:
                out[prev]['next'] = j
            prev = j
            out[j]['_parent'] = i
        if prev is not None:
            o['tail'] = prev
            out[prev]['next'] = i
        return i

    add(root)
    root['next'] = -1
    out[-1]['flags'] |= LASTOB
    return out


def coord(v):
    if isinstance(v, tuple):
        chars, pixels = v
        return (pixels & 0xFF) << 8 | (chars & 0xFF)
    return v & 0xFFFF


class Strings:
    def __init__(self):
        self.data = bytearray()
        self.where = {}

    def add(self, s):
        b = s.encode('latin-1') + b'\0'
        off = len(self.data)
        self.data += b
        return off


def merged_number(trees):
    """For every tree: the number of its object 0 in the tree the program
    uses.  The page trees are put behind the objects of Settings in
    order (merge_pages() in main.c), so their objects are numbered from
    there; the other trees are as they are."""
    first = [0] * len(trees)
    at = len(trees[2])
    for k in range(NPAGES):
        first[PAGE_TREE0 + k] = at
        at += len(trees[PAGE_TREE0 + k])
    return first


def build():
    hdr = 36
    strings = Strings()
    trees = [flatten(t) for t in TREES]

    # strings of the objects and TEDINFOs, then the free strings
    teds = []
    for objs in trees:
        for o in objs:
            if o['type'] in TEXT_TYPES:
                o['_str'] = strings.add(o['spec'])
            elif o['type'] in TED_TYPES:
                t = dict(o['spec'])
                t['_text'] = strings.add(t['text'])
                t['_empty'] = strings.add('')
                t['_tmplt'] = strings.add(t.get('tmplt', ''))
                t['_valid'] = strings.add(t.get('valid', ''))
                o['_ted'] = len(teds)
                teds.append(t)
    free = []
    if len(strings.data) & 1:
        strings.data += b'\0'

    str_at = hdr
    frstr_at = str_at + len(strings.data)
    ted_at = frstr_at + 4 * len(free)
    obj_at = ted_at + 28 * len(teds)
    nobs = sum(len(t) for t in trees)
    trindex_at = obj_at + 24 * nobs
    size = trindex_at + 4 * len(trees)

    out = bytearray()
    out += struct.pack('>18H',
                       0,                   # rsh_vrsn
                       obj_at,              # rsh_object
                       ted_at,              # rsh_tedinfo
                       obj_at,              # rsh_iconblk (none)
                       obj_at,              # rsh_bitblk (none)
                       frstr_at,            # rsh_frstr
                       str_at,              # rsh_string
                       obj_at,              # rsh_imdata (none)
                       obj_at,              # rsh_frimg (none)
                       trindex_at,          # rsh_trindex
                       nobs,                # rsh_nobs
                       len(trees),          # rsh_ntree
                       len(teds), 0, 0,     # rsh_nted, rsh_nib, rsh_nbb
                       len(free),           # rsh_nstring
                       0,                   # rsh_nimages
                       size)                # rsh_rssize
    out += strings.data
    for f in free:
        out += struct.pack('>L', str_at + f)
    for t in teds:
        out += struct.pack('>LLLhhhHhhhh',
                           str_at + t['_text'], str_at + t['_tmplt'],
                           str_at + t['_valid'], IBM, 0, t['just'],
                           t['color'], 0, t['thickness'],
                           len(t['text']) + 1, len(t.get('tmplt', '')) + 1)
    roots = []
    for objs in trees:
        roots.append(len(out))
        for o in objs:
            if o['type'] in TEXT_TYPES:
                spec = str_at + o['_str']
            elif o['type'] in TED_TYPES:
                spec = ted_at + 28 * o['_ted']
            else:
                spec = o['spec']
            out += struct.pack('>hhhHHHLHHHH', o['next'], o['head'], o['tail'],
                               o['type'], o['flags'], o['state'] & 0xFFFF,
                               spec & 0xFFFFFFFF, coord(o['x']), coord(o['y']),
                               coord(o['w']), coord(o['h']))
    for r in roots:
        out += struct.pack('>L', r)
    assert len(out) == size
    return bytes(out), trees


def header(trees):
    first = merged_number(trees)
    lines = ['/* alan_rsc.h - written by tools/mkrsc.py, do not edit */', '',
             '#ifndef ALAN_RSC_H', '#define ALAN_RSC_H', '',
             '/* Objects of the page trees are numbered as in the Settings tree',
             '   after merge_pages(): behind the objects of Settings, page by page.',
             '   The strings are the objects of the tree STRINGS (rs_str()). */', '']
    for t, objs in enumerate(trees):
        lines.append('#define %-16s %d    /* tree */' % (objs[0]['name'], t))
        for i, o in enumerate(objs[1:], 1):
            if o['name']:
                lines.append('#define %-16s %d' % (o['name'], first[t] + i))
        lines.append('')
    lines.append('#define %-16s %d    /* the page trees, in tab order */' % ('PAGE_TREE0', PAGE_TREE0))
    lines.append('#define %-16s %d' % ('NPAGES', NPAGES))
    lines.append('#define %-16s %d    /* the number of objects of Settings + its pages */' % ('SETTINGS_OBJS', len(trees[2]) + sum(len(trees[PAGE_TREE0 + k]) for k in range(NPAGES))))
    lines += ['', '#endif', '']
    return '\n'.join(lines)


# ---------------------------------------------------------------- dump

def dump(path):
    d = open(path, 'rb').read()
    h = struct.unpack('>18H', d[:36])
    names = ('vrsn object tedinfo iconblk bitblk frstr string imdata frimg '
             'trindex nobs ntree nted nib nbb nstring nimages rssize').split()
    print(' '.join('%s=%d' % kv for kv in zip(names, h)))
    obj_at, frstr_at, trindex_at = h[1], h[5], h[9]

    def cstr(off):
        return d[off:d.index(b'\0', off)].decode('latin-1')

    for t in range(h[11]):
        root, = struct.unpack('>L', d[trindex_at + 4 * t:trindex_at + 4 * t + 4])
        print('tree %d' % t)
        i = 0
        while True:
            o = struct.unpack('>hhhHHHLHHHH', d[root + 24 * i:root + 24 * i + 24])
            nxt, head, tail, typ, flags, state, spec, x, y, w, hh = o
            if typ in TEXT_TYPES:
                text = repr(cstr(spec))
            elif typ in TED_TYPES:
                text = 'ted ' + repr(cstr(struct.unpack('>L', d[spec:spec + 4])[0]))
            else:
                text = '$%08X' % spec
            print('  %2d n%3d h%3d t%3d type %2d fl $%04X st $%04X %-24s %04X %04X %04X %04X'
                  % (i, nxt, head, tail, typ, flags, state, text, x, y, w, hh))
            if flags & LASTOB:
                break
            i += 1
    for i in range(h[15]):
        off, = struct.unpack('>L', d[frstr_at + 4 * i:frstr_at + 4 * i + 4])
        print('string %d: %r' % (i, cstr(off)))


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--dump':
        dump(sys.argv[2])
    elif len(sys.argv) == 3:
        data, trees = build()
        open(sys.argv[1], 'wb').write(data)
        open(sys.argv[2], 'w').write(header(trees))
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
