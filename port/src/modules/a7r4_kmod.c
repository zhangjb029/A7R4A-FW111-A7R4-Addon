/* Kernel module loader for the A7R4 v1.20 custom LUT (a7r4_fl4.ko).
 * Primary source: FL4.KO embedded in this addon (no SD card needed).
 * Fallback: A7R4EXT\FL4.KO on the SD card; image copied to RAM and init_module(2) called directly
 * (ARM EABI __NR_init_module = 128); nothing is written to /tmp_bt or flash. */
#include "a7r4_kmod.h"
#include "a7r3_sys.h"
#include "a7r3_shutter_sfx.h"
#include "a7r4_fl4_ko_blob.h"

#define KMOD_SD_FL4_PATH    "A7R4EXT\\FL4.KO"
#define KMOD_FL4_NAME       "a7r4_fl4h"
#define KMOD_IMG_CAP        65536u
#define KMOD_PROC_CAP       8192u
#define SYS_INIT_MODULE     128L
#define SYS_SYSLOG          103L

static uint8_t g_kmod_img[KMOD_IMG_CAP] __attribute__((aligned(8)));
static char g_kmod_proc[KMOD_PROC_CAP];
static char g_kmod_klog[32768];

/* Copy lines containing "a7r4_fl4" from the kernel ring buffer into the addon log. */
static void kmod_dump_klog(void)
{
    long r;
    unsigned i, n;
    char line[256];

    r = a7r3_sys3(SYS_SYSLOG, 3L, (long)(uintptr_t)g_kmod_klog, (long)(sizeof(g_kmod_klog) - 1u));
    if (r <= 0) {
        a7r3_log_hex("SDK_KMOD_KLOG_RC=", (unsigned long)(-r));
        return;
    }
    n = (unsigned)r;
    g_kmod_klog[n] = 0;
    i = 0u;
    while (i < n) {
        unsigned e = i, j, ln = 0u;
        int hit = 0;
        while (e < n && g_kmod_klog[e] != '\n')
            e++;
        for (j = i; j + 8u <= e; j++) {
            if (g_kmod_klog[j] == 'a' && g_kmod_klog[j+1] == '7' && g_kmod_klog[j+2] == 'r' &&
                g_kmod_klog[j+3] == '4' && g_kmod_klog[j+4] == '_' && g_kmod_klog[j+5] == 'f' &&
                g_kmod_klog[j+6] == 'l' && g_kmod_klog[j+7] == '4') {
                hit = 1;
                break;
            }
        }
        if (hit) {
            line[ln++] = 'K'; line[ln++] = 'L'; line[ln++] = ':'; line[ln++] = ' ';
            for (j = i; j < e && ln < sizeof(line) - 2u; j++)
                line[ln++] = g_kmod_klog[j];
            line[ln++] = '\n';
            line[ln] = 0;
            a7r3_log_str(line);
        }
        i = (e < n) ? e + 1u : n;
    }
}

void a7r4_kmod_klog_clear(void)
{
    (void)a7r3_sys3(SYS_SYSLOG, 5L, 0L, 0L);   /* SYSLOG_ACTION_CLEAR */
}

void a7r4_kmod_dump_klog(void)
{
    kmod_dump_klog();
}

static unsigned kmod_str_len(const char *s)
{
    unsigned n = 0u;
    while (s[n])
        n++;
    return n;
}

/* True when /proc/modules has a line that starts with "<name> ". */
static int kmod_proc_has(const char *name)
{
    unsigned n = 0u;
    unsigned nl = kmod_str_len(name);
    int fd;
    unsigned i;

    fd = a7r3_open("/proc/modules", A7R3_O_RDONLY, 0);
    if (fd < 0)
        return 0;
    while (n < KMOD_PROC_CAP) {
        long r = a7r3_read(fd, g_kmod_proc + n, (size_t)(KMOD_PROC_CAP - n));
        if (r <= 0)
            break;
        n += (unsigned)r;
    }
    a7r3_close(fd);

    for (i = 0u; i + nl + 1u <= n; i++) {
        unsigned j = 0u;
        if (i != 0u && g_kmod_proc[i - 1u] != '\n')
            continue;
        while (j < nl && g_kmod_proc[i + j] == name[j])
            j++;
        if (j == nl && g_kmod_proc[i + nl] == ' ')
            return 1;
    }
    return 0;
}

/* ARM32 little-endian ET_REL image check. */
static int kmod_elf_ok(const uint8_t *img, unsigned n)
{
    if (n < 52u)
        return 0;
    if (img[0] != 0x7fu || img[1] != 'E' || img[2] != 'L' || img[3] != 'F')
        return 0;
    if (img[4] != 1u || img[5] != 1u)
        return 0;
    if (img[16] != 1u || img[17] != 0u)
        return 0;
    if (img[18] != 40u || img[19] != 0u)
        return 0;
    return 1;
}

static long kmod_init(const uint8_t *img, unsigned n)
{
    /* R4 kernel dereferences uargs unconditionally: NULL returns -EFAULT (14).
     * Pass an empty string pointer like the R3 loader does. */
    return a7r3_sys3(SYS_INIT_MODULE, (long)(uintptr_t)img, (long)n,
                     (long)(uintptr_t)"");
}

int a7r4_kmod_ensure_fl4(void)
{
    int n;
    long rc;

#ifdef A7R4_KMOD_BARE
    /* Bare diagnostic: call init_module on the embedded image only, no proc/klog checks. */
    {
        unsigned i;
        for (i = 0u; i < A7R4_FL4_KO_SIZE; i++)
            g_kmod_img[i] = g_a7r4_fl4_ko[i];
        rc = kmod_init(g_kmod_img, A7R4_FL4_KO_SIZE);
        if (rc == 0)
            a7r3_log_str("SDK_KMOD_BARE=OK\n");
        else
            a7r3_log_hex("SDK_KMOD_BARE_RC=", (unsigned long)(-rc));
        return (rc == 0) ? 1 : 0;
    }
#endif

    if (kmod_proc_has(KMOD_FL4_NAME)) {
        a7r3_log_str("SDK_KMOD=ALREADY\n");
        kmod_dump_klog();
        return 1;
    }

    /* 1) Embedded FL4.KO (built into addon.so) — requires no SD card. */
    a7r3_log_str("KMDBG=1_embed\n");
    if (A7R4_FL4_KO_SIZE <= KMOD_IMG_CAP) {
        unsigned i;
        for (i = 0u; i < A7R4_FL4_KO_SIZE; i++)
            g_kmod_img[i] = g_a7r4_fl4_ko[i];
        if (kmod_elf_ok(g_kmod_img, A7R4_FL4_KO_SIZE)) {
            a7r3_log_str("KMDBG=2_before_init\n");
            rc = kmod_init(g_kmod_img, A7R4_FL4_KO_SIZE);
            a7r3_log_str("KMDBG=3_after_init\n");
            a7r3_log_hex("KMDBG_RC=", (unsigned long)(-rc));
            kmod_dump_klog();
            a7r3_log_str("KMDBG=4_after_klog\n");
            if (rc == 0 && kmod_proc_has(KMOD_FL4_NAME)) {
                a7r3_log_str("SDK_KMOD=FL4_EMBED_OK\n");
                return 1;
            }
            if (rc != 0)
                a7r3_log_hex("SDK_KMOD_EMBED_RC=", (unsigned long)(-rc));
            else
                a7r3_log_str("SDK_KMOD=FL4_EMBED_MISSING\n");
        }
    }

    /* 2) Fallback: A7R4EXT\\FL4.KO from the SD card. */
    n = a7r3_shutter_sfx_read_sd_file(KMOD_SD_FL4_PATH, g_kmod_img, KMOD_IMG_CAP);
    if (n <= 0 || !kmod_elf_ok(g_kmod_img, (unsigned)n)) {
        a7r3_log_str("SDK_KMOD=NO_FL4\n");
        return 0;
    }
    rc = kmod_init(g_kmod_img, (unsigned)n);
    kmod_dump_klog();
    if (rc != 0) {
        a7r3_log_hex("SDK_KMOD_FL4_RC=", (unsigned long)(-rc));
        return 0;
    }
    if (!kmod_proc_has(KMOD_FL4_NAME)) {
        a7r3_log_str("SDK_KMOD=FL4_MISSING\n");
        return 0;
    }
    a7r3_log_str("SDK_KMOD=FL4_OK\n");
    return 1;
}