/*
 * a7r4_fbprobe.c — temporary bring-up probe to locate the A7R4 display
 * framebuffer physical memory (for pb_focus reticle stamping).
 *
 * 1) dumps /proc/cmdline, /proc/iomem and non-.so lines of /proc/self/maps
 * 2) read-only /dev/mem mmap probe at the A7R3 legacy framebuffer pages
 * 3) hooks libObj.so ioctl GOT and dumps the first GPU submit/wait ioctl args
 *    (0xc0048211 / 0xc0048212 / 0xc004820d), collecting 0x100-aligned 0x1..0x5
 *    billion address candidates into a small ring for the worker tick to log.
 */
#include "a7r4_fbprobe.h"
#include "a7r3_sys.h"

#define LIBOBJ_IOCTL_GOT 0x013b35d0UL
#define FBPRB_MAX_LINES 24u

typedef int (*ioctl_fn_t)(int, unsigned long, unsigned long);

static volatile unsigned long *g_ioctl_slot;
static ioctl_fn_t g_orig_ioctl;
static volatile unsigned g_installed;

static volatile unsigned g_cnt_11, g_cnt_12, g_cnt_0d, g_cnt_0e, g_cnt_others;
static volatile unsigned g_dump_cnt;

#define PA_RING 48u
static volatile unsigned long g_pa_ring[PA_RING];
static volatile unsigned g_pa_n;

static char g_pbuf[16384];
static char g_line[320];

static void append_str(char *b, int *n, int max, const char *s)
{
    while (*s && *n < max - 1)
        b[(*n)++] = *s++;
    b[*n] = 0;
}

static void append_hex(char *b, int *n, int max, unsigned long v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    if (*n < max - 3) {
        b[(*n)++] = '0';
        b[(*n)++] = 'x';
    }
    for (i = 28; i >= 0; i -= 4) {
        if (*n < max - 1)
            b[(*n)++] = hx[(v >> i) & 0xfu];
    }
    b[*n] = 0;
}

static int str_contains(const char *s, const char *needle)
{
    int i, j;
    for (i = 0; s[i]; i++) {
        for (j = 0; needle[j] && s[i + j] == needle[j]; j++)
            ;
        if (!needle[j])
            return 1;
    }
    return 0;
}

static int read_file(const char *path, char *buf, int max)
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

static void log_line(const char *tag, const char *s, unsigned len)
{
    int n = 0;
    unsigned i;
    append_str(g_line, &n, (int)sizeof(g_line), tag);
    for (i = 0; i < len && s[i] && s[i] != '\n' && s[i] != '\r' && n < (int)sizeof(g_line) - 2; i++)
        g_line[n++] = s[i];
    g_line[n++] = '\n';
    g_line[n] = 0;
    a7r3_log_str(g_line);
}

static void log_words(const char *tag, const unsigned long *w, unsigned cnt)
{
    char b[260];
    int n = 0;
    unsigned i;
    append_str(b, &n, (int)sizeof(b), tag);
    for (i = 0; i < cnt; i++) {
        if (i)
            append_str(b, &n, (int)sizeof(b), " ");
        append_hex(b, &n, (int)sizeof(b), w[i]);
    }
    append_str(b, &n, (int)sizeof(b), "\n");
    a7r3_log_str(b);
}

static void record_pa(unsigned long v)
{
    unsigned i, n;
    if (v < 0x10000000UL || v >= 0x50000000UL || (v & 0xffUL) != 0UL)
        return;
    n = g_pa_n;
    if (n > PA_RING)
        n = PA_RING;
    for (i = 0u; i < n; i++) {
        if (g_pa_ring[i] == v)
            return;
    }
    if (g_pa_n < PA_RING)
        g_pa_ring[g_pa_n++] = v;
}

static void dump_buf_follow(unsigned long ptr, unsigned idx)
{
    unsigned long w[8];
    unsigned i;
    if (ptr <= 0x1000UL || (ptr & 3UL) != 0UL)
        return;
    if (!a7r3_pm_readable((const void *)ptr, 32u))
        return;
    for (i = 0u; i < 8u; i++)
        w[i] = ((const volatile unsigned long *)ptr)[i];
    if (idx == 0u)
        log_words("FBP0 ", w, 8u);
    else if (idx == 1u)
        log_words("FBP1 ", w, 8u);
    else if (idx == 2u)
        log_words("FBP2 ", w, 8u);
    else
        log_words("FBP3 ", w, 8u);
    for (i = 0u; i < 8u; i++)
        record_pa(w[i]);
}

static void dump_gpu_ioctl(unsigned long req, unsigned long arg)
{
    unsigned long w[6];
    unsigned i;
    char b[200];
    int k = 0;

    if (g_dump_cnt == 0u)
        a7r3_log_str("FBIO_START\n");
    append_str(b, &k, (int)sizeof(b), "FBIO q=");
    append_hex(b, &k, (int)sizeof(b), req);
    append_str(b, &k, (int)sizeof(b), " arg=");
    append_hex(b, &k, (int)sizeof(b), arg);
    append_str(b, &k, (int)sizeof(b), "\n");
    a7r3_log_str(b);
    if (arg <= 0x1000UL || !a7r3_pm_readable((const void *)arg, 24u))
        return;
    for (i = 0u; i < 6u; i++)
        w[i] = ((const volatile unsigned long *)arg)[i];
    log_words("FBARG ", w, 6u);
    for (i = 0u; i < 4u; i++) {
        record_pa(w[i]);
        dump_buf_follow(w[i], i);
    }
}

__attribute__((noinline))
static int fbprobe_ioctl_hook(int fd, unsigned long req, unsigned long arg)
{
    if ((req >> 8) == 0x00c00482UL) {
        unsigned lo = (unsigned)(req & 0xffUL);
        if (lo == 0x11u) {
            if (g_cnt_11 == 0u || g_cnt_11 < 3u) {
                if (g_dump_cnt < 16u) { g_dump_cnt++; dump_gpu_ioctl(req, arg); }
            }
            g_cnt_11++;
        } else if (lo == 0x12u) {
            if (g_cnt_12 == 0u || g_cnt_12 < 3u) {
                if (g_dump_cnt < 16u) { g_dump_cnt++; dump_gpu_ioctl(req, arg); }
            }
            g_cnt_12++;
        } else if (lo == 0x0du) {
            if (g_cnt_0d == 0u) {
                if (g_dump_cnt < 16u) { g_dump_cnt++; dump_gpu_ioctl(req, arg); }
            }
            g_cnt_0d++;
        } else if (lo == 0x0eu) {
            if (g_cnt_0e == 0u) {
                if (g_dump_cnt < 16u) { g_dump_cnt++; dump_gpu_ioctl(req, arg); }
            }
            g_cnt_0e++;
        } else {
            g_cnt_others++;
        }
    }
    return g_orig_ioctl(fd, req, arg);
}

static void probe_devmem(void)
{
    static const unsigned long pas[4] = {
        0x202e0000UL, 0x23a80000UL, 0x23b16000UL, 0x23b00000UL
    };
    int fd, i;

    fd = a7r3_open("/dev/mem", A7R3_O_RDWR_SYNC, 0);
    a7r3_log_hex("FBMEM_FD=", (unsigned long)(long)fd);
    if (fd < 0)
        return;
    for (i = 0; i < 4; i++) {
        void *m = a7r3_mmap2(NULL, 0x1000u, A7R3_PROT_READ, A7R3_MAP_SHARED, fd, pas[i] >> 12);
        /* MAP_FAILED = -1 */
        if ((long)m == -1 || (unsigned long)m >= 0xfffff000UL) {
            a7r3_log_hex("FBMEM_MAP_FAIL=", pas[i]);
            continue;
        }
        {
            unsigned long w[4];
            int k;
            for (k = 0; k < 4; k++)
                w[k] = ((const volatile unsigned long *)m)[k];
            a7r3_log_hex("FBMEM_MAP_OK=", pas[i]);
            log_words("FBMEM_W ", w, 4u);
        }
        a7r3_munmap(m, 0x1000u);
    }
    a7r3_close(fd);
}

static unsigned long parse_hex_n(const char *s, int n)
{
    unsigned long v = 0;
    int i;
    for (i = 0; i < n; i++) {
        char c = s[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else return 0xffffffffUL;
        v = (v << 4) | d;
    }
    return v;
}

/* find a writable mapping whose path contains needle; returns count */
static int find_map_range(const char *needle, unsigned long *out_lo, unsigned long *out_hi)
{
    int n = read_file("/proc/self/maps", g_pbuf, (int)sizeof(g_pbuf));
    int pos = 0, found = 0;
    if (n <= 0)
        return 0;
    while (pos < n) {
        int e = pos;
        while (e < n && g_pbuf[e] != '\n')
            e++;
        if (e > pos) {
            int len = e - pos;
            int k = 0;
            char tmp[200];
            while (k < len && k < 198) { tmp[k] = g_pbuf[pos + k]; k++; }
            tmp[k] = 0;
            if (str_contains(tmp, needle)) {
                unsigned long lo = parse_hex_n(tmp, 8);
                unsigned long hi = 0;
                char *dash = 0;
                int j;
                for (j = 0; j < k; j++) if (tmp[j] == '-') { dash = tmp + j + 1; break; }
                if (dash) hi = parse_hex_n(dash, 8);
                if (lo != 0xffffffffUL && hi > lo) {
                    a7r3_log_str("UIPC_MAP ");
                    a7r3_log_str(tmp);
                    a7r3_log_str("\n");
                    out_lo[found] = lo;
                    out_hi[found] = hi;
                    found++;
                    if (found >= 4)
                        break;
                }
            }
        }
        pos = e + 1;
    }
    return found;
}

#define UIPC_MAX_HITS 48
static void scan_uipc(void)
{
    unsigned long lo[4], hi[4];
    int cnt = find_map_range("/dev/uipc", lo, hi);
    int m, i;
    static unsigned long hits[UIPC_MAX_HITS];
    static unsigned long hoff[UIPC_MAX_HITS];
    static unsigned short hcnt[UIPC_MAX_HITS];
    int nh = 0;

    for (m = 0; m < cnt; m++) {
        unsigned long a = (lo[m] + 3UL) & ~3UL;
        unsigned long bytes = hi[m] - a;
        volatile unsigned long *p;
        if (bytes > 0x200000UL)
            bytes = 0x200000UL;
        p = (volatile unsigned long *)a;
        a7r3_log_hex("UIPC_SCAN lo=", lo[m]);
        a7r3_log_hex("UIPC_SCAN hi=", hi[m]);
        for (i = 0; (unsigned long)i < bytes / 4UL; i++) {
            unsigned long v = p[i];
            if (v >= 0x10000000UL && v < 0xa0000000UL && (v & 0xffUL) == 0UL) {
                int j;
                for (j = 0; j < nh; j++) {
                    if (hits[j] == v) { if (hcnt[j] < 0xffffu) hcnt[j]++; break; }
                }
                if (j == nh && nh < UIPC_MAX_HITS) {
                    hits[nh] = v;
                    hoff[nh] = (a + (unsigned long)i * 4UL) & 0xfffffUL;
                    hcnt[nh] = 1u;
                    nh++;
                }
            }
        }
    }
    a7r3_log_hex("UIPC_NHITS=", (unsigned long)nh);
    for (i = 0; i < nh; i++) {
        char b[200];
        int k = 0;
        append_str(b, &k, (int)sizeof(b), "UIPC_PA=");
        append_hex(b, &k, (int)sizeof(b), hits[i]);
        append_str(b, &k, (int)sizeof(b), " n=");
        append_hex(b, &k, (int)sizeof(b), (unsigned long)hcnt[i]);
        append_str(b, &k, (int)sizeof(b), " off=");
        append_hex(b, &k, (int)sizeof(b), hoff[i]);
        append_str(b, &k, (int)sizeof(b), "\n");
        a7r3_log_str(b);
    }
}

static void dump_proc(const char *path)
{
    int n, pos = 0;
    unsigned cnt = 0u;
    n = read_file(path, g_pbuf, (int)sizeof(g_pbuf));
    if (n <= 0) {
        a7r3_log_str("UDM_ERR ");
        a7r3_log_str(path);
        a7r3_log_hex(" n=", (unsigned long)(long)n);
        return;
    }
    while (pos < n && cnt < 260u) {
        int e = pos;
        while (e < n && g_pbuf[e] != '\n')
            e++;
        if (e > pos) {
            log_line("UDM ", g_pbuf + pos, (unsigned)(e - pos));
            cnt++;
        }
        pos = e + 1;
    }
}

static void probe_files(void)
{
    static const char *const devs[] = {
        "/dev/fb0", "/dev/fb", "/dev/graphics/fb0", "/dev/sugilite", "/dev/grm"
    };
    int i, n;
    unsigned count = 0u;

    n = read_file("/proc/cmdline", g_pbuf, (int)sizeof(g_pbuf));
    if (n > 0)
        log_line("FBCMD ", g_pbuf, (unsigned)n);
    else
        a7r3_log_hex("FBCMD_N=", (unsigned long)(long)n);

    n = read_file("/proc/iomem", g_pbuf, (int)sizeof(g_pbuf));
    if (n > 0) {
        int pos = 0;
        while (pos < n && count < 120u) {
            int e = pos;
            while (e < n && g_pbuf[e] != '\n')
                e++;
            if (e > pos) {
                log_line("FBIOMM ", g_pbuf + pos, (unsigned)(e - pos));
                count++;
            }
            pos = e + 1;
        }
    } else {
        a7r3_log_hex("FBIOMM_N=", (unsigned long)(long)n);
    }
    count = 0u;

    n = read_file("/proc/self/maps", g_pbuf, (int)sizeof(g_pbuf));
    if (n > 0) {
        int pos = 0;
        while (pos < n && count < FBPRB_MAX_LINES) {
            int e = pos;
            while (e < n && g_pbuf[e] != '\n')
                e++;
            if (e > pos) {
                int len = e - pos;
                char tmp[200];
                int k = 0;
                while (k < len && k < 198) {
                    tmp[k] = g_pbuf[pos + k];
                    k++;
                }
                tmp[k] = 0;
                if (!str_contains(tmp, ".so") && !str_contains(tmp, "[stack]") &&
                    !str_contains(tmp, "[vdso]")) {
                    log_line("FBMAP ", tmp, (unsigned)k);
                    count++;
                }
            }
            pos = e + 1;
        }
    } else {
        a7r3_log_hex("FBMAP_N=", (unsigned long)(long)n);
    }

    for (i = 0; i < 5; i++) {
        int fd = a7r3_open(devs[i], A7R3_O_RDONLY, 0);
        a7r3_log_str("FBDEV ");
        a7r3_log_str(devs[i]);
        a7r3_log_hex(" fd=", (unsigned long)(long)fd);
        if (fd >= 0)
            a7r3_close(fd);
    }

    a7r3_log_str("UDM_BEGIN\n");
    dump_proc("/proc/udm/dmm_info");
    dump_proc("/proc/udm/dmm_reserve");
    dump_proc("/proc/udm/dmm_units");
    dump_proc("/proc/udm/dmm_extents");
    a7r3_log_str("UDM_END\n");
    scan_uipc();
}

void a7r4_fbprobe_install(void)
{
    unsigned long obj_base, libc_lo, orig;
    volatile unsigned long *slot;

    if (g_installed)
        return;
    g_installed = 1u;
    a7r3_log_str("FBPRB_START\n");

    probe_files();
    probe_devmem();

    obj_base = a7r3_mod_base("/libObj.so");
    libc_lo = a7r3_mod_base("/libc-2.11.2.so");
    a7r3_log_hex("FBLIB_OBJ=", obj_base);
    a7r3_log_hex("FBLIB_LIBC=", libc_lo);
    if (!obj_base || !libc_lo) {
        a7r3_log_str("FBPRB_NO_BASE\n");
        return;
    }
    slot = (volatile unsigned long *)(obj_base + LIBOBJ_IOCTL_GOT);
    if (!a7r3_pm_writable((const void *)slot, 4u)) {
        a7r3_log_str("FBPRB_GOT_NOT_WRITABLE\n");
        return;
    }
    orig = *slot;
    a7r3_log_hex("FBPRB_IOCTL_ORIG=", orig);
    if (orig < libc_lo || orig > libc_lo + 0x200000UL) {
        a7r3_log_str("FBPRB_IOCTL_ORIG_NOT_LIBC\n");
        return;
    }
    g_orig_ioctl = (ioctl_fn_t)(uintptr_t)orig;
    a7r3_dsb();
    *slot = (unsigned long)(uintptr_t)&fbprobe_ioctl_hook;
    a7r3_dsb();
    g_ioctl_slot = slot;
    a7r3_log_hex("FBPRB_HOOK=", (unsigned long)(uintptr_t)slot);
}

void a7r4_fbprobe_tick(void)
{
    static unsigned l11, l12, l0d, l0e, lo;
    static unsigned lpa;
    unsigned i;

    if (!g_installed)
        return;
    if (g_cnt_11 != l11) { l11 = g_cnt_11; a7r3_log_hex("FBCNT11=", l11); }
    if (g_cnt_12 != l12) { l12 = g_cnt_12; a7r3_log_hex("FBCNT12=", l12); }
    if (g_cnt_0d != l0d) { l0d = g_cnt_0d; a7r3_log_hex("FBCNT0D=", l0d); }
    if (g_cnt_0e != l0e) { l0e = g_cnt_0e; a7r3_log_hex("FBCNT0E=", l0e); }
    if (g_cnt_others != lo) { lo = g_cnt_others; a7r3_log_hex("FBCNTOT=", lo); }
    for (i = lpa; i < g_pa_n && i < PA_RING; i++)
        a7r3_log_hex("FBPA=", g_pa_ring[i]);
    lpa = g_pa_n;
}

void a7r4_fbprobe_remove(void)
{
    if (!g_installed)
        return;
    if (g_ioctl_slot && g_orig_ioctl) {
        *g_ioctl_slot = (unsigned long)(uintptr_t)g_orig_ioctl;
        a7r3_dsb();
        g_ioctl_slot = NULL;
    }
    g_installed = 0u;
    a7r3_log_str("FBPRB_REMOVED\n");
}