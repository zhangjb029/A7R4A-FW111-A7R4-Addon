/*
 * a7r4_fb.c — A7R4 (FW 1.20) display surface manager + playback AF reticle.
 *
 * v2 (crash isolation): only the two 0x96000-byte linear units (type
 * 0004092e) from /proc/udm/dmm_units are mapped and used as flipA/flipB.
 * The 32MB graphics-arena render-surface scan is DISABLED: a camera reboot
 * happened ~1s after install, when the periodic arena scan was running.
 */
#include "a7r4_fb.h"
#include "a7r3_fb.h"
#include "a7r3_pb_focus.h"
#include "a7r3_sys.h"

#define LIBOBJ_IOCTL_GOT  0x013b35d0UL
#define FB_UNIT_TYPE_FLIP 0x0004092eUL
#define FB_UNIT_SIZE      A7R4_FB_BYTES
#define FB_FALLBACK_FLIP_A 0x22a87000UL
#define FB_FALLBACK_FLIP_B 0x22b1d000UL

#define PB_PX_MAX 640u
#define PB_SUPPRESS_GRACE_MS 300u

typedef int (*ioctl_fn)(int fd, unsigned long req, unsigned long arg);

struct fb_map {
    void *base;
    unsigned long len;
};

static int g_mem_fd = -1;
static int g_fb_ok;
static struct fb_map g_map_a, g_map_b;
static volatile uint16_t *g_flip_va;
static volatile uint16_t *g_flip_vb;

static char g_ubuf[16384];

/* ---- ioctl hook state ---- */
static volatile unsigned long *g_ioctl_got;
static ioctl_fn g_orig_ioctl;

/* ---- reticle state ---- */
struct pb_px {
    uint16_t x;
    uint16_t y;
    uint16_t orig;
    uint16_t drawn;
};
static struct pb_px g_pb_px[PB_PX_MAX];
static volatile unsigned g_pb_px_cnt;
static volatile int g_pb_box_active;
static volatile int g_pb_in_ioctl;
static volatile int g_pb_updating;
static volatile int g_pb_stamp_abort;
static volatile int g_pb_suppress;
static volatile unsigned g_pb_suppress_ms;
static int g_pb_cur_cx = -1;
static int g_pb_cur_cy = -1;
static int g_pb_cur_hw = -1;
static int g_pb_cur_hh = -1;
static int g_pb_cur_style = -1;

/* ------------------------------------------------------------------ */
/* Surface discovery                                                   */
/* ------------------------------------------------------------------ */

static int read_file_small(const char *path, char *buf, int max)
{
    int fd = a7r3_open(path, A7R3_O_RDONLY, 0);
    int n = 0;
    if (fd < 0)
        return -1;
    while (n < max - 1) {
        long r = a7r3_read(fd, buf + n, (size_t)(max - 1 - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    a7r3_close(fd);
    buf[n] = 0;
    return n;
}

static int hex_n(const char *s, int len, unsigned long *out)
{
    unsigned long v = 0;
    int i;
    if (len <= 0 || len > 8)
        return 0;
    for (i = 0; i < len; i++) {
        char c = s[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    *out = v;
    return 1;
}

/* Parse /proc/udm/dmm_units: find the two 0x96000 flip units. */
static unsigned find_units(unsigned long *flips, unsigned max_flips)
{
    int n = read_file_small("/proc/udm/dmm_units", g_ubuf, (int)sizeof(g_ubuf));
    int pos = 0;
    unsigned nf = 0;

    if (n <= 0)
        return 0;
    while (pos < n) {
        int e = pos, i, t = 0;
        int ts[10], tl[10];
        unsigned long addr = 0, size = 0, type = 0;
        while (e < n && g_ubuf[e] != '\n')
            e++;
        i = pos;
        while (i < e && t < 10) {
            int s;
            while (i < e && (g_ubuf[i] == ' ' || g_ubuf[i] == '\t' || g_ubuf[i] == '\r'))
                i++;
            if (i >= e)
                break;
            s = i;
            while (i < e && g_ubuf[i] != ' ' && g_ubuf[i] != '\t' && g_ubuf[i] != '\r')
                i++;
            ts[t] = s;
            tl[t] = i - s;
            t++;
        }
        if (t >= 10 &&
            hex_n(g_ubuf + ts[8], tl[8], &addr) &&
            hex_n(g_ubuf + ts[9], tl[9], &size) &&
            hex_n(g_ubuf + ts[1], tl[1], &type)) {
            if (size == FB_UNIT_SIZE && type == FB_UNIT_TYPE_FLIP && addr != 0UL && nf < max_flips) {
                unsigned k;
                int dup = 0;
                for (k = 0u; k < nf; k++)
                    if (flips[k] == addr) dup = 1;
                if (!dup)
                    flips[nf++] = addr;
            }
        }
        pos = e + 1;
    }
    return nf;
}

static void *map_region(unsigned long pa, unsigned long size, struct fb_map *slot)
{
    unsigned long base = pa & ~0xfffUL;
    unsigned long off = pa - base;
    unsigned long len = (off + size + 0xfffUL) & ~0xfffUL;
    void *m;

    if (g_mem_fd < 0 || !slot || slot->base)
        return NULL;
    m = a7r3_mmap2(NULL, (size_t)len, A7R3_PROT_READ | A7R3_PROT_WRITE,
                   A7R3_MAP_SHARED, g_mem_fd, base >> 12);
    if (!m)
        return NULL;
    slot->base = m;
    slot->len = len;
    return (void *)((char *)m + off);
}

static void unmap_region(struct fb_map *slot)
{
    if (slot && slot->base) {
        a7r3_munmap(slot->base, slot->len);
        slot->base = NULL;
        slot->len = 0u;
    }
}

static inline unsigned lin_off(unsigned x, unsigned y)
{
    return y * A7R4_FB_W + x;
}

int a7r4_fb_init(void)
{
    unsigned long flips[4], t;
    unsigned nf;

    if (g_fb_ok)
        return 0;
    if (g_mem_fd < 0) {
        g_mem_fd = a7r3_open("/dev/mem", A7R3_O_RDWR_SYNC, 0);
        if (g_mem_fd < 0) {
            a7r3_log_hex("A7R4_FB_ERR mem=", (unsigned long)(long)g_mem_fd);
            return -1;
        }
    }
    nf = find_units(flips, 4u);
    a7r3_log_hex("A7R4_FB_UNITS=", (unsigned long)nf);
    if (nf < 2u) {
        flips[0] = FB_FALLBACK_FLIP_A;
        flips[1] = FB_FALLBACK_FLIP_B;
    }
    if (flips[0] > flips[1]) {
        t = flips[0];
        flips[0] = flips[1];
        flips[1] = t;
    }
    a7r3_log_hex("A7R4_FB_FLIPA=", flips[0]);
    a7r3_log_hex("A7R4_FB_FLIPB=", flips[1]);

    g_flip_va = (volatile uint16_t *)map_region(flips[0], FB_UNIT_SIZE, &g_map_a);
    g_flip_vb = (volatile uint16_t *)map_region(flips[1], FB_UNIT_SIZE, &g_map_b);
    if (!g_flip_va || !g_flip_vb) {
        a7r3_log_str("A7R4_FB_ERR map_flip\n");
        unmap_region(&g_map_a);
        unmap_region(&g_map_b);
        g_flip_va = g_flip_vb = NULL;
        return -2;
    }
    g_fb_ok = 1;
    a7r3_dsb();
    a7r3_log_str("A7R4_FB_READY\n");
    return 0;
}

int a7r4_fb_ready(void)
{
    return g_fb_ok;
}

void a7r4_fb_close(void)
{
    g_pb_box_active = 0;
    g_pb_px_cnt = 0u;
    unmap_region(&g_map_a);
    unmap_region(&g_map_b);
    g_flip_va = NULL;
    g_flip_vb = NULL;
    if (g_mem_fd >= 0) {
        a7r3_close(g_mem_fd);
        g_mem_fd = -1;
    }
    g_fb_ok = 0;
}

/* ------------------------------------------------------------------ */
/* Reticle drawing (flipA + flipB only)                                */
/* ------------------------------------------------------------------ */

static void pb_set_px(int x, int y, uint16_t color)
{
    unsigned i, n = g_pb_px_cnt;
    if (x < 0 || x >= (int)A7R4_FB_W || y < 0 || y >= (int)A7R4_FB_H)
        return;
    for (i = 0u; i < n; i++) {
        if ((int)g_pb_px[i].x == x && (int)g_pb_px[i].y == y) {
            g_pb_px[i].drawn = color;
            return;
        }
    }
    if (n < PB_PX_MAX) {
        g_pb_px[n].x = (uint16_t)x;
        g_pb_px[n].y = (uint16_t)y;
        g_pb_px[n].orig = 0u;
        g_pb_px[n].drawn = color;
        g_pb_px_cnt = n + 1u;
    }
}

static void pb_fill_rect_list(int x0, int y0, int w, int h, uint16_t color)
{
    int dx, dy;
    for (dy = 0; dy < h; dy++)
        for (dx = 0; dx < w; dx++)
            pb_set_px(x0 + dx, y0 + dy, color);
}

static void pb_build_reticle(int cx, int cy, int hw, int hh, int style)
{
    uint16_t col_fg = A7R4_RGBA4444(2, 15, 4, 15);
    uint16_t col_bg = A7R4_RGBA4444(0, 0, 0, 14);
    int x0 = cx - hw, y0 = cy - hh;
    int x1 = cx + hw, y1 = cy + hh;
    int arm = 9;
    int t = 2;

    if (arm > hw)
        arm = hw;
    if (arm > hh)
        arm = hh;
    g_pb_px_cnt = 0u;

    if (style == 1) {
        int w = 2 * hw + 1;
        int h = 2 * hh + 1;
        pb_fill_rect_list(x0 - 1, y0 - 1, w + 2, t + 2, col_bg);
        pb_fill_rect_list(x0 - 1, y1 - 2, w + 2, t + 2, col_bg);
        pb_fill_rect_list(x0 - 1, y0 - 1, t + 2, h + 2, col_bg);
        pb_fill_rect_list(x1 - 2, y0 - 1, t + 2, h + 2, col_bg);

        pb_fill_rect_list(x0, y0, w, t, col_fg);
        pb_fill_rect_list(x0, y1 - 1, w, t, col_fg);
        pb_fill_rect_list(x0, y0, t, h, col_fg);
        pb_fill_rect_list(x1 - 1, y0, t, h, col_fg);
        return;
    }

    pb_fill_rect_list(x0 - 1, y0 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y0 - 1, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(x1 - arm, y0 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x1 - 1, y0 - 1, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y1 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x0 - 1, y1 - arm, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(x1 - arm, y1 - 1, arm + 2, t + 2, col_bg);
    pb_fill_rect_list(x1 - 1, y1 - arm, t + 2, arm + 2, col_bg);
    pb_fill_rect_list(cx - 2, cy - 2, 4, 4, col_bg);

    pb_fill_rect_list(x0, y0, arm, t, col_fg);
    pb_fill_rect_list(x0, y0, t, arm, col_fg);
    pb_fill_rect_list(x1 - arm + 1, y0, arm, t, col_fg);
    pb_fill_rect_list(x1 - 1, y0, t, arm, col_fg);
    pb_fill_rect_list(x0, y1 - 1, arm, t, col_fg);
    pb_fill_rect_list(x0, y1 - arm + 1, t, arm, col_fg);
    pb_fill_rect_list(x1 - arm + 1, y1 - 1, arm, t, col_fg);
    pb_fill_rect_list(x1 - 1, y1 - arm + 1, t, arm, col_fg);
    pb_fill_rect_list(cx - 1, cy - 1, 2, 2, col_fg);
}

static void pb_stamp_pixels(int refresh_orig)
{
    unsigned i, n = g_pb_px_cnt;
    if (!g_fb_ok || !n)
        return;
    for (i = 0u; i < n; i++) {
        unsigned x, y, off;
        uint16_t cur, curb, drawn;
        if ((i & 63u) == 0u && g_pb_stamp_abort) {
            a7r3_dsb();
            return;
        }
        x = g_pb_px[i].x;
        y = g_pb_px[i].y;
        off = lin_off(x, y);
        cur = g_flip_va[off];
        curb = g_flip_vb[off];
        drawn = g_pb_px[i].drawn;
        if (refresh_orig) {
            if (curb != drawn)
                g_pb_px[i].orig = curb;
            else if (cur != drawn)
                g_pb_px[i].orig = cur;
        }
        g_flip_va[off] = drawn;
        g_flip_vb[off] = drawn;
    }
    a7r3_dsb();
}

static int pb_px_nibble_close(uint16_t a, uint16_t b, int tol)
{
    unsigned shift;
    for (shift = 0u; shift < 16u; shift += 4u) {
        int d = (int)((a >> shift) & 0x0fu) - (int)((b >> shift) & 0x0fu);
        if (d < 0)
            d = -d;
        if (d > tol)
            return 0;
    }
    return 1;
}

static int pb_box_sample_state(void)
{
    unsigned n = g_pb_px_cnt;
    unsigned off0, off1;
    uint16_t d0, d1, o0, o1;
    int intact = 1, overlay = 0, restored = 0;
    int buf;

    if (!g_fb_ok || !g_pb_box_active || n == 0u)
        return 0;
    off0 = (unsigned)g_pb_px[0].y * A7R4_FB_W + (unsigned)g_pb_px[0].x;
    off1 = (unsigned)g_pb_px[n - 1u].y * A7R4_FB_W + (unsigned)g_pb_px[n - 1u].x;
    d0 = g_pb_px[0].drawn;
    d1 = g_pb_px[n - 1u].drawn;
    o0 = g_pb_px[0].orig;
    o1 = g_pb_px[n - 1u].orig;

    for (buf = 0; buf < 2; buf++) {
        uint16_t c0, c1;
        if (buf == 0) {
            c0 = g_flip_va[off0];
            c1 = g_flip_va[off1];
        } else {
            c0 = g_flip_vb[off0];
            c1 = g_flip_vb[off1];
        }
        if (c0 == d0 && c1 == d1)
            continue;
        intact = 0;
        if (pb_px_nibble_close(c0, o0, 1) && pb_px_nibble_close(c1, o1, 1)) {
            restored = 1;
            continue;
        }
        overlay = 1;
    }
    if (intact)
        return 1;
    if (overlay)
        return 3;
    if (restored)
        return 2;
    return 3;
}

static int pb_suppress_hold(int st)
{
    if (!g_pb_suppress)
        return 0;
    if ((unsigned)(a7r3_now_ms() - g_pb_suppress_ms) < PB_SUPPRESS_GRACE_MS)
        return 1;
    if (st == 1 || st == 2) {
        g_pb_suppress = 0;
        a7r3_dsb();
        return 0;
    }
    return 1;
}

void a7r4_fb_pb_box_suppress(void)
{
    if (!g_fb_ok || !g_pb_box_active)
        return;
    g_pb_suppress = 1;
    g_pb_suppress_ms = a7r3_now_ms();
    a7r3_dsb();
}

int a7r4_fb_pb_box_is_suppressed(void)
{
    return g_pb_suppress;
}

int a7r4_fb_pb_box_is_active(void)
{
    return g_pb_box_active;
}

void a7r4_fb_pb_box_native_draw(void)
{
    int st;

    if (!g_fb_ok || !g_pb_box_active || g_pb_updating)
        return;
    st = pb_box_sample_state();
    if (pb_suppress_hold(st))
        return;
    if (st == 2 || st == 3)
        pb_stamp_pixels(1);
    else if (st == 1)
        pb_stamp_pixels(0);
    a7r3_dsb();
}

void a7r4_fb_pb_box_hide(void)
{
    unsigned i, n;
    int spin, pass;

    if (!g_pb_box_active && g_pb_px_cnt == 0u)
        return;
    g_pb_suppress = 0;
    g_pb_stamp_abort = 1;
    g_pb_updating = 1;
    g_pb_box_active = 0;
    a7r3_dsb();
    for (spin = 0; spin < 500 && g_pb_in_ioctl; spin++)
        a7r3_nanosleep_ms(1u);

    n = g_pb_px_cnt;
    if (g_fb_ok && n) {
        for (pass = 0; pass < 3; pass++) {
            int dirty = 0;
            for (i = 0u; i < n; i++) {
                unsigned x = g_pb_px[i].x;
                unsigned y = g_pb_px[i].y;
                unsigned off = lin_off(x, y);
                uint16_t drawn = g_pb_px[i].drawn;
                uint16_t orig = g_pb_px[i].orig;
                if (g_flip_va[off] == drawn) { g_flip_va[off] = orig; dirty = 1; }
                if (g_flip_vb[off] == drawn) { g_flip_vb[off] = orig; dirty = 1; }
            }
            a7r3_dsb();
            if (!dirty)
                break;
            a7r3_nanosleep_ms(1u);
        }
        a7r3_nanosleep_ms(2u);
        for (i = 0u; i < n; i++) {
            unsigned x = g_pb_px[i].x;
            unsigned y = g_pb_px[i].y;
            unsigned off = lin_off(x, y);
            uint16_t drawn = g_pb_px[i].drawn;
            uint16_t orig = g_pb_px[i].orig;
            if (g_flip_va[off] == drawn) g_flip_va[off] = orig;
            if (g_flip_vb[off] == drawn) g_flip_vb[off] = orig;
        }
        a7r3_dsb();
    }
    g_pb_px_cnt = 0u;
    g_pb_cur_cx = -1;
    g_pb_cur_cy = -1;
    g_pb_cur_hw = -1;
    g_pb_cur_hh = -1;
    g_pb_cur_style = -1;
    a7r3_dsb();
    g_pb_stamp_abort = 0;
    g_pb_updating = 0;
    a7r3_dsb();
}

void a7r4_fb_pb_box_show(int cx, int cy, int half_w, int half_h, int style)
{
    int spin;

    if (cx < 0)
        cx = 0;
    else if (cx >= (int)A7R4_FB_W)
        cx = (int)A7R4_FB_W - 1;
    if (cy < 0)
        cy = 0;
    else if (cy >= (int)A7R4_FB_H)
        cy = (int)A7R4_FB_H - 1;
    if (half_w < 4)
        half_w = 4;
    if (half_h < 4)
        half_h = 4;
    if (!g_fb_ok && a7r4_fb_init() != 0)
        return;

    if (g_pb_suppress &&
        (g_pb_cur_cx != cx || g_pb_cur_cy != cy ||
         g_pb_cur_hw != half_w || g_pb_cur_hh != half_h ||
         g_pb_cur_style != style)) {
        g_pb_suppress = 0;
        a7r3_dsb();
    }

    if (g_pb_box_active &&
        g_pb_cur_cx == cx && g_pb_cur_cy == cy &&
        g_pb_cur_hw == half_w && g_pb_cur_hh == half_h &&
        g_pb_cur_style == style) {
        int st = pb_box_sample_state();
        if (pb_suppress_hold(st))
            return;
        if (st == 1)
            return;
        g_pb_updating = 1;
        a7r3_dsb();
        for (spin = 0; spin < 20 && g_pb_in_ioctl; spin++)
            a7r3_nanosleep_ms(1u);
        pb_stamp_pixels(1);
        g_pb_updating = 0;
        a7r3_dsb();
        return;
    }

    a7r4_fb_pb_box_hide();
    g_pb_updating = 1;
    a7r3_dsb();
    for (spin = 0; spin < 20 && g_pb_in_ioctl; spin++)
        a7r3_nanosleep_ms(1u);
    pb_build_reticle(cx, cy, half_w, half_h, style);
    pb_stamp_pixels(1);
    g_pb_cur_cx = cx;
    g_pb_cur_cy = cy;
    g_pb_cur_hw = half_w;
    g_pb_cur_hh = half_h;
    g_pb_cur_style = style;
    a7r3_dsb();
    g_pb_box_active = 1;
    a7r3_dsb();
    g_pb_updating = 0;
    a7r3_dsb();
}

/* ------------------------------------------------------------------ */
/* GPU ioctl hook                                                      */
/* ------------------------------------------------------------------ */

__attribute__((noinline))
static int fb_ioctl_hook(int fd, unsigned long req, unsigned long arg)
{
    int rc;

    if (!g_fb_ok || !g_pb_box_active || (req & 0xff00u) != 0x8200u)
        return g_orig_ioctl(fd, req, arg);
    rc = g_orig_ioctl(fd, req, arg);
    if (req == 0xc0048211UL || req == 0xc0048212UL) {
        if (g_pb_box_active && !g_pb_updating && a7r3_pb_focus_allow_stamp()) {
            g_pb_in_ioctl = 1;
            a7r3_dsb();
            if (g_pb_box_active && !g_pb_updating && a7r3_pb_focus_allow_stamp())
                a7r4_fb_pb_box_native_draw();
            g_pb_in_ioctl = 0;
            a7r3_dsb();
        }
    }
    return rc;
}

int a7r4_fb_install_ioctl_hook(void)
{
    unsigned long obj_base, libc_lo, orig;
    volatile unsigned long *slot;

    if (g_ioctl_got)
        return 0;
    a7r3_log_str("A7R4_FB_IOCTL_BEGIN\n");
    obj_base = a7r3_mod_base("/libObj.so");
    libc_lo = a7r3_mod_base("/libc-2.11.2.so");
    if (!obj_base || !libc_lo)
        return -1;
    slot = (volatile unsigned long *)(obj_base + LIBOBJ_IOCTL_GOT);
    if (!a7r3_pm_writable((const void *)slot, 4u))
        return -2;
    orig = *slot;
    if (orig < libc_lo || orig > libc_lo + 0x200000UL)
        return -3;
    g_orig_ioctl = (ioctl_fn)(uintptr_t)orig;
    a7r3_dsb();
    *slot = (unsigned long)(uintptr_t)&fb_ioctl_hook;
    a7r3_dsb();
    g_ioctl_got = slot;
    a7r3_log_hex("A7R4_FB_IOCTL_HOOK=", (unsigned long)(uintptr_t)slot);
    return 0;
}

void a7r4_fb_remove_ioctl_hook(void)
{
    a7r4_fb_pb_box_hide();
    if (!g_ioctl_got || !g_orig_ioctl)
        return;
    *g_ioctl_got = (unsigned long)(uintptr_t)g_orig_ioctl;
    a7r3_dsb();
    a7r3_nanosleep_ms(30u);
    g_ioctl_got = NULL;
    a7r3_log_hex("A7R4_FB_IOCTL_RESTORED=", 1UL);
}