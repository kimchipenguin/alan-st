/*
 * IMGLOAD.TTP - picture loader helper (from TxtView and Hugo)
 *
 * The program does not decode pictures itself.  It starts this small program,
 * which loads a zView codec (an LDG library) into its own process, lets the
 * codec decode the picture, scales it down to the wanted size and writes the
 * rows to a file.  Then it ends, and TOS frees everything the codec took.
 * When a codec is missing or broken, only this helper fails: the program checks
 * the exit code and the file, and goes on without it.
 *
 *   IMGLOAD.TTP <request file>
 *
 * The request file holds three lines, written by the program:
 *   picture path
 *   the program's folder (with a trailing backslash)
 *   maximum width and height in pixels, then the pixel's width and
 *   height (any unit; optional): wide or tall pixels make the picture
 *   narrower or flatter, so it keeps its shape on the screen
 * The helper replaces it with the result:
 *   "TVIM", short width, height, byte bottom-up flag, byte channels
 *   (1 grey, 3 RGB), short source width, height, 2 bytes reserved
 *   (16 bytes in all), then height rows of width * channels bytes, top
 *   row first, or bottom row first when the flag is set (GEMDOS cannot
 *   seek past the end of a file, so the rows go out in the codec's order).
 *
 * The codec is loaded with ldg_load() (Pexec 3 + 4), without the LDG
 * manager, so it never stays in memory after the helper ends.
 *
 * Exit codes: 0 ok, 1 bad request, 2 no codec, 3 picture not read,
 * 4 out of memory, 5 write error.
 */

#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <ldg.h>

/* not in ldg.h: the library loader that ldg_open() uses without a manager */
LDG *ldg_load(int apid, const char *path);
int ldg_unload(LDG *ldg);

/* zView's codec interface (plugins/common/zview.h), with the same layout */
typedef struct { unsigned char red, green, blue; } COLOR_MAP;

typedef struct img_info {
    unsigned short width, height, components, planes;
    unsigned long colors;
    short orientation;
    unsigned short page, delay, num_comments, max_comments_length;
    short indexed_color, memory_alloc;
    COLOR_MAP palette[256];
    unsigned long background_color;
    short thumbnail;
    unsigned short page_wanted;
    signed char info[40];
    signed char compression[5];
    unsigned short real_width, real_height;
    void *_priv_ptr, *_priv_ptr_more, *__priv_ptr_more;
    long _priv_var, _priv_var_more;
} IMG_INFO;

#define DOWN_TO_UP 1

typedef void (*INIT_FN)(void);
typedef int (*RINIT_FN)(const char *name, IMG_INFO *info);
typedef int (*READ_FN)(IMG_INFO *info, unsigned char *buf);
typedef void (*QUIT_FN)(IMG_INFO *info);

#define E_OK     0
#define E_REQ    1
#define E_CODEC  2
#define E_READ   3
#define E_MEM    4
#define E_WRITE  5

#define PATHMAX  256

static char pic[PATHMAX], appdir[PATHMAX];
static char ext[4];
static long aspw = 1, asph = 1;         /* the screen's pixel shape */
static LDG *codec;
static RINIT_FN r_init;
static READ_FN r_read;
static QUIT_FN r_quit;

/* ---- request ---- */

static char *get_line(char *p, char *dst, int max)
{
    int n = 0;

    while (*p && *p != '\r' && *p != '\n') {
        if (n < max - 1)
            dst[n++] = *p;
        p++;
    }
    dst[n] = 0;
    while (*p == '\r' || *p == '\n')
        p++;
    return p;
}

static int read_request(const char *req, long *maxw, long *maxh)
{
    char buf[3 * PATHMAX], num[40], *p;
    long fh, n;

    fh = Fopen(req, 0);
    if (fh < 0)
        return 0;
    n = Fread((short)fh, sizeof(buf) - 1, buf);
    Fclose((short)fh);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    p = get_line(buf, pic, PATHMAX);
    p = get_line(p, appdir, PATHMAX);
    get_line(p, num, sizeof(num));
    *maxw = strtol(num, &p, 10);
    *maxh = strtol(p, &p, 10);
    aspw = strtol(p, &p, 10);
    asph = strtol(p, NULL, 10);
    if (aspw <= 0 || asph <= 0 || aspw > 30000 || asph > 30000)
        aspw = asph = 1;
    return pic[0] && *maxw > 0 && *maxh > 0;
}

/* ---- codec search ---- */

/* the function list of a library, searched directly (no manager needed) */
static void *find_fn(LDG *ldg, const char *name)
{
    int i;

    for (i = 0; i < ldg->num; i++)
        if (!strcmp(ldg->list[i].name, name))
            return ldg->list[i].func;
    return NULL;
}

static int has_ext(LDG *ldg)
{
    const char *p = ldg->infos;
    long i;

    if (!p || ldg->user_ext <= 0 || ldg->user_ext > 100)
        return 0;
    for (i = 0; i < ldg->user_ext; i++, p += 3)
        if (!strncmp(p, ext, 3))
            return 1;
    return 0;
}

/* load dir\name and keep it when it reads our extension */
static int try_codec(const char *dir, const char *name)
{
    char path[PATHMAX];
    INIT_FN init;
    LDG *ldg;

    if (strlen(dir) + strlen(name) + 2 >= PATHMAX)
        return 0;
    strcpy(path, dir);
    strcat(path, name);
    ldg = ldg_load(0, path);
    if (!ldg)
        return 0;
    if (has_ext(ldg)) {
        init = (INIT_FN)find_fn(ldg, "plugin_init");
        r_init = (RINIT_FN)find_fn(ldg, "reader_init");
        r_read = (READ_FN)find_fn(ldg, "reader_read");
        r_quit = (QUIT_FN)find_fn(ldg, "reader_quit");
        if (init && r_init && r_read && r_quit) {
            init();
            codec = ldg;
            return 1;
        }
    }
    ldg_unload(ldg);
    return 0;
}

/* dir ends with a backslash; first <EXT>.LDG, then every other codec */
static int search_dir(const char *dir)
{
    char mask[PATHMAX], first[16];
    _DTA dta, *old = Fgetdta();
    long r;

    if (strlen(dir) + 10 >= PATHMAX)
        return 0;
    strcpy(first, ext);
    strcat(first, ".LDG");
    strcpy(mask, dir);
    strcat(mask, first);
    if (Fattrib(mask, 0, 0) >= 0 && try_codec(dir, first))
        return 1;
    strcpy(mask, dir);
    strcat(mask, "*.LDG");
    Fsetdta(&dta);
    for (r = Fsfirst(mask, 0); r == 0; r = Fsnext()) {
        if (!strcmp(dta.dta_name, first))
            continue;
        if (try_codec(dir, dta.dta_name)) {
            Fsetdta(old);
            return 1;
        }
    }
    Fsetdta(old);
    return 0;
}

static void add_sep(char *dir)
{
    int n = strlen(dir);

    if (n && dir[n - 1] != '\\' && n < PATHMAX - 1) {
        dir[n] = '\\';
        dir[n + 1] = 0;
    }
}

/* zView's order: <app>\CODECS, LDG path + CODECS, $LDGPATH + CODECS,
   C:\GEMSYS\LDG\CODECS */
static int find_codec(void)
{
    char dir[PATHMAX];
    LDG_INFOS *cook;
    const char *env;

    if (strlen(appdir) < PATHMAX - 8) {
        strcpy(dir, appdir);
        add_sep(dir);
        strcat(dir, "CODECS\\");
        if (search_dir(dir))
            return 1;
    }
    if (ldg_cookie(LDG_COOKIE, (long *)&cook) && cook
        && strlen(cook->path) < PATHMAX - 8) {
        strcpy(dir, cook->path);
        add_sep(dir);
        strcat(dir, "CODECS\\");
        if (search_dir(dir))
            return 1;
    }
    env = getenv("LDGPATH");
    if (env && *env && strlen(env) < PATHMAX - 8) {
        strcpy(dir, env);
        add_sep(dir);
        strcat(dir, "CODECS\\");
        if (search_dir(dir))
            return 1;
    }
    return search_dir("C:\\GEMSYS\\LDG\\CODECS\\");
}

static void get_ext(void)
{
    int n = strlen(pic), i;

    memset(ext, 0, sizeof(ext));
    if (n >= 3)
        for (i = 0; i < 3; i++) {
            char c = pic[n - 3 + i];
            ext[i] = (c >= 'a' && c <= 'z') ? c - 32 : c;
        }
}

/* ---- decoding and scaling ---- */

static IMG_INFO info;

static int write_all(short fh, long len, const void *p)
{
    return Fwrite(fh, len, (void *)p) == len;
}

static long *xcnt;                     /* source pixels per output pixel */

/* a finished output row: the sums of cnt source rows -> means */
static int flush_row(short fh, const long *sum, long cnt, long ow, long ch,
                     unsigned char *orow)
{
    long x, i, k, n;

    for (x = 0, i = 0; x < ow; x++) {
        n = xcnt[x] * cnt;
        for (k = 0; k < ch; k++, i++)
            orow[i] = (unsigned char)(n ? (sum[i] + n / 2) / n : 255);
    }
    return write_all(fh, ow * ch, orow);
}

static int decode(const char *out, long maxw, long maxh)
{
    long w = info.width, h = info.height, ow, oh, ch, rowlen;
    long *sum, cnt, y, x, r, oy, cur_oy;
    unsigned char *buf, *orow, *px, hdr[16];
    unsigned short *xmap;
    int same;
    int mono = (info.planes == 1 && info.components == 1);
    int indexed = info.indexed_color && !mono;
    int comps = info.components ? info.components : 1;
    short fh;
    int ok = E_OK;

    if (w <= 0 || h <= 0)
        return E_READ;
    /* the screen's pixel shape (only ever smaller), then fit into
       maxw x maxh; never larger than the picture */
    ow = w;
    oh = h;
    if (aspw > asph)
        ow = (w * asph + aspw / 2) / aspw;
    else if (asph > aspw)
        oh = (h * aspw + asph / 2) / asph;
    if (ow > maxw) {
        oh = (oh * maxw + ow / 2) / ow;
        ow = maxw;
    }
    if (oh > maxh) {
        ow = (ow * maxh + oh / 2) / oh;
        oh = maxh;
    }
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    ch = (mono || (!indexed && comps < 3)) ? 1 : 3;
    rowlen = ow * ch;

    /* generous row buffer: some codecs write past the width */
    same = ow == w && oh == h;
    buf = malloc((w + 64) * (comps < 3 ? 3 : comps) + 64);
    px = malloc(w * ch);
    xmap = malloc(w * sizeof(short));
    xcnt = malloc(ow * sizeof(long));
    sum = malloc(rowlen * sizeof(long));
    orow = malloc(rowlen);
    if (!buf || !px || !xmap || !xcnt || !sum || !orow)
        return E_MEM;
    memset(xcnt, 0, ow * sizeof(long));
    for (x = 0; x < w; x++) {
        xmap[x] = (unsigned short)(x * ow / w);
        xcnt[xmap[x]]++;
    }

    fh = (short)Fcreate(out, 0);
    if (fh < 0)
        return E_WRITE;
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "TVIM", 4);
    hdr[4] = ow >> 8; hdr[5] = ow;
    hdr[6] = oh >> 8; hdr[7] = oh;
    hdr[8] = info.orientation == DOWN_TO_UP;
    hdr[9] = ch;
    hdr[10] = w >> 8; hdr[11] = w;
    hdr[12] = h >> 8; hdr[13] = h;
    /* the header is written last, so a crash leaves no valid file */
    if (!write_all(fh, 16, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0")) {
        Fclose(fh);
        return E_WRITE;
    }

    memset(sum, 0, rowlen * sizeof(long));
    cnt = 0;
    cur_oy = -1;
    info.page_wanted = 0;
    for (r = 0; r < h; r++) {
        unsigned char *s = buf, *q = px;

        y = info.orientation == DOWN_TO_UP ? h - 1 - r : r;
        oy = same ? y : y * oh / h;
        if (oy != cur_oy && cur_oy >= 0 && !same) {
            if (!flush_row(fh, sum, cnt, ow, ch, orow)) {
                ok = E_WRITE;
                break;
            }
            memset(sum, 0, rowlen * sizeof(long));
            cnt = 0;
        }
        cur_oy = oy;
        if (!r_read(&info, buf)) {
            ok = E_READ;
            break;
        }
        /* the codec's row -> grey or RGB bytes */
        if (mono)
            for (x = 0; x < w; x++)
                *q++ = (*s++ & 1) ? 0 : 255;
        else if (indexed)
            for (x = 0; x < w; x++) {
                COLOR_MAP *c = &info.palette[*s++];
                q[0] = c->red; q[1] = c->green; q[2] = c->blue;
                q += 3;
            }
        else if (ch == 1)
            for (x = 0; x < w; x++, s += comps)
                *q++ = s[0];
        else
            for (x = 0; x < w; x++, s += comps) {
                q[0] = s[0]; q[1] = s[1]; q[2] = s[2];
                q += 3;
            }
        if (same) {
            if (!write_all(fh, rowlen, px)) {
                ok = E_WRITE;
                break;
            }
            continue;
        }
        /* scaled down: the mean of the pixels of each output pixel */
        cnt++;
        q = px;
        if (ch == 1)
            for (x = 0; x < w; x++)
                sum[xmap[x]] += *q++;
        else
            for (x = 0; x < w; x++, q += 3) {
                long *d = sum + xmap[x] * 3;
                d[0] += q[0]; d[1] += q[1]; d[2] += q[2];
            }
    }
    if (ok == E_OK && cur_oy >= 0 && !same)
        if (!flush_row(fh, sum, cnt, ow, ch, orow))
            ok = E_WRITE;
    if (ok == E_OK)
        if (Fseek(0, fh, 0) < 0 || !write_all(fh, 16, hdr))
            ok = E_WRITE;
    Fclose(fh);
    if (ok != E_OK)
        Fdelete(out);
    return ok;
}

int main(int argc, char **argv)
{
    long maxw, maxh;
    int ret;

    if (argc < 2 || !read_request(argv[1], &maxw, &maxh))
        return E_REQ;
    Fdelete(argv[1]);
    get_ext();
    if (!find_codec())
        return E_CODEC;

    memset(&info, 0, sizeof(info));
    info.background_color = 0xFFFFFFUL;
    info.thumbnail = 0;
    if (!r_init(pic, &info)) {
        ldg_unload(codec);
        return E_READ;
    }
    ret = decode(argv[1], maxw, maxh);
    r_quit(&info);
    ldg_unload(codec);
    return ret;
}
