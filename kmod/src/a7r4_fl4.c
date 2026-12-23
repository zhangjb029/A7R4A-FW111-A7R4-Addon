/* Stage 2: Pure-RAM 4-pipeline Custom LUT kernel module for Sony A7R4 v1.20.
 * Ported from a7r3_fl4.c: A7R4 hook sites, fingerprints and stub trampolines.
 * LUT-only: video HEVC / bulb14 / aspect43 / staple / longexp hooks are not ported. */
#include <stdint.h>
#include "a7r4_fl4_abi.h"
#include "a7r4_fl4_data.h"

/* Verified A7R4 v1.20 av-cam.bin (base 0x635c6000) hook addresses */
/* A7R4A v1.11 av-cam.bin (base 0x635c6000) hook addresses (R4A analog sites). */
#define COORD_VA        0x63dedafcu
#define GRID_VA         0x63df1654u
#define PGAMMA_VA       0x63e1d36au
#define GAMMA_SITE_VA   0x63e2ac4cu
/* 16-byte alignment gap in .text at 0x639c00d0: preceded by an unconditional
 * b.w at 0x639c00cc and followed by a function prologue at 0x639c00e0. */
#define GAMMA_CAVE_VA   0x639c00d0u
/* Inner gamma_apply target used by stub_coord/photo trampoline lives at 0x63c36194 */

#define NR_WRITE        4u
#define FD_SEL          A7R4_LUT_FD_SEL
#define FD_MASK         A7R4_LUT_FD_MASK
#define FD_STAT         A7R4_LUT_FD_STAT
#define FD_BANK         A7R4_LUT_FD_BANK

static uint32_t bank_grids[2][405] __attribute__((aligned(16)));
static A7r4BankPacket bank_rx __attribute__((aligned(16)));

static volatile A7r4LiveSnapshot snapshots[2];
static volatile uint32_t generation;
static volatile uint32_t load_busy;
volatile uint32_t a7r4_last_sampled[A7R4_HOOK_COUNT];
extern volatile uint32_t a7r4_hook_calls[4];
volatile uint32_t a7r4_obs_preview_seg[9];
volatile uint32_t a7r4_obs_photo_seg[9];
volatile uint32_t a7r4_obs_preview_ok;
volatile uint32_t a7r4_obs_photo_ok;
volatile uint32_t a7r4_pp_active;
volatile uint32_t a7r4_gamma_applied[2];
volatile uint32_t a7r4_gamma_bypassed[2];
volatile uint32_t a7r4_obs_preview_native[96];
volatile uint32_t a7r4_obs_preview_nat_ok;
volatile int16_t  a7r4_obs_stock_mat[9];
volatile uint32_t a7r4_obs_stock_mat_ok;
volatile int16_t  a7r4_obs_stock_coef[8];
volatile uint32_t a7r4_obs_stock_coef_ok;
volatile uint32_t a7r4_obs_grid_en;
volatile uint32_t a7r4_obs_grid_ptr;
volatile uint32_t a7r4_gamma_rel_hits[2];
volatile uint32_t a7r4_gamma_profile;
volatile uint32_t a7r4_lut_active_now;
extern volatile uint32_t a7r4_mat_mul_hits;
extern volatile uint32_t a7r4_mat_restore_hits;

static unsigned long (*fn_copy_from_user)(void *, const void *, unsigned long);
static int (*fn_capable)(int);

extern unsigned long kallsyms_lookup_name(const char *name);
extern int printk(const char *fmt, ...);
extern int stop_machine(int (*fn)(void *), void *data, const void *cpus);
extern void on_each_cpu(void (*func)(void *), void *info, int wait);

extern void stub_entry(void);
extern void photo_gamma_entry(void);
extern void preview_gamma_entry(void);
extern void grid_adapter_entry(uint8_t *dest, const uint8_t *compact);

static uint32_t *syscall_table;
static uint32_t orig_write;

static void invalidate_instructions(void *arg);
static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned int n);
static void flush_line(unsigned long addr);

static void k_copy(void *dst, const void *src, unsigned long n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    unsigned long i;
    for (i = 0; i < n; i++)
        d[i] = s[i];
}

void *memcpy(void *dst, const void *src, size_t n)
{
    k_copy(dst, src, (unsigned long)n);
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    size_t i;
    for (i = 0; i < n; i++)
        d[i] = (uint8_t)c;
    return dst;
}

static inline void data_barrier(void)
{
    __asm__ volatile(".inst 0xf57ff05b" ::: "memory"); /* dmb ish */
}

static int try_lock_writer(void)
{
    uint32_t old, failed;
    do {
        __asm__ volatile(
            ".arch armv7-a\n"
            "ldrex %0, [%2]\n"
            "cmp %0, #0\n"
            "bne 1f\n"
            "strex %1, %3, [%2]\n"
            "b 2f\n"
            "1: clrex\n"
            "2:\n"
            ".arch armv5te\n"
            : "=&r"(old), "=&r"(failed)
            : "r"(&load_busy), "r"(1u)
            : "cc", "memory");
        if (old)
            return 0;
    } while (failed);
    data_barrier();
    return 1;
}

void a7r4_read_snapshot(A7r4LiveSnapshot *snapshot)
{
    uint32_t observed;
    uint8_t *dest = (uint8_t *)snapshot;
    do {
        const volatile uint8_t *source;
        unsigned int i;
        observed = generation;
        data_barrier();
        source = (const volatile uint8_t *)&snapshots[observed & 1u];
        for (i = 0; i < sizeof(*snapshot); i++)
            dest[i] = source[i];
        data_barrier();
    } while (observed != generation);
}

static void publish_off(uint32_t mask)
{
    uint32_t next = generation + 1u;
    volatile A7r4LiveSnapshot *out = &snapshots[next & 1u];
    unsigned int i;

    out->generation = next;
    out->sel = 0u;
    out->mask = mask & 15u;
    out->flags = 0u;
    out->tone_low = 0;
    out->tone_high = 0;
    out->fade_floor = 0u;
    out->strength10 = 10u;
    out->restore_grid = snapshots[generation & 1u].restore_grid;
    for (i = 0u; i < 9u; i++)
        out->matrix[i] = ((i & 3u) == 0u) ? 1024 : 0;
    for (i = 0u; i < 8u; i++)
        out->coef[i] = (i < 4u) ? 0 : 128;
    for (i = 0u; i < 96u; i++)
        out->gamma[i] = A7R4_STOCK_GAMMA[i];
    out->grid = A7R4_ZERO_GRID_1620;
    data_barrier();
    generation = next;
    a7r4_lut_active_now = 0u;
}

static void publish_bank(const A7r4BankPacket *pkt)
{
    uint32_t next = generation + 1u;
    uint32_t slot = next & 1u;
    volatile A7r4LiveSnapshot *out = &snapshots[slot];
    unsigned int i;

    out->generation = next;
    out->sel = pkt->sel;
    out->mask = pkt->mask & 15u;
    out->flags = pkt->flags;
    out->tone_low = 0;
    out->tone_high = 0;
    out->fade_floor = 0u;
    out->strength10 = 10u;
    out->restore_grid = snapshots[generation & 1u].restore_grid;
    if (pkt->sel && (out->mask & 8u))
        out->restore_grid = next ? next : 1u;

    for (i = 0u; i < 9u; i++)
        out->matrix[i] = pkt->matrix[i];
    for (i = 0u; i < 8u; i++)
        out->coef[i] = pkt->coef[i];
    for (i = 0u; i < 96u; i++)
        out->gamma[i] = pkt->gamma96[i];

    if (pkt->grid_enabled) {
        for (i = 0u; i < 405u; i++)
            bank_grids[slot][i] = pkt->grid1620[i] & 0x007F7F7Fu;
        out->grid = bank_grids[slot];
    } else {
        out->grid = A7R4_ZERO_GRID_1620;
    }

    data_barrier();
    generation = next;
}

static long write_bank_packet(const void *buf, unsigned long count)
{
    unsigned int i;

    if (!buf && count == A7R4_LUT_BANK_CMD_PROBE)
        return 0; /* ABI v2 probe */
    if (!buf && count == A7R4_LUT_BANK_CMD_CAPS)
        return (long)(A7R4_LUT_CAP_GAMMA_REL | A7R4_LUT_CAP_PP_ALLOW |
                      A7R4_LUT_CAP_PROF_MATCH | A7R4_LUT_CAP_GAMMA_REL177);
    if (!buf && count == A7R4_LUT_BANK_CMD_STATUS) {
        uint32_t st = (a7r4_pp_active ? 1u : 0u) |
                      ((a7r4_obs_preview_ok ? 1u : 0u) << 1) |
                      ((a7r4_obs_photo_ok ? 1u : 0u) << 2) |
                      ((a7r4_gamma_profile & 7u) << 4) |
                      ((a7r4_lut_active_now ? 1u : 0u) << 7);
        return (long)st;
    }
    if (!fn_capable(21)) /* CAP_SYS_ADMIN */
        return -1;
    if (!buf && count == A7R4_LUT_BANK_CMD_OFF) {
        if (generation == UINT32_MAX)
            return -75;
        publish_off(snapshots[generation & 1u].mask);
        return 0;
    }
    if (!buf || count != sizeof(bank_rx))
        return -22;
    if (generation == UINT32_MAX)
        return -75;
    if ((uintptr_t)buf > UINTPTR_MAX - sizeof(bank_rx) ||
        fn_copy_from_user(&bank_rx, buf, sizeof(bank_rx)))
        return -14;

    if (bank_rx.sel > A7R4_LUT_MAX_LOOKS_V2 || bank_rx.mask > 15u ||
        bank_rx.grid_enabled > 1u || bank_rx.pad0 != 0u)
        return -22;
    for (i = 0u; i < 9u; i++)
        if (bank_rx.matrix[i] < -4096 || bank_rx.matrix[i] > 4096)
            return -22;
    for (i = 0u; i < 8u; i++)
        if (bank_rx.coef[i] < (i < 4u ? -256 : 0) || bank_rx.coef[i] > 255)
            return -22;
    if (bank_rx.flags & A7R4_LUT_FLAG_GAMMA_REL) {
        /* a7r4_lut.c repacks gamma96[] as 129/177 monotonic uint16 knots */
        const uint16_t *t = (const uint16_t *)bank_rx.gamma96;
        unsigned int n_knots = (bank_rx.flags & A7R4_LUT_FLAG_GAMMA_REL177) ? 177u : 129u;
        for (i = 0u; i < n_knots; i++) {
            if (t[i] > 1023u || (i && t[i] < t[i - 1u]))
                return -22;
        }
    } else {
        for (i = 0u; i < 96u; i++)
            if (bank_rx.gamma96[i] > 1023u || (i && bank_rx.gamma96[i] < bank_rx.gamma96[i - 1u]))
                return -22;
    }

    if (!bank_rx.sel)
        publish_off(bank_rx.mask);
    else
        publish_bank(&bank_rx);
    return 0;
}

static long control(unsigned int fd, const void *buf, unsigned long count)
{
    if (fd == FD_BANK)
        return write_bank_packet(buf, count);

    switch (fd) {
    case FD_SEL:
        if (!fn_capable(21))
            return -1;
        if (count != 0UL || generation == UINT32_MAX)
            return -22;
        publish_off(snapshots[generation & 1u].mask);
        return 0;
    case FD_MASK:
        if (count > 15u)
            return -22;
        snapshots[generation & 1u].mask = (uint32_t)count;
        return 0;
    case FD_STAT: {
        uint32_t cur = generation & 1u;
        printk("a7r4_fl4: calls=%u,%u,%u,%u\n",
               a7r4_hook_calls[0], a7r4_hook_calls[1], a7r4_hook_calls[2], a7r4_hook_calls[3]);
        printk("a7r4_fl4: snap g0=%08x g44=%08x g88=%08x m0=%d,%d,%d c0=%d,%d\n",
               snapshots[cur].gamma[0], snapshots[cur].gamma[44], snapshots[cur].gamma[88],
               snapshots[cur].matrix[0], snapshots[cur].matrix[1], snapshots[cur].matrix[2],
               snapshots[cur].coef[0], snapshots[cur].coef[4]);
        printk("a7r4_fl4: abi=2 gen=%u sel=%u mask=%x fl=%x hooks=%u,%u,%u,%u pp=%u prof=%u act=%u gappl=%u,%u grel=%u,%u gbyp=%u,%u mm=%u,%u\n",
               generation, snapshots[cur].sel, snapshots[cur].mask, snapshots[cur].flags,
               a7r4_last_sampled[A7R4_HOOK_COORD],
               a7r4_last_sampled[A7R4_HOOK_PHOTO_GAMMA],
               a7r4_last_sampled[A7R4_HOOK_PREVIEW_GAMMA],
               a7r4_last_sampled[A7R4_HOOK_GRID],
               a7r4_pp_active,
               a7r4_gamma_profile, a7r4_lut_active_now,
               a7r4_gamma_applied[0], a7r4_gamma_applied[1],
               a7r4_gamma_rel_hits[0], a7r4_gamma_rel_hits[1],
               a7r4_gamma_bypassed[0], a7r4_gamma_bypassed[1],
               a7r4_mat_mul_hits, a7r4_mat_restore_hits);
        if (a7r4_obs_preview_ok) {
            printk("a7r4_fl4: pseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   a7r4_obs_preview_seg[0], a7r4_obs_preview_seg[1], a7r4_obs_preview_seg[2],
                   a7r4_obs_preview_seg[3], a7r4_obs_preview_seg[4], a7r4_obs_preview_seg[5],
                   a7r4_obs_preview_seg[6], a7r4_obs_preview_seg[7], a7r4_obs_preview_seg[8]);
        }
        if (a7r4_obs_photo_ok) {
            printk("a7r4_fl4: cseg=%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                   a7r4_obs_photo_seg[0], a7r4_obs_photo_seg[1], a7r4_obs_photo_seg[2],
                   a7r4_obs_photo_seg[3], a7r4_obs_photo_seg[4], a7r4_obs_photo_seg[5],
                   a7r4_obs_photo_seg[6], a7r4_obs_photo_seg[7], a7r4_obs_photo_seg[8]);
        }
        if (a7r4_obs_preview_nat_ok) {
            printk("a7r4_fl4: pnat=0:%u,15:%u,31:%u,47:%u,63:%u,71:%u,79:%u,87:%u,95:%u\n",
                   a7r4_obs_preview_native[0], a7r4_obs_preview_native[15],
                   a7r4_obs_preview_native[31], a7r4_obs_preview_native[47],
                   a7r4_obs_preview_native[63], a7r4_obs_preview_native[71],
                   a7r4_obs_preview_native[79], a7r4_obs_preview_native[87],
                   a7r4_obs_preview_native[95]);
        }
        if (a7r4_obs_stock_mat_ok) {
            printk("a7r4_fl4: smat=%d,%d,%d,%d,%d,%d,%d,%d,%d ngrid=en:%u ptr:%08x\n",
                   a7r4_obs_stock_mat[0], a7r4_obs_stock_mat[1], a7r4_obs_stock_mat[2],
                   a7r4_obs_stock_mat[3], a7r4_obs_stock_mat[4], a7r4_obs_stock_mat[5],
                   a7r4_obs_stock_mat[6], a7r4_obs_stock_mat[7], a7r4_obs_stock_mat[8],
                   a7r4_obs_grid_en, a7r4_obs_grid_ptr);
        }
        if (a7r4_obs_stock_coef_ok) {
            printk("a7r4_fl4: scoef=%d,%d,%d,%d,%d,%d,%d,%d\n",
                   a7r4_obs_stock_coef[0], a7r4_obs_stock_coef[1],
                   a7r4_obs_stock_coef[2], a7r4_obs_stock_coef[3],
                   a7r4_obs_stock_coef[4], a7r4_obs_stock_coef[5],
                   a7r4_obs_stock_coef[6], a7r4_obs_stock_coef[7]);
        }
        return 0;
    }
    default:
        return -22;
    }
}

long a7r4_write_hook(unsigned int fd, const void *buf, unsigned long count)
{
    long result;

    if (fd < A7R4_LUT_FD_SEL || fd > A7R4_LUT_FD_BANK)
        return ((long (*)(unsigned int, const void *, unsigned long))(uintptr_t)orig_write)(fd, buf, count);
    if (!try_lock_writer())
        return -16;
    result = control(fd, buf, count);
    data_barrier();
    load_busy = 0u;
    return result;
}

/* Exact verified A7R4A v1.11 av-cam.bin original instruction bytes */
static const unsigned char coord_orig[12] = {
    0x23, 0xf5, 0x06, 0xfa, 0x28, 0x46, 0x21, 0x46, 0x00, 0xf0, 0xbd, 0xfb
};
static const unsigned char grid_orig[12] = {
    0x38, 0xb5, 0x0c, 0x46, 0x05, 0x46, 0x50, 0xb1, 0x01, 0xf1, 0x99, 0x01
};
static const unsigned char cave_orig[12] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};
static const unsigned char pgamma_orig[14] = {
    0x21, 0x46, 0x4f, 0xf4, 0xc0, 0x72, 0xc7, 0xf8, 0x24, 0x04, 0x07, 0xf5, 0x1f, 0x70
};
static const uint32_t gamma_site_orig  = 0xbaa2f60bu; /* 0b f6 a2 ba = b.w 0x63c36194 */
static const uint32_t gamma_site_patch = 0xb240f795u; /* 95 f7 40 b2 = b.w 0x639c00d0 */

static unsigned char coord_patch[12];
static unsigned char grid_patch[12];
static unsigned char cave_patch[12];
static unsigned char pgamma_patch[14];

static int bytes_equal(const unsigned char *a, const unsigned char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void build_movwt_jump(unsigned char out[12], uint32_t target, int use_blx)
{
    uint16_t lo = (uint16_t)target;
    uint16_t hi = (uint16_t)(target >> 16);
    unsigned imm4, i, imm3, imm8;
    uint16_t mw1, mw2, mt1, mt2, jmp, nop;

    imm4 = (lo >> 12) & 0xfu; i = (lo >> 11) & 1u; imm3 = (lo >> 8) & 7u; imm8 = lo & 0xffu;
    mw1 = (uint16_t)(0xf240u | (i << 10) | imm4);
    mw2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    imm4 = (hi >> 12) & 0xfu; i = (hi >> 11) & 1u; imm3 = (hi >> 8) & 7u; imm8 = hi & 0xffu;
    mt1 = (uint16_t)(0xf2c0u | (i << 10) | imm4);
    mt2 = (uint16_t)((imm3 << 12) | (12u << 8) | imm8);
    jmp = use_blx ? 0x47e0u : 0x4760u;
    nop = 0xbf00u;

    out[0]  = (unsigned char)mw1; out[1]  = (unsigned char)(mw1 >> 8);
    out[2]  = (unsigned char)mw2; out[3]  = (unsigned char)(mw2 >> 8);
    out[4]  = (unsigned char)mt1; out[5]  = (unsigned char)(mt1 >> 8);
    out[6]  = (unsigned char)mt2; out[7]  = (unsigned char)(mt2 >> 8);
    out[8]  = (unsigned char)jmp; out[9]  = (unsigned char)(jmp >> 8);
    out[10] = (unsigned char)nop; out[11] = (unsigned char)(nop >> 8);
}

static void build_all_patches(void)
{
    uint32_t pe = (uint32_t)(uintptr_t)&photo_gamma_entry;
    build_movwt_jump(coord_patch,  (uint32_t)(uintptr_t)&stub_entry, 1);
    build_movwt_jump(grid_patch,   (uint32_t)(uintptr_t)&grid_adapter_entry, 0);
    build_movwt_jump(pgamma_patch, (uint32_t)(uintptr_t)&preview_gamma_entry, 0);
    pgamma_patch[12] = 0x00;
    pgamma_patch[13] = 0xbf;
    /* cave at GAMMA_CAVE_VA: ldr.w r12, [pc, #4]; bx r12; nop; .word photo_gamma_entry */
    cave_patch[0]  = 0xdf; cave_patch[1]  = 0xf8; cave_patch[2]  = 0x04; cave_patch[3]  = 0xc0;
    cave_patch[4]  = 0x60; cave_patch[5]  = 0x47; cave_patch[6]  = 0x00; cave_patch[7]  = 0xbf;
    cave_patch[8]  = (unsigned char)(pe);
    cave_patch[9]  = (unsigned char)(pe >> 8);
    cave_patch[10] = (unsigned char)(pe >> 16);
    cave_patch[11] = (unsigned char)(pe >> 24);
}

typedef struct {
    uintptr_t address;
    const unsigned char *original;
    const unsigned char *patch;
    unsigned int length;
} PatchSite;

static void flush_line(unsigned long addr)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr) : "memory");
}

static void flush_patch_data(void)
{
    flush_line(COORD_VA);
    flush_line(COORD_VA + 11u);
    flush_line(GRID_VA);
    flush_line(GRID_VA + 11u);
    flush_line(GAMMA_CAVE_VA);
    flush_line(GAMMA_CAVE_VA + 11u);
    flush_line(GAMMA_SITE_VA);
    flush_line(PGAMMA_VA);
    flush_line(PGAMMA_VA + 13u);
    __asm__ volatile(".inst 0xf57ff04f" ::: "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c1, 0" :: "r"(0) : "memory");
    __asm__ volatile(".inst 0xf57ff04f\n\t.inst 0xf57ff06f" ::: "memory");
}

static void write_site(const PatchSite *site, const unsigned char *data)
{
    volatile unsigned char *dest = (volatile unsigned char *)site->address;
    unsigned int i;
    if (site->address == GAMMA_SITE_VA) {
        *(volatile uint32_t *)dest = *(const uint32_t *)data;
        return;
    }
    for (i = 0; i < site->length; i++)
        dest[i] = data[i];
}

static int do_patch_all(void *arg)
{
    static const PatchSite sites[5] = {
        { GAMMA_CAVE_VA, cave_orig, cave_patch, (unsigned int)sizeof(cave_orig) },
        { COORD_VA,      coord_orig, coord_patch, (unsigned int)sizeof(coord_orig) },
        { GRID_VA,       grid_orig, grid_patch, (unsigned int)sizeof(grid_orig) },
        { PGAMMA_VA,     pgamma_orig, pgamma_patch, (unsigned int)sizeof(pgamma_orig) },
        { GAMMA_SITE_VA, (const unsigned char *)&gamma_site_orig,
          (const unsigned char *)&gamma_site_patch, (unsigned int)sizeof(gamma_site_orig) },
    };
    const unsigned int count = 5u;
    unsigned int i, j;

    (void)arg;
    for (i = 0; i < count; i++) {
        if (!bytes_equal((const unsigned char *)sites[i].address, sites[i].original, sites[i].length))
            return -22;
    }

    for (i = 0; i < count; i++) {
        write_site(&sites[i], sites[i].patch);
        if (bytes_equal((const unsigned char *)sites[i].address, sites[i].patch, sites[i].length))
            continue;
        do {
            write_site(&sites[i], sites[i].original);
        } while (i-- != 0u);
        flush_patch_data();
        for (j = 0; j < count; j++) {
            if (!bytes_equal((const unsigned char *)sites[j].address, sites[j].original, sites[j].length))
                return 1;
        }
        return -5;
    }
    flush_patch_data();
    return 0;
}

static void invalidate_instructions(void *arg)
{
    (void)arg;
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0) : "memory");
    __asm__ volatile(".inst 0xf57ff04f\n\t.inst 0xf57ff06f" ::: "memory");
}

#if A7R4_KMOD_PROBE == 3
int init_module(void)
{
    return 0;
}
#else
int init_module(void)
{
    int ret;

    fn_copy_from_user = (void *)kallsyms_lookup_name("arm_copy_from_user");
    if (!fn_copy_from_user)
        fn_copy_from_user = (void *)kallsyms_lookup_name("__copy_from_user");
    fn_capable    = (void *)kallsyms_lookup_name("capable");
    syscall_table = (uint32_t *)kallsyms_lookup_name("sys_call_table");
    if (!fn_capable || !fn_copy_from_user || !syscall_table || !syscall_table[NR_WRITE])
        return -38;

    orig_write = syscall_table[NR_WRITE];
#ifndef A7R4_KMOD_PROBE
#define A7R4_KMOD_PROBE 0
#endif
    printk("a7r4_fl4: init probe=%d w=%08x cf=%08x cap=%08x st=%08x\n",
           A7R4_KMOD_PROBE, orig_write,
           (unsigned)(uintptr_t)fn_copy_from_user,
           (unsigned)(uintptr_t)fn_capable,
           (unsigned)(uintptr_t)syscall_table);
#if A7R4_KMOD_PROBE == 2
    /* Diagnostic stage 2: load + printk only, no patching, no syscall hook. */
    printk("a7r4_fl4: probe2 loaded (no hook, no patch)\n");
    return 0;
#elif A7R4_KMOD_PROBE == 1
    /* Diagnostic build: only hook sys_write, do NOT patch camera pipelines. */
    publish_off(15u);
    data_barrier();
    syscall_table[NR_WRITE] = (uint32_t)(uintptr_t)&a7r4_write_hook;
    flush_line((unsigned long)(uintptr_t)&syscall_table[NR_WRITE]);
    data_barrier();
    printk("a7r4_fl4: probe hook-only installed\n");
    return 0;
#else
    publish_off(15u);
    build_all_patches();
    ret = stop_machine(do_patch_all, 0, 0);
    on_each_cpu(invalidate_instructions, 0, 1);
    if (ret) {
        printk("a7r4_fl4: patch or rollback failed: %d\n", ret);
        return (ret < 0) ? ret : 0;
    }

    data_barrier();
    syscall_table[NR_WRITE] = (uint32_t)(uintptr_t)&a7r4_write_hook;
    flush_line((unsigned long)(uintptr_t)&syscall_table[NR_WRITE]);
    data_barrier();
    printk("a7r4_fl4: installed 4-pipeline hooks (orig_write=%08x)\n", orig_write);
    return 0;
#endif
}
#endif /* A7R4_KMOD_PROBE != 3 */
