/*
 * ifglk.c - Glk on top of ifengine.h (see ifglk.h), and the engine table.
 *
 * What is there: one text buffer window (the flowing text), text grid
 * windows (kept as character grids; their text is the status line), memory
 * streams, saved games through the app's file callbacks, Latin-1 and
 * Unicode text, line and key input through read_line() and read_key().
 * Pictures and sounds of a Blorb resource file go to the app
 * (IFE_CAP_PICTURES, IFE_CAP_SOUND).
 * What is not: graphics windows (answered as not available),
 * hyperlinks, mouse, timers, files by name.
 *
 * Built without the engine's forced include file.  The engine runs inside
 * the library: nothing here relies on what the C library set up at start.
 *
 * Copyright (C) 2026.  GPL version 2 or later, like Glk's header.
 */

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __MINT__
#include <mint/osbind.h>
#endif

#include "glk.h"
#include "glkstart.h"
#include "ifglk.h"

#define PIECE       512         /* bytes of UTF-8 per text() call, at most */
#define LINE        1024        /* a typed line in UTF-8 */
#define MESSAGE     256
#define GRID_COLS   80
#define GRID_MAX    60          /* rows, at most */
#define TEXT_COLS   80          /* what a text buffer window reports */
#define TEXT_ROWS   24

static const IFE_HOST *host;
static int running;
static int dead;                /* after a fatal error */
static int opened;              /* open() was called: file is valid */
static int32_t end_code;        /* IFE_END_... when glk_exit() or quit */

static jmp_buf escape;          /* back to the entry that called the engine */
static int armed;

static unsigned char *game_data;
static int32_t game_size;


/* ---- errors ------------------------------------------------------------ */

/* The engine cannot go on: tell the app and leave it. */
static void __attribute__ ((noreturn))
die (const char *why)
{
    if (!dead)
        {
            dead = 1;
            end_code = IFE_END_ERROR;
            host->fatal (host->ctx, why);
        }
    longjmp (escape, 1);
}

void
ife_abort (void)
{
    die ("internal error in the engine");
}

void
ife_assert_fail (const char *what, const char *file, int line)
{
    char why[MESSAGE];
    const char *base = strrchr (file, '/');

    snprintf (why, sizeof (why), "assertion failed: %s (%s, line %d)",
              what, base ? base + 1 : file, line);
    die (why);
}

void
ife_log (const char *message)
{
    if (host)
        host->log (host->ctx, message);
}

/* a call into Glk that the engine should not make */
static void
warn (const char *what)
{
    char message[MESSAGE];

    snprintf (message, sizeof (message), "Glk: %s", what);
    ife_log (message);
}


/* ---- memory and time --------------------------------------------------- */

void *
ife_malloc (size_t size)
{
    return host->alloc (host->ctx, (int32_t) size);
}

void *
ife_calloc (size_t count, size_t size)
{
    void *block = ife_malloc (count * size);

    if (block)
        memset (block, 0, count * size);
    return block;
}

void *
ife_realloc (void *block, size_t size)
{
    return host->resize (host->ctx, block, (int32_t) size);
}

void
ife_free (void *block)
{
    if (block)
        host->release (host->ctx, block);
}

/*
 * Seconds, for differences and a random seed.  MiNTLib's time() works out
 * the time zone, with environment and files: not in a library.
 */
time_t
ife_time (time_t *where)
{
    time_t now;
#ifdef __MINT__
    const unsigned date = Tgetdate (), clock = Tgettime ();
    static const short before[16] = {
        0, 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };
    const long year = date >> 9;                    /* since 1980 */
    const int month = (date >> 5) & 15;
    long days = year * 365 + (year + 3) / 4 + before[month] + (date & 31) - 1;

    if (month > 2 && year % 4 == 0)
        days++;
    now = days * 86400L + (clock >> 11) * 3600L + ((clock >> 5) & 63) * 60L
          + (clock & 31) * 2;
#else
    {
        /* for tests: a fixed clock makes a game's random numbers repeat */
        const char *fixed = getenv ("IFE_TIME");

        now = fixed ? (time_t) atol (fixed) : time (NULL);
    }
#endif
    if (where)
        *where = now;
    return now;
}

/* a small random number generator that is the same everywhere */
static uint32_t rand_state = 1;

int
ife_rand (void)
{
    rand_state = rand_state * 1103515245u + 12345u;
    return (int) ((rand_state >> 16) & 0x7fff);
}

void
ife_srand (unsigned seed)
{
    rand_state = seed;
}

const unsigned char *
ifglk_file (int32_t *size)
{
    if (size)
        *size = game_size;
    return game_data;
}


/* ---- the objects ------------------------------------------------------- */

enum { SK_WINDOW = 1, SK_MEMORY, SK_FILE, SK_GAME };

struct glk_stream_struct
{
    strid_t next, prev;
    int kind;
    glui32 rock;
    int readable, writable;
    glui32 readcount, writecount;
    winid_t win;                /* SK_WINDOW */
    const unsigned char *rbuf;  /* SK_GAME: the game file */
    unsigned char *mbuf;        /* SK_MEMORY: the engine's buffer */
    glui32 *ubuf;               /* ... or a Unicode one */
    glui32 pos, len;
    void *file;                 /* SK_FILE: the app's handle */
    glui32 style;               /* of a window's stream */
};

struct glk_window_struct
{
    winid_t next, prev;
    glui32 type, rock;
    strid_t stream;
    winid_t parent, child1, child2;     /* a pair has two children */
    glui32 method, size;
    winid_t key;
    int cols, rows, cx, cy;             /* grid */
    unsigned char *cells;               /* cols * rows Latin-1 */
    int line_pending, char_pending;
    char *lbuf;
    glui32 *ubuf;
    glui32 lmax;
    int luni;
};

struct glk_fileref_struct
{
    frefid_t next, prev;
    glui32 usage, rock;
    int writing;
    void *file;                         /* opened by the prompt */
};

static winid_t windows, root;
static strid_t streams, current;
static frefid_t filerefs;

#define LINK(list, p) \
    do { (p)->prev = NULL; (p)->next = (list); \
         if (list) { (list)->prev = (p); } \
         (list) = (p); } while (0)
#define UNLINK(list, p) \
    do { if ((p)->prev) (p)->prev->next = (p)->next; else (list) = (p)->next; \
         if ((p)->next) (p)->next->prev = (p)->prev; } while (0)


/* ---- text output ------------------------------------------------------- */

static char obuf[PIECE];
static int olen;
static int out_bold, out_italic;        /* what the app has been told */

static void
out_flush (void)
{
    if (olen > 0 && host)
        {
            const int n = olen;

            olen = 0;
            host->text (host->ctx, obuf, n);
        }
}

static void
out_style (glui32 style)
{
    int bold = 0, italic = 0;

    switch (style)
        {
        case style_Emphasized: case style_Note: case style_BlockQuote:
            italic = 1;
            break;
        case style_Header: case style_Subheader: case style_Alert:
            bold = 1;
            break;
        default:
            break;
        }
    if (bold == out_bold && italic == out_italic)
        return;
    out_flush ();
    if (bold != out_bold)
        host->style (host->ctx, bold ? IFE_ST_BOLD_ON : IFE_ST_BOLD_OFF, "");
    if (italic != out_italic)
        host->style (host->ctx, italic ? IFE_ST_ITALIC_ON : IFE_ST_ITALIC_OFF,
                     "");
    out_bold = bold;
    out_italic = italic;
}

static void
out_char (glui32 ch)
{
    if (olen + 4 > (int) sizeof (obuf))
        out_flush ();
    if (ch == 0xa0)
        ch = ' ';
    if (ch < 0x80)
        obuf[olen++] = (char) ch;
    else if (ch < 0x800)
        {
            obuf[olen++] = (char) (0xc0 | (ch >> 6));
            obuf[olen++] = (char) (0x80 | (ch & 0x3f));
        }
    else if (ch < 0x10000)
        {
            obuf[olen++] = (char) (0xe0 | (ch >> 12));
            obuf[olen++] = (char) (0x80 | ((ch >> 6) & 0x3f));
            obuf[olen++] = (char) (0x80 | (ch & 0x3f));
        }
    else
        {
            obuf[olen++] = (char) (0xf0 | ((ch >> 18) & 7));
            obuf[olen++] = (char) (0x80 | ((ch >> 12) & 0x3f));
            obuf[olen++] = (char) (0x80 | ((ch >> 6) & 0x3f));
            obuf[olen++] = (char) (0x80 | (ch & 0x3f));
        }
}

/* one character to a stream; ch is Unicode */
static void
put_to (strid_t str, glui32 ch)
{
    if (!str || !str->writable)
        return;
    str->writecount++;
    switch (str->kind)
        {
        case SK_WINDOW:
            {
                const winid_t w = str->win;

                if (w->type == wintype_TextBuffer)
                    {
                        out_style (str->style);
                        out_char (ch);
                    }
                else if (w->type == wintype_TextGrid && w->cells)
                    {
                        if (ch == '\n')
                            {
                                w->cx = 0;
                                w->cy++;
                            }
                        else
                            {
                                if (w->cx >= w->cols)
                                    {
                                        w->cx = 0;
                                        w->cy++;
                                    }
                                if (w->cy < w->rows)
                                    w->cells[w->cy * w->cols + w->cx] =
                                        ch < 256 ? (unsigned char) ch : '?';
                                w->cx++;
                            }
                    }
            }
            break;
        case SK_MEMORY:
            if (str->pos < str->len)
                {
                    if (str->ubuf)
                        str->ubuf[str->pos] = ch;
                    else
                        str->mbuf[str->pos] = ch < 256 ? (unsigned char) ch
                                                       : '?';
                }
            str->pos++;
            break;
        case SK_FILE:
            if (str->file)
                {
                    const unsigned char c = ch < 256 ? (unsigned char) ch
                                                     : '?';

                    host->write_save (host->ctx, str->file, &c, 1);
                }
            break;
        default:
            break;
        }
}

static void
put_buffer_to (strid_t str, const unsigned char *buf, glui32 len)
{
    if (!str || !str->writable)
        return;
    if (str->kind == SK_FILE && str->file)
        {
            host->write_save (host->ctx, str->file, buf, (int32_t) len);
            str->writecount += len;
            return;
        }
    while (len--)
        put_to (str, *buf++);
}


/* ---- input ------------------------------------------------------------- */

static int
read_one (strid_t str, glui32 *ch)
{
    if (!str || !str->readable)
        return 0;
    switch (str->kind)
        {
        case SK_GAME:
            if (str->pos >= str->len)
                return 0;
            *ch = str->rbuf[str->pos++];
            break;
        case SK_MEMORY:
            if (str->pos >= str->len)
                return 0;
            *ch = str->ubuf ? str->ubuf[str->pos] : str->mbuf[str->pos];
            str->pos++;
            break;
        case SK_FILE:
            {
                unsigned char c;

                if (!str->file
                    || host->read_save (host->ctx, str->file, &c, 1) != 1)
                    return 0;
                *ch = c;
            }
            break;
        default:
            return 0;
        }
    str->readcount++;
    return 1;
}


/* ---- Glk: start, exit, gestalt ----------------------------------------- */

void
glk_exit (void)
{
    out_flush ();
    if (!end_code)
        end_code = IFE_END_OVER;
    longjmp (escape, 1);
}

void
glk_set_interrupt_handler (void (*func) (void))
{
    (void) func;
}

void
glk_tick (void)
{
}

static void load_blorb (void);
static int n_picts, n_snds;     /* pictures and sounds of the Blorb */

glui32
glk_gestalt_ext (glui32 sel, glui32 val, glui32 *arr, glui32 arrlen)
{
    (void) arr;
    (void) arrlen;
    switch (sel)
        {
        case gestalt_Version:
            return 0x00000706;
        case gestalt_CharInput:
            return val >= 32 && val < 0x110000 && val != 0x7f
                   && !(val >= 0x80 && val < 0xa0);
        case gestalt_LineInput:
            return val >= 32 && val < 0x110000 && val != 0x7f
                   && !(val >= 0x80 && val < 0xa0);
        case gestalt_CharOutput:
            if (arr && arrlen > 0)
                arr[0] = 1;
            if (val == '\n' || (val >= 32 && val < 127)
                || (val >= 160 && val < 256))
                return gestalt_CharOutput_ExactPrint;
            return gestalt_CharOutput_ApproxPrint;
        case gestalt_Unicode:
        case gestalt_LineInputEcho:
            return 1;
        case gestalt_Graphics:
            load_blorb ();
            return n_picts > 0;
        case gestalt_DrawImage:
            load_blorb ();
            return n_picts > 0 && val == wintype_TextBuffer;
        case gestalt_Sound:
            load_blorb ();
            return n_snds > 0;
        default:
            return 0;
        }
}

glui32
glk_gestalt (glui32 sel, glui32 val)
{
    return glk_gestalt_ext (sel, val, NULL, 0);
}

unsigned char
glk_char_to_lower (unsigned char ch)
{
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 0xc0 && ch <= 0xde && ch != 0xd7))
        return ch + 32;
    return ch;
}

unsigned char
glk_char_to_upper (unsigned char ch)
{
    if ((ch >= 'a' && ch <= 'z') || (ch >= 0xe0 && ch <= 0xfe && ch != 0xf7))
        return ch - 32;
    return ch;
}

static glui32
upper_of (glui32 c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xe0 && c <= 0xfe && c != 0xf7))
        return c - 32;
    if (c == 0xff)
        return 0x178;
    if ((c >= 0x100 && c < 0x138) || (c >= 0x14a && c < 0x178))
        return c & 1 ? c - 1 : c;
    if (c >= 0x3b1 && c <= 0x3c9 && c != 0x3c2)
        return c - 32;
    if (c >= 0x430 && c <= 0x44f)
        return c - 32;
    if (c >= 0x450 && c <= 0x45f)
        return c - 80;
    return c;
}

static glui32
lower_of (glui32 c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7))
        return c + 32;
    if (c == 0x178)
        return 0xff;
    if ((c >= 0x100 && c < 0x138) || (c >= 0x14a && c < 0x178))
        return c & 1 ? c : c + 1;
    if (c >= 0x391 && c <= 0x3a9)
        return c + 32;
    if (c >= 0x410 && c <= 0x42f)
        return c + 32;
    if (c >= 0x400 && c <= 0x40f)
        return c + 80;
    return c;
}

glui32
glk_buffer_to_lower_case_uni (glui32 *buf, glui32 len, glui32 numchars)
{
    glui32 i;

    for (i = 0; i < numchars && i < len; i++)
        buf[i] = lower_of (buf[i]);
    return numchars;
}

glui32
glk_buffer_to_upper_case_uni (glui32 *buf, glui32 len, glui32 numchars)
{
    glui32 i;

    for (i = 0; i < numchars && i < len; i++)
        buf[i] = upper_of (buf[i]);
    return numchars;
}

glui32
glk_buffer_to_title_case_uni (glui32 *buf, glui32 len, glui32 numchars,
                              glui32 lowerrest)
{
    glui32 i;

    for (i = 0; i < numchars && i < len; i++)
        {
            if (i == 0)
                buf[i] = upper_of (buf[i]);
            else if (lowerrest)
                buf[i] = lower_of (buf[i]);
        }
    return numchars;
}

glui32
glk_buffer_canon_decompose_uni (glui32 *buf, glui32 len, glui32 numchars)
{
    (void) buf;
    (void) len;
    return numchars;
}

glui32
glk_buffer_canon_normalize_uni (glui32 *buf, glui32 len, glui32 numchars)
{
    (void) buf;
    (void) len;
    return numchars;
}


/* ---- Glk: windows ------------------------------------------------------ */

static strid_t
new_stream (int kind, glui32 rock)
{
    strid_t s = ife_calloc (1, sizeof (*s));

    if (!s)
        die ("out of memory");
    s->kind = kind;
    s->rock = rock;
    LINK (streams, s);
    return s;
}

static void
free_stream (strid_t s)
{
    if (s == current)
        current = NULL;
    UNLINK (streams, s);
    ife_free (s);
}

winid_t
glk_window_get_root (void)
{
    return root;
}

static winid_t
new_window (glui32 type, glui32 rock)
{
    winid_t w = ife_calloc (1, sizeof (*w));

    if (!w)
        die ("out of memory");
    w->type = type;
    w->rock = rock;
    LINK (windows, w);
    if (type != wintype_Pair && type != wintype_Blank)
        {
            w->stream = new_stream (SK_WINDOW, 0);
            w->stream->win = w;
            w->stream->writable = 1;
        }
    return w;
}

static void
grid_size (winid_t w, glui32 method, glui32 size)
{
    int cols = GRID_COLS, rows = 1;
    const glui32 dir = method & winmethod_DirMask;

    if (dir == winmethod_Above || dir == winmethod_Below)
        rows = (method & winmethod_DivisionMask) == winmethod_Fixed
               ? (int) size : (int) (size * TEXT_ROWS / 100);
    else
        {
            cols = (method & winmethod_DivisionMask) == winmethod_Fixed
                   ? (int) size : (int) (size * GRID_COLS / 100);
            rows = TEXT_ROWS;
        }
    if (rows < 1)
        rows = 1;
    if (rows > GRID_MAX)
        rows = GRID_MAX;
    if (cols < 1)
        cols = 1;
    if (cols > 200)
        cols = 200;
    if (w->cells && (w->cols != cols || w->rows != rows))
        {
            unsigned char *cells = ife_malloc (cols * rows);

            if (cells)
                {
                    int x, y;

                    memset (cells, ' ', cols * rows);
                    for (y = 0; y < rows && y < w->rows; y++)
                        for (x = 0; x < cols && x < w->cols; x++)
                            cells[y * cols + x] = w->cells[y * w->cols + x];
                    ife_free (w->cells);
                    w->cells = cells;
                    w->cols = cols;
                    w->rows = rows;
                }
        }
    else if (!w->cells)
        {
            w->cells = ife_malloc (cols * rows);
            if (!w->cells)
                die ("out of memory");
            memset (w->cells, ' ', cols * rows);
            w->cols = cols;
            w->rows = rows;
        }
}

winid_t
glk_window_open (winid_t split, glui32 method, glui32 size, glui32 wintype,
                 glui32 rock)
{
    winid_t w, pair;

    if (wintype != wintype_TextBuffer && wintype != wintype_TextGrid
        && wintype != wintype_Blank)
        {
            warn ("window type not available");
            return NULL;
        }
    if (!split && root)
        return NULL;
    if (split && !root)
        return NULL;
    w = new_window (wintype, rock);
    if (wintype == wintype_TextGrid)
        grid_size (w, method, size);
    if (!split)
        {
            root = w;
            return w;
        }
    pair = new_window (wintype_Pair, 0);
    pair->method = method;
    pair->size = size;
    pair->key = w;
    pair->parent = split->parent;
    if (split->parent)
        {
            if (split->parent->child1 == split)
                split->parent->child1 = pair;
            else
                split->parent->child2 = pair;
        }
    else
        root = pair;
    pair->child1 = split;
    pair->child2 = w;
    split->parent = pair;
    w->parent = pair;
    return w;
}

void
glk_window_close (winid_t win, stream_result_t *result)
{
    winid_t pair, sibling;

    if (!win)
        return;
    out_flush ();
    if (result)
        {
            result->readcount = win->stream ? win->stream->readcount : 0;
            result->writecount = win->stream ? win->stream->writecount : 0;
        }
    pair = win->parent;
    if (pair)
        {
            sibling = pair->child1 == win ? pair->child2 : pair->child1;
            sibling->parent = pair->parent;
            if (pair->parent)
                {
                    if (pair->parent->child1 == pair)
                        pair->parent->child1 = sibling;
                    else
                        pair->parent->child2 = sibling;
                }
            else
                root = sibling;
            UNLINK (windows, pair);
            ife_free (pair);
        }
    else if (root == win)
        root = NULL;
    if (win->stream)
        free_stream (win->stream);
    ife_free (win->cells);
    UNLINK (windows, win);
    ife_free (win);
}

void
glk_window_get_size (winid_t win, glui32 *widthptr, glui32 *heightptr)
{
    glui32 w = 0, h = 0;

    if (win && win->type == wintype_TextGrid)
        {
            w = win->cols;
            h = win->rows;
        }
    else if (win && win->type == wintype_TextBuffer)
        {
            w = TEXT_COLS;
            h = TEXT_ROWS;
        }
    if (widthptr)
        *widthptr = w;
    if (heightptr)
        *heightptr = h;
}

void
glk_window_set_arrangement (winid_t win, glui32 method, glui32 size,
                            winid_t keywin)
{
    if (!win || win->type != wintype_Pair)
        return;
    win->method = method;
    win->size = size;
    if (keywin)
        win->key = keywin;
    if (win->key && win->key->type == wintype_TextGrid)
        grid_size (win->key, method, size);
}

void
glk_window_get_arrangement (winid_t win, glui32 *methodptr, glui32 *sizeptr,
                            winid_t *keywinptr)
{
    if (!win || win->type != wintype_Pair)
        return;
    if (methodptr)
        *methodptr = win->method;
    if (sizeptr)
        *sizeptr = win->size;
    if (keywinptr)
        *keywinptr = win->key;
}

winid_t
glk_window_iterate (winid_t win, glui32 *rockptr)
{
    winid_t w = win ? win->next : windows;

    if (w && rockptr)
        *rockptr = w->rock;
    return w;
}

glui32
glk_window_get_rock (winid_t win)
{
    return win ? win->rock : 0;
}

glui32
glk_window_get_type (winid_t win)
{
    return win ? win->type : 0;
}

winid_t
glk_window_get_parent (winid_t win)
{
    return win ? win->parent : NULL;
}

winid_t
glk_window_get_sibling (winid_t win)
{
    if (!win || !win->parent)
        return NULL;
    return win->parent->child1 == win ? win->parent->child2
                                      : win->parent->child1;
}

void
glk_window_clear (winid_t win)
{
    if (!win)
        return;
    if (win->type == wintype_TextBuffer)
        {
            out_flush ();
            host->style (host->ctx, IFE_ST_CLEAR, "");
        }
    else if (win->type == wintype_TextGrid && win->cells)
        {
            memset (win->cells, ' ', win->cols * win->rows);
            win->cx = win->cy = 0;
        }
}

void
glk_window_move_cursor (winid_t win, glui32 xpos, glui32 ypos)
{
    if (win && win->type == wintype_TextGrid)
        {
            win->cx = (int) xpos;
            win->cy = (int) ypos;
        }
}

strid_t
glk_window_get_stream (winid_t win)
{
    return win ? win->stream : NULL;
}

void
glk_window_set_echo_stream (winid_t win, strid_t str)
{
    (void) win;
    (void) str;
}

strid_t
glk_window_get_echo_stream (winid_t win)
{
    (void) win;
    return NULL;
}

void
glk_set_window (winid_t win)
{
    current = win ? win->stream : NULL;
}


/* ---- Glk: streams ------------------------------------------------------ */

/* The game file, once: engines open it by name. */
strid_t
glkunix_stream_open_pathname (char *pathname, glui32 textmode, glui32 rock)
{
    strid_t s;

    (void) pathname;
    (void) textmode;
    if (!game_data)
        return NULL;
    s = new_stream (SK_GAME, rock);
    s->readable = 1;
    s->rbuf = game_data;
    s->len = (glui32) game_size;
    return s;
}

strid_t
glkunix_stream_open_pathname_gen (char *pathname, glui32 writemode,
                                  glui32 textmode, glui32 rock)
{
    if (writemode)
        return NULL;
    return glkunix_stream_open_pathname (pathname, textmode, rock);
}

void
glkunix_set_base_file (char *filename)
{
    (void) filename;
}

strid_t
glk_stream_open_memory (char *buf, glui32 buflen, glui32 fmode, glui32 rock)
{
    strid_t s = new_stream (SK_MEMORY, rock);

    s->mbuf = (unsigned char *) buf;
    s->len = buf ? buflen : 0;
    s->readable = fmode == filemode_Read || fmode == filemode_ReadWrite;
    s->writable = fmode != filemode_Read;
    return s;
}

strid_t
glk_stream_open_memory_uni (glui32 *buf, glui32 buflen, glui32 fmode,
                            glui32 rock)
{
    strid_t s = new_stream (SK_MEMORY, rock);

    s->ubuf = buf;
    s->len = buf ? buflen : 0;
    s->readable = fmode == filemode_Read || fmode == filemode_ReadWrite;
    s->writable = fmode != filemode_Read;
    return s;
}

strid_t
glk_stream_open_file (frefid_t fileref, glui32 fmode, glui32 rock)
{
    strid_t s;

    if (!fileref || !fileref->file)
        return NULL;
    s = new_stream (SK_FILE, rock);
    s->file = fileref->file;
    fileref->file = NULL;               /* the stream closes it */
    s->readable = fmode == filemode_Read || fmode == filemode_ReadWrite;
    s->writable = fmode != filemode_Read;
    return s;
}

strid_t
glk_stream_open_file_uni (frefid_t fileref, glui32 fmode, glui32 rock)
{
    return glk_stream_open_file (fileref, fmode, rock);
}

void
glk_stream_close (strid_t str, stream_result_t *result)
{
    if (!str)
        return;
    if (str->kind == SK_WINDOW)
        {
            warn ("cannot close a window's stream");
            return;
        }
    if (result)
        {
            result->readcount = str->readcount;
            result->writecount = str->writecount;
        }
    if (str->kind == SK_FILE && str->file)
        host->close_save (host->ctx, str->file);
    free_stream (str);
}

strid_t
glk_stream_iterate (strid_t str, glui32 *rockptr)
{
    strid_t s = str ? str->next : streams;

    if (s && rockptr)
        *rockptr = s->rock;
    return s;
}

glui32
glk_stream_get_rock (strid_t str)
{
    return str ? str->rock : 0;
}

void
glk_stream_set_position (strid_t str, glsi32 pos, glui32 seekmode)
{
    glsi32 at;

    if (!str || (str->kind != SK_GAME && str->kind != SK_MEMORY))
        return;
    at = seekmode == seekmode_Current ? (glsi32) str->pos + pos
         : seekmode == seekmode_End ? (glsi32) str->len + pos : pos;
    if (at < 0)
        at = 0;
    if ((glui32) at > str->len)
        at = (glsi32) str->len;
    str->pos = (glui32) at;
}

glui32
glk_stream_get_position (strid_t str)
{
    return str ? str->pos : 0;
}

void
glk_stream_set_current (strid_t str)
{
    current = str;
}

strid_t
glk_stream_get_current (void)
{
    return current;
}


/* ---- Glk: output ------------------------------------------------------- */

void
glk_put_char (unsigned char ch)
{
    put_to (current, ch);
}

void
glk_put_char_stream (strid_t str, unsigned char ch)
{
    put_to (str, ch);
}

void
glk_put_string (char *s)
{
    put_buffer_to (current, (const unsigned char *) s, (glui32) strlen (s));
}

void
glk_put_string_stream (strid_t str, char *s)
{
    put_buffer_to (str, (const unsigned char *) s, (glui32) strlen (s));
}

void
glk_put_buffer (char *buf, glui32 len)
{
    put_buffer_to (current, (const unsigned char *) buf, len);
}

void
glk_put_buffer_stream (strid_t str, char *buf, glui32 len)
{
    put_buffer_to (str, (const unsigned char *) buf, len);
}

void
glk_put_char_uni (glui32 ch)
{
    put_to (current, ch);
}

void
glk_put_char_stream_uni (strid_t str, glui32 ch)
{
    put_to (str, ch);
}

void
glk_put_string_uni (glui32 *s)
{
    while (*s)
        put_to (current, *s++);
}

void
glk_put_string_stream_uni (strid_t str, glui32 *s)
{
    while (*s)
        put_to (str, *s++);
}

void
glk_put_buffer_uni (glui32 *buf, glui32 len)
{
    while (len--)
        put_to (current, *buf++);
}

void
glk_put_buffer_stream_uni (strid_t str, glui32 *buf, glui32 len)
{
    while (len--)
        put_to (str, *buf++);
}

void
glk_set_style (glui32 styl)
{
    if (current && current->kind == SK_WINDOW)
        current->style = styl < style_NUMSTYLES ? styl : 0;
}

void
glk_set_style_stream (strid_t str, glui32 styl)
{
    if (str && str->kind == SK_WINDOW)
        str->style = styl < style_NUMSTYLES ? styl : 0;
}

void
glk_stylehint_set (glui32 wintype, glui32 styl, glui32 hint, glsi32 val)
{
    (void) wintype;
    (void) styl;
    (void) hint;
    (void) val;
}

void
glk_stylehint_clear (glui32 wintype, glui32 styl, glui32 hint)
{
    (void) wintype;
    (void) styl;
    (void) hint;
}

glui32
glk_style_distinguish (winid_t win, glui32 styl1, glui32 styl2)
{
    (void) win;
    return styl1 != styl2 && (styl1 || styl2);
}

glui32
glk_style_measure (winid_t win, glui32 styl, glui32 hint, glui32 *result)
{
    (void) win;
    (void) styl;
    (void) hint;
    (void) result;
    return 0;
}


/* ---- Glk: reading a stream --------------------------------------------- */

glsi32
glk_get_char_stream (strid_t str)
{
    glui32 ch;

    if (!read_one (str, &ch))
        return -1;
    return ch < 256 ? (glsi32) ch : '?';
}

glsi32
glk_get_char_stream_uni (strid_t str)
{
    glui32 ch;

    return read_one (str, &ch) ? (glsi32) ch : -1;
}

glui32
glk_get_buffer_stream (strid_t str, char *buf, glui32 len)
{
    glui32 n = 0;

    if (str && str->kind == SK_GAME && str->readable)
        {
            if (len > str->len - str->pos)
                len = str->len - str->pos;
            memcpy (buf, str->rbuf + str->pos, len);
            str->pos += len;
            str->readcount += len;
            return len;
        }
    if (str && str->kind == SK_FILE && str->readable && str->file)
        {
            const int32_t got = host->read_save (host->ctx, str->file, buf,
                                                 (int32_t) len);

            if (got > 0)
                {
                    str->readcount += got;
                    return (glui32) got;
                }
            return 0;
        }
    while (n < len)
        {
            glui32 ch;

            if (!read_one (str, &ch))
                break;
            buf[n++] = ch < 256 ? (char) ch : '?';
        }
    return n;
}

glui32
glk_get_buffer_stream_uni (strid_t str, glui32 *buf, glui32 len)
{
    glui32 n = 0;

    while (n < len && read_one (str, &buf[n]))
        n++;
    return n;
}

glui32
glk_get_line_stream (strid_t str, char *buf, glui32 len)
{
    glui32 n = 0;

    while (n + 1 < len)
        {
            glui32 ch;

            if (!read_one (str, &ch))
                break;
            buf[n++] = ch < 256 ? (char) ch : '?';
            if (ch == '\n')
                break;
        }
    if (len > 0)
        buf[n] = '\0';
    return n;
}

glui32
glk_get_line_stream_uni (strid_t str, glui32 *buf, glui32 len)
{
    glui32 n = 0;

    while (n + 1 < len)
        {
            glui32 ch;

            if (!read_one (str, &ch))
                break;
            buf[n++] = ch;
            if (ch == '\n')
                break;
        }
    if (len > 0)
        buf[n] = 0;
    return n;
}


/* ---- Glk: file references ---------------------------------------------- */

frefid_t
glk_fileref_create_by_prompt (glui32 usage, glui32 fmode, glui32 rock)
{
    frefid_t f;
    void *file;

    out_flush ();
    file = host->open_save (host->ctx, fmode != filemode_Read);
    if (!file)
        return NULL;
    f = ife_calloc (1, sizeof (*f));
    if (!f)
        {
            host->close_save (host->ctx, file);
            return NULL;
        }
    f->usage = usage;
    f->rock = rock;
    f->writing = fmode != filemode_Read;
    f->file = file;
    LINK (filerefs, f);
    return f;
}

frefid_t
glk_fileref_create_temp (glui32 usage, glui32 rock)
{
    (void) usage;
    (void) rock;
    return NULL;
}

frefid_t
glk_fileref_create_by_name (glui32 usage, char *name, glui32 rock)
{
    (void) usage;
    (void) name;
    (void) rock;
    warn ("files by name are not available");
    return NULL;
}

frefid_t
glk_fileref_create_from_fileref (glui32 usage, frefid_t fref, glui32 rock)
{
    (void) usage;
    (void) fref;
    (void) rock;
    return NULL;
}

void
glk_fileref_destroy (frefid_t fref)
{
    if (!fref)
        return;
    if (fref->file)
        host->close_save (host->ctx, fref->file);
    UNLINK (filerefs, fref);
    ife_free (fref);
}

frefid_t
glk_fileref_iterate (frefid_t fref, glui32 *rockptr)
{
    frefid_t f = fref ? fref->next : filerefs;

    if (f && rockptr)
        *rockptr = f->rock;
    return f;
}

glui32
glk_fileref_get_rock (frefid_t fref)
{
    return fref ? fref->rock : 0;
}

void
glk_fileref_delete_file (frefid_t fref)
{
    (void) fref;
}

glui32
glk_fileref_does_file_exist (frefid_t fref)
{
    (void) fref;
    return 0;
}



/* ---- stdio on the game's files ----------------------------------------- */

#define SAVE_TOKEN "\001save"

enum { FK_MEM = 1, FK_HOST };

struct IFFILE
{
    int kind;
    const unsigned char *buf;       /* FK_MEM */
    long pos, len;
    void *host;                     /* FK_HOST: the app's handle */
    int writing;
};

static void *pending_file;          /* chosen by the player, not yet opened */
static int pending_writing;
static unsigned char *aux_data;     /* the related file */
static long aux_size;
static int aux_tried;

/* The name of the file the player chose: a token for ife_fopen(). */
const char *
glkunix_fileref_get_filename (frefid_t fref)
{
    if (!fref || !fref->file)
        return "";
    if (pending_file)
        host->close_save (host->ctx, pending_file);
    pending_file = fref->file;
    pending_writing = fref->writing;
    fref->file = NULL;
    return SAVE_TOKEN;
}

static void
load_aux (void)
{
    void *h;
    long cap = 16384;

    if (aux_tried)
        return;
    aux_tried = 1;
    if (!ifglk_desc.related || !host->open_related)
        return;
    h = host->open_related (host->ctx, ifglk_desc.related);
    if (!h)
        return;
    aux_data = host->alloc (host->ctx, (int32_t) cap);
    while (aux_data)
        {
            int32_t got;

            if (aux_size == cap)
                {
                    unsigned char *bigger;

                    cap *= 2;
                    bigger = host->resize (host->ctx, aux_data, (int32_t) cap);
                    if (!bigger)
                        {
                            host->release (host->ctx, aux_data);
                            aux_data = NULL;
                            break;
                        }
                    aux_data = bigger;
                }
            got = host->read_save (host->ctx, h, aux_data + aux_size,
                                   (int32_t) (cap - aux_size));
            if (got <= 0)
                break;
            aux_size += got;
        }
    host->close_save (host->ctx, h);
}

static int
has_extension (const char *name, const char *ext)
{
    const char *dot = strrchr (name, '.');
    size_t i;

    if (!dot || !ext)
        return 0;
    dot++;
    for (i = 0; ext[i]; i++)
        if (!dot[i] || (dot[i] | 0x20) != (ext[i] | 0x20))
            return 0;
    return dot[i] == '\0';
}

IFFILE *
ife_fopen (const char *name, const char *mode)
{
    IFFILE *f;
    const int writing = mode[0] == 'w' || mode[0] == 'a' || mode[1] == '+';

    if (strcmp (name, SAVE_TOKEN) == 0)
        {
            if (!pending_file || writing != pending_writing)
                return NULL;
            f = ife_calloc (1, sizeof (*f));
            if (!f)
                return NULL;
            f->kind = FK_HOST;
            f->host = pending_file;
            f->writing = writing;
            pending_file = NULL;
            return f;
        }
    if (writing)
        return NULL;
    f = ife_calloc (1, sizeof (*f));
    if (!f)
        return NULL;
    f->kind = FK_MEM;
    if (has_extension (name, ifglk_desc.related))
        {
            load_aux ();
            if (!aux_data)
                {
                    ife_free (f);
                    return NULL;
                }
            f->buf = aux_data;
            f->len = aux_size;
        }
    else if (game_data)
        {
            f->buf = game_data;
            f->len = game_size;
        }
    else
        {
            ife_free (f);
            return NULL;
        }
    return f;
}

int
ife_fclose (IFFILE *f)
{
    if (!f)
        return -1;
    if (f->kind == FK_HOST)
        host->close_save (host->ctx, f->host);
    ife_free (f);
    return 0;
}

size_t
ife_fread (void *ptr, size_t size, size_t n, IFFILE *f)
{
    size_t total = size * n, got;

    if (!f || !total)
        return 0;
    if (f->kind == FK_MEM)
        {
            if ((long) total > f->len - f->pos)
                total = (size_t) (f->len - f->pos);
            memcpy (ptr, f->buf + f->pos, total);
            f->pos += (long) total;
            got = total;
        }
    else
        {
            const int32_t r = host->read_save (host->ctx, f->host, ptr,
                                               (int32_t) total);

            got = r > 0 ? (size_t) r : 0;
            f->pos += (long) got;
        }
    return got / size;
}

size_t
ife_fwrite (const void *ptr, size_t size, size_t n, IFFILE *f)
{
    if (!f || f->kind != FK_HOST || !f->writing || size * n == 0)
        return 0;
    host->write_save (host->ctx, f->host, ptr, (int32_t) (size * n));
    f->pos += (long) (size * n);
    return n;
}

int
ife_fgetc (IFFILE *f)
{
    unsigned char c;

    return ife_fread (&c, 1, 1, f) == 1 ? c : -1;
}

int
ife_fseek (IFFILE *f, long offset, int whence)
{
    long at;

    if (!f || f->kind != FK_MEM)
        return -1;
    at = whence == 1 ? f->pos + offset : whence == 2 ? f->len + offset
                                                      : offset;
    if (at < 0)
        return -1;
    f->pos = at;
    return 0;
}

long
ife_ftell (IFFILE *f)
{
    return f ? f->pos : -1;
}

void
ife_rewind (IFFILE *f)
{
    if (f && f->kind == FK_MEM)
        f->pos = 0;
}


/* ---- Glk: events ------------------------------------------------------- */

/* UTF-8 line from the app into Latin-1 or Unicode */
static glui32
decode_utf8 (const unsigned char **s)
{
    glui32 u = *(*s)++;
    int more = u >= 0xf0 ? 3 : u >= 0xe0 ? 2 : u >= 0xc0 ? 1 : 0;

    if (u < 0x80)
        return u;
    if (!more)
        return '?';
    u &= 0x3f >> more;
    for (; more > 0 && (**s & 0xc0) == 0x80; more--)
        u = (u << 6) | (*(*s)++ & 0x3f);
    return more > 0 ? '?' : u;
}

static glui32
store_line (winid_t w, const char *line)
{
    const unsigned char *s = (const unsigned char *) line;
    glui32 n = 0;

    while (*s && n < w->lmax)
        {
            const glui32 u = decode_utf8 (&s);

            if (w->luni)
                w->ubuf[n++] = u;
            else
                w->lbuf[n++] = u < 256 ? (char) u : '?';
        }
    return n;
}

/* What the app asked for instead of a line.  Returns the text to type. */
static const char *
action_text (int32_t in)
{
    const char *text;

    if (in <= IFE_IN_TEXT || in > IFE_IN_RESTORE)
        return NULL;
    text = ifglk_desc.action[in];
    host->done (host->ctx, in, text != NULL);
    return text;
}

void
glk_request_line_event (winid_t win, char *buf, glui32 maxlen, glui32 initlen)
{
    (void) initlen;
    if (!win)
        return;
    win->line_pending = 1;
    win->lbuf = buf;
    win->ubuf = NULL;
    win->luni = 0;
    win->lmax = maxlen;
}

void
glk_request_line_event_uni (winid_t win, glui32 *buf, glui32 maxlen,
                            glui32 initlen)
{
    (void) initlen;
    if (!win)
        return;
    win->line_pending = 1;
    win->lbuf = NULL;
    win->ubuf = buf;
    win->luni = 1;
    win->lmax = maxlen;
}

void
glk_cancel_line_event (winid_t win, event_t *event)
{
    if (event)
        memset (event, 0, sizeof (*event));
    if (win)
        win->line_pending = 0;
}

void
glk_request_char_event (winid_t win)
{
    if (win)
        win->char_pending = 1;
}

void
glk_request_char_event_uni (winid_t win)
{
    glk_request_char_event (win);
}

void
glk_cancel_char_event (winid_t win)
{
    if (win)
        win->char_pending = 0;
}

void
glk_request_mouse_event (winid_t win)
{
    (void) win;
}

void
glk_cancel_mouse_event (winid_t win)
{
    (void) win;
}

void
glk_request_timer_events (glui32 ms)
{
    (void) ms;
}

void
glk_set_echo_line_event (winid_t win, glui32 val)
{
    (void) win;
    (void) val;
}

void
glk_set_terminators_line_event (winid_t win, glui32 *keycodes, glui32 count)
{
    (void) win;
    (void) keycodes;
    (void) count;
}

void
glk_select (event_t *event)
{
    winid_t w;

    memset (event, 0, sizeof (*event));
    out_flush ();
    for (w = windows; w; w = w->next)
        if (w->line_pending)
            {
                char line[LINE];

                for (;;)
                    {
                        int32_t in;
                        const char *typed;

                        line[0] = '\0';
                        in = host->read_line (host->ctx, line, sizeof (line));
                        if (dead)
                            longjmp (escape, 1);
                        if (in == IFE_IN_QUIT)
                            {
                                end_code = IFE_END_QUIT;
                                longjmp (escape, 1);
                            }
                        if (in == IFE_IN_TEXT)
                            break;
                        typed = action_text (in);
                        if (typed)
                            {
                                snprintf (line, sizeof (line), "%s", typed);
                                break;
                            }
                    }
                w->line_pending = 0;
                event->type = evtype_LineInput;
                event->win = w;
                event->val1 = store_line (w, line);
                return;
            }
    for (w = windows; w; w = w->next)
        if (w->char_pending)
            {
                const int32_t in = host->read_key (host->ctx);

                if (dead)
                    longjmp (escape, 1);
                if (in == IFE_IN_QUIT)
                    {
                        end_code = IFE_END_QUIT;
                        longjmp (escape, 1);
                    }
                w->char_pending = 0;
                event->type = evtype_CharInput;
                event->win = w;
                event->val1 = ' ';
                return;
            }
}

void
glk_select_poll (event_t *event)
{
    memset (event, 0, sizeof (*event));
}


/* ---- Blorb: the pictures and sounds of a game -------------------------- */

/*
 * The resource file next to the game (Alan 3: game.a3r) is a Blorb: a FORM
 * of type IFRS whose first chunk, RIdx, says where each resource begins.
 * Only that index is read here.  A picture or sound goes to the app as the
 * place of its chunk (picture() or sound() with a name that is just the
 * extension, length 0); the app reads and decodes it.
 */

#define MAX_PICTS 400
#define MAX_SNDS  200

typedef struct { uint32_t number, start; } RESOURCE;

static RESOURCE picts[MAX_PICTS], snds[MAX_SNDS];
static int blorb_tried;

static uint32_t
be32 (const unsigned char *p)
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16
           | (uint32_t) p[2] << 8 | p[3];
}

/* exactly size bytes from the app's file */
static int
read_all (void *h, void *buf, int32_t size)
{
    unsigned char *p = buf;

    while (size > 0)
        {
            int32_t got = host->read_save (host->ctx, h, p, size);

            if (got <= 0)
                return 0;
            p += got;
            size -= got;
        }
    return 1;
}

static void
load_blorb (void)
{
    unsigned char head[24], entry[12];
    uint32_t n, i;
    int pictures, sounds;
    void *h;

    if (blorb_tried || !running)
        return;
    blorb_tried = 1;
    pictures = (ifglk_desc.caps & IFE_CAP_PICTURES) && host->picture;
    sounds = (ifglk_desc.caps & IFE_CAP_SOUND) && host->sound;
    if (!(pictures || sounds) || !ifglk_desc.blorb || !host->open_related)
        return;
    h = host->open_related (host->ctx, ifglk_desc.blorb);
    if (!h)
        return;
    if (read_all (h, head, 24) && !memcmp (head, "FORM", 4)
        && !memcmp (head + 8, "IFRS", 4) && !memcmp (head + 12, "RIdx", 4))
        {
            n = be32 (head + 20);
            for (i = 0; i < n; i++)
                {
                    RESOURCE *r = NULL;

                    if (!read_all (h, entry, 12))
                        break;
                    if (pictures && !memcmp (entry, "Pict", 4)
                        && n_picts < MAX_PICTS)
                        r = &picts[n_picts++];
                    else if (sounds && !memcmp (entry, "Snd ", 4)
                             && n_snds < MAX_SNDS)
                        r = &snds[n_snds++];
                    if (r)
                        {
                            r->number = be32 (entry + 4);
                            r->start = be32 (entry + 8);
                        }
                }
        }
    host->close_save (host->ctx, h);
}

/* the resource of that number in a list of n; NULL: not there */
static const RESOURCE *
find_resource (const RESOURCE *list, int n, glui32 number)
{
    int i;

    for (i = 0; i < n; i++)
        if (list[i].number == number)
            return &list[i];
    return NULL;
}


/* ---- Glk: pictures ----------------------------------------------------- */

glui32
glk_image_draw (winid_t win, glui32 image, glsi32 val1, glsi32 val2)
{
    const RESOURCE *r;
    char name[8];

    (void) val1; (void) val2;
    load_blorb ();
    r = find_resource (picts, n_picts, image);
    if (!win || !r)
        return 0;
    out_flush ();
    snprintf (name, sizeof name, ".%s", ifglk_desc.blorb);
    host->picture (host->ctx, name, (int32_t) r->start, 0);
    return 1;
}

glui32
glk_image_draw_scaled (winid_t win, glui32 image, glsi32 val1, glsi32 val2,
                       glui32 width, glui32 height)
{
    (void) width; (void) height;
    return glk_image_draw (win, image, val1, val2);
}

glui32
glk_image_get_info (glui32 image, glui32 *width, glui32 *height)
{
    (void) image; (void) width; (void) height;
    return 0;
}

void
glk_window_flow_break (winid_t win)
{
    (void) win;
}

void
glk_window_erase_rect (winid_t win, glsi32 left, glsi32 top, glui32 width,
                       glui32 height)
{
    (void) win; (void) left; (void) top; (void) width; (void) height;
}

void
glk_window_fill_rect (winid_t win, glui32 color, glsi32 left, glsi32 top,
                      glui32 width, glui32 height)
{
    (void) win; (void) color; (void) left; (void) top; (void) width;
    (void) height;
}

void
glk_window_set_background_color (winid_t win, glui32 color)
{
    (void) win; (void) color;
}

/*
 * Sound: one sample at a time, from the Blorb.  All channels are the one
 * the app has: playing on any replaces what plays.
 */

static int the_channel;             /* its address is the channel */

schanid_t
glk_schannel_create (glui32 rock)
{
    (void) rock;
    load_blorb ();
    return n_snds ? (schanid_t) (void *) &the_channel : NULL;
}

void
glk_schannel_destroy (schanid_t chan)
{
    glk_schannel_stop (chan);
}

schanid_t
glk_schannel_iterate (schanid_t chan, glui32 *rockptr)
{
    (void) chan; (void) rockptr;
    return NULL;
}

glui32
glk_schannel_get_rock (schanid_t chan)
{
    (void) chan;
    return 0;
}

glui32
glk_schannel_play_ext (schanid_t chan, glui32 snd, glui32 repeats,
                       glui32 notify)
{
    const RESOURCE *r;
    char name[8];

    (void) notify;
    r = find_resource (snds, n_snds, snd);
    if (!chan || !r || !repeats)
        return 0;
    out_flush ();
    snprintf (name, sizeof name, ".%s", ifglk_desc.blorb);
    /* repeats -1: for ever */
    host->sound (host->ctx, name, (int32_t) r->start, 0,
                 repeats == (glui32) -1);
    return 1;
}

glui32
glk_schannel_play (schanid_t chan, glui32 snd)
{
    return glk_schannel_play_ext (chan, snd, 1, 0);
}

void
glk_schannel_stop (schanid_t chan)
{
    if (chan && running)
        host->sound (host->ctx, NULL, 0, 0, 0);
}

void
glk_schannel_set_volume (schanid_t chan, glui32 vol)
{
    (void) chan; (void) vol;
}

void
glk_sound_load_hint (glui32 snd, glui32 flag)
{
    (void) snd; (void) flag;
}

void
glk_set_hyperlink (glui32 linkval)
{
    (void) linkval;
}

void
glk_set_hyperlink_stream (strid_t str, glui32 linkval)
{
    (void) str; (void) linkval;
}

void
glk_request_hyperlink_event (winid_t win)
{
    (void) win;
}

void
glk_cancel_hyperlink_event (winid_t win)
{
    (void) win;
}


/* Gargoyle's extras that some engines call */

void
garglk_set_program_name (const char *name)
{
    (void) name;
}

void
garglk_set_program_info (const char *info)
{
    (void) info;
}

void
garglk_set_story_name (const char *name)
{
    (void) name;
}


/* ---- the engine table --------------------------------------------------- */

/*
 * Every call into the engine sits between ENTER and LEAVE, so that die()
 * and glk_exit() have somewhere to go.  Calls nest (the app asks for the
 * status line from inside read_line), hence the saved jmp_buf.
 */
#define ENTER(on_error)                                                 \
    jmp_buf outer;                                                      \
    const int was_armed = armed;                                        \
    if (dead || !host)                                                  \
        return on_error;                                                \
    memcpy (&outer, &escape, sizeof (jmp_buf));                         \
    if (setjmp (escape))                                                \
        {                                                               \
            memcpy (&escape, &outer, sizeof (jmp_buf));                 \
            armed = was_armed;                                          \
            return on_error;                                            \
        }                                                               \
    armed = 1

#define LEAVE()                                                         \
    do {                                                                \
        memcpy (&escape, &outer, sizeof (jmp_buf));                     \
        armed = was_armed;                                              \
    } while (0)

static int32_t
engine_init (const IFE_HOST *table)
{
    if (!table || table->size < (int32_t) sizeof (IFE_HOST))
        return 0;
    host = table;
    return 1;
}

static int32_t
engine_probe (const void *head, int32_t size)
{
    return ifglk_desc.probe (head, size);
}

/* The whole game file, in memory: the engines seek in it. */
static IFE_GAME *
engine_open (IFE_READ read, void *read_ctx, uint32_t seed)
{
    int32_t size = 0, cap = 32768, got;
    unsigned char *data;

    (void) seed;
    if (opened || !read || !host)
        return NULL;
    data = host->alloc (host->ctx, cap);
    if (!data)
        return NULL;
    for (;;)
        {
            if (size == cap)
                {
                    unsigned char *bigger;

                    cap *= 2;
                    bigger = host->resize (host->ctx, data, cap);
                    if (!bigger)
                        {
                            host->release (host->ctx, data);
                            return NULL;
                        }
                    data = bigger;
                }
            got = read (read_ctx, data + size, cap - size);
            if (got <= 0)
                break;
            size += got;
        }
    if (size == 0 || !ifglk_desc.probe (data, size < 64 ? size : 64))
        {
            host->release (host->ctx, data);
            return NULL;
        }
    game_data = host->resize (host->ctx, data, size);
    if (!game_data)
        game_data = data;
    game_size = size;
    opened = 1;
    return (IFE_GAME *) game_data;
}

static int32_t
engine_run (IFE_GAME *game)
{
    jmp_buf outer;
    const int was_armed = armed;

    if (!game || !opened || running || dead)
        return IFE_END_ERROR;
    memcpy (&outer, &escape, sizeof (jmp_buf));
    end_code = 0;
    if (setjmp (escape) == 0)
        {
            armed = 1;
            running = 1;
            ifglk_desc.main ();
            out_flush ();
            end_code = IFE_END_OVER;
        }
    memcpy (&escape, &outer, sizeof (jmp_buf));
    armed = was_armed;
    running = 0;
    return dead ? IFE_END_ERROR : end_code;
}

static void
engine_close (IFE_GAME *game)
{
    if (!game || running)
        return;
    /* what the engine still holds is freed by the app */
    if (game_data)
        host->release (host->ctx, game_data);
    if (aux_data)
        host->release (host->ctx, aux_data);
    if (pending_file)
        host->close_save (host->ctx, pending_file);
    aux_data = NULL;
    aux_size = 0;
    aux_tried = 0;
    pending_file = NULL;
    opened = 0;
    game_data = NULL;
    game_size = 0;
    windows = root = NULL;
    streams = current = NULL;
    filerefs = NULL;
}

/* a grid window's rows as one status line */
static int32_t
status_text (char *buf, int32_t size)
{
    winid_t w;
    int32_t n = 0;
    int y, x;

    for (w = windows; w; w = w->next)
        if (w->type == wintype_TextGrid && w->cells)
            for (y = 0; y < w->rows; y++)
                {
                    const unsigned char *row = w->cells + y * w->cols;
                    int end = w->cols, start = 0;
                    int spaces = 0;

                    while (end > 0 && row[end - 1] == ' ')
                        end--;
                    while (start < end && row[start] == ' ')
                        start++;
                    if (start == end)
                        continue;
                    if (n > 0 && n + 3 < size)
                        {
                            buf[n++] = ' ';
                            buf[n++] = '|';
                            buf[n++] = ' ';
                        }
                    for (x = start; x < end; x++)
                        {
                            const unsigned char c = row[x];

                            spaces = c == ' ' ? spaces + 1 : 0;
                            if (spaces > 3)
                                continue;
                            if (c < 0x80 && n + 1 < size)
                                buf[n++] = (char) c;
                            else if (c >= 0x80 && n + 2 < size)
                                {
                                    buf[n++] = (char) (0xc0 | (c >> 6));
                                    buf[n++] = (char) (0x80 | (c & 0x3f));
                                }
                        }
                }
    if (size > 0)
        buf[n] = '\0';
    return n;
}

static int32_t
engine_text_info (IFE_GAME *game, int32_t what, char *buf, int32_t size)
{
    if (size <= 0)
        return 0;
    buf[0] = '\0';
    if (!game || !opened)
        return 0;
    switch (what)
        {
        case IFE_TEXT_TITLE:
            if (ifglk_desc.title)
                return ifglk_desc.title (game_data, game_size, buf, size);
            return 0;
        case IFE_TEXT_STATUS:
            return status_text (buf, size);
        default:
            return 0;
        }
}

static int32_t
engine_number_info (IFE_GAME *game, int32_t what)
{
    (void) game;
    (void) what;
    return 0;
}

static void
engine_set_option (IFE_GAME *game, int32_t option, int32_t on)
{
    (void) game;
    (void) option;
    (void) on;
}

static int32_t
engine_get_option (IFE_GAME *game, int32_t option)
{
    (void) game;
    (void) option;
    return 0;
}

const IFE_ENGINE *
ife_engine (void)
{
    static const IFE_ENGINE engine = {
        sizeof (IFE_ENGINE),
        IFE_VERSION,
        0,
        NULL, NULL, NULL,
        engine_init,
        engine_probe,
        engine_open,
        engine_run,
        engine_close,
        engine_text_info,
        engine_number_info,
        engine_set_option,
        engine_get_option
    };
    static IFE_ENGINE filled;

    if (!filled.size)
        {
            filled = engine;
            filled.caps = ifglk_desc.caps | IFE_CAP_OWN_PROMPT;
            filled.name = ifglk_desc.name;
            filled.engine_version = ifglk_desc.version;
            filled.extensions = ifglk_desc.extensions;
        }
    return &filled;
}

/* printf and friends of the engines go to the log */
#include <stdarg.h>

int
ife_printf (const char *format, ...)
{
    char text[MESSAGE];
    va_list ap;

    va_start (ap, format);
    vsnprintf (text, sizeof (text), format, ap);
    va_end (ap);
    ife_log (text);
    return 0;
}

char *
ife_strdup (const char *s)
{
    const size_t n = strlen (s) + 1;
    char *copy = ife_malloc (n);

    if (copy)
        memcpy (copy, s, n);
    return copy;
}

/* ---- date and time: only what a game's log file name needs ---------------- */

void
glk_current_time (glktimeval_t *tv)
{
    tv->high_sec = 0;
    tv->low_sec = (glui32) ife_time (NULL);
    tv->microsec = 0;
}

void
glk_time_to_date_local (glktimeval_t *tv, glkdate_t *date)
{
    (void) tv;
    memset (date, 0, sizeof *date);
    date->year = 1980;
    date->month = 1;
    date->day = 1;
}
