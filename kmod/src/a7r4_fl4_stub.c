/* Verified A7R4 v1.20 av-cam.bin (base 0x635c6000) 4-pipeline ARM hook stubs.
 * Ported from a7r3_fl4_stub.c; hook sites re-verified by disassembly. */
#include <stdint.h>
#include "a7r4_fl4_abi.h"
#include "a7r4_fl4_data.h"

extern volatile uint32_t a7r4_last_sampled[A7R4_HOOK_COUNT];
extern volatile uint32_t a7r4_obs_preview_seg[9];
extern volatile uint32_t a7r4_obs_photo_seg[9];
extern volatile uint32_t a7r4_obs_preview_ok;
extern volatile uint32_t a7r4_obs_photo_ok;
extern volatile uint32_t a7r4_pp_active;
extern volatile uint32_t a7r4_gamma_applied[2];
extern volatile uint32_t a7r4_gamma_bypassed[2];
extern volatile uint32_t a7r4_obs_preview_native[96];
extern volatile uint32_t a7r4_obs_preview_nat_ok;
extern volatile int16_t  a7r4_obs_stock_mat[9];
extern volatile uint32_t a7r4_obs_stock_mat_ok;
extern volatile int16_t  a7r4_obs_stock_coef[8];
extern volatile uint32_t a7r4_obs_stock_coef_ok;
extern volatile uint32_t a7r4_obs_grid_en;
extern volatile uint32_t a7r4_obs_grid_ptr;
extern volatile uint32_t a7r4_gamma_rel_hits[2];
extern volatile uint32_t a7r4_gamma_profile;
extern volatile uint32_t a7r4_lut_active_now;
extern void a7r4_read_snapshot(A7r4LiveSnapshot *snapshot);

volatile uint32_t a7r4_mat_mul_hits;
volatile uint32_t a7r4_mat_restore_hits;
volatile uint32_t a7r4_hook_calls[4];

#define GAMMA_APPLY_R4  0x63c36195u /* R4A v1.11 inner gamma_apply (Thumb) */

typedef struct {
    uint32_t b3;
    uint8_t  valid;
    uint8_t  coef_valid;
    int16_t  stock[9];
    int16_t  post[9];
    int16_t  coef_stock[8];
    int16_t  coef_post[8];
} MatCacheEntry;

static MatCacheEntry mat_cache[8];

static inline int16_t rd16(uint32_t a)
{
    return (int16_t)*(const volatile uint16_t *)(uintptr_t)a;
}

static inline void st16(uint32_t a, uint16_t v)
{
    *(volatile uint16_t *)(uintptr_t)a = v;
}

static void copy_out(uint32_t dst, const int16_t *src, int n)
{
    int i;
    for (i = 0; i < n; i++)
        st16(dst + (uint32_t)(2 * i), (uint16_t)src[i]);
}

static void write_mat_pair(uint32_t b3, uint32_t B, const int16_t mat[9])
{
    static const uint8_t tidx[9] = { 0, 3, 6, 1, 4, 7, 2, 5, 8 };
    uint32_t b0, t;
    int i;

    copy_out(b3 + 0x50u, mat, 9);
    b0 = *(volatile uint32_t *)(uintptr_t)B;
    t = b0 ? *(volatile uint32_t *)(uintptr_t)b0 : 0u;
    if (t != 0u) {
        for (i = 0; i < 9; i++)
            st16(t + 0xaeu + (uint32_t)(2 * i), (uint16_t)mat[tidx[i]]);
    }
}

static int mat_eq9(const int16_t a[9], const int16_t b[9])
{
    int i;
    for (i = 0; i < 9; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static int coef_eq8(const int16_t a[8], const int16_t b[8])
{
    int i;
    for (i = 0; i < 8; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static MatCacheEntry *find_mat_cache(uint32_t b3, int create)
{
    MatCacheEntry *empty = 0;
    MatCacheEntry *victim;
    unsigned i;
    for (i = 0u; i < 8u; i++) {
        if ((mat_cache[i].valid || mat_cache[i].coef_valid) && mat_cache[i].b3 == b3)
            return &mat_cache[i];
        if (!mat_cache[i].valid && !mat_cache[i].coef_valid && !empty)
            empty = &mat_cache[i];
    }
    if (!create)
        return 0;
    victim = empty ? empty : &mat_cache[(b3 >> 4) & 7u];
    if (victim->b3 != b3) {
        victim->valid = 0u;
        victim->coef_valid = 0u;
        victim->b3 = b3;
    }
    return victim;
}

static inline int target_matches_profile(uint32_t target, uint32_t prof)
{
    if (target == A7R4_LUT_TARGET_SLOG2)
        return prof == A7R4_GAMMA_PROF_SLOG2;
    if (target == A7R4_LUT_TARGET_SLOG3)
        return prof == A7R4_GAMMA_PROF_SLOG3;
    if (target == A7R4_LUT_TARGET_HLG)
        return prof == A7R4_GAMMA_PROF_HLG;
    return 0;
}

static inline int lut_allowed_in_current_mode(const A7r4LiveSnapshot *live)
{
    uint32_t prof, target;
    if (!live->sel)
        return 0;
    prof = a7r4_gamma_profile;
    target = (live->flags & A7R4_LUT_TARGET_MASK) >> A7R4_LUT_TARGET_SHIFT;
    if (target != A7R4_LUT_TARGET_STD) {
        if (!(live->flags & A7R4_LUT_FLAG_LOG_MATCH))
            return 0;
        return target_matches_profile(target, prof);
    }
    if (prof == A7R4_GAMMA_PROF_CS_STD)
        return 1;
    if (prof == A7R4_GAMMA_PROF_REC709 || prof == A7R4_GAMMA_PROF_CINE)
        return (live->flags & A7R4_LUT_FLAG_PP_ALLOW) != 0u;
    return 0;
}

static inline int gamma_can_apply(const A7r4LiveSnapshot *live)
{
    uint32_t target;
    if (!lut_allowed_in_current_mode(live) || !(live->mask & 4u))
        return 0;
    target = (live->flags & A7R4_LUT_TARGET_MASK) >> A7R4_LUT_TARGET_SHIFT;
    if (target != A7R4_LUT_TARGET_STD)
        return (live->flags & A7R4_LUT_FLAG_GAMMA_REL) == 0u;
    if (a7r4_gamma_profile == A7R4_GAMMA_PROF_CS_STD)
        return 1;
    return (live->flags & (A7R4_LUT_FLAG_PP_ALLOW | A7R4_LUT_FLAG_GAMMA_REL)) ==
           (A7R4_LUT_FLAG_PP_ALLOW | A7R4_LUT_FLAG_GAMMA_REL);
}

static inline uint32_t eval_rel_gamma129(const uint16_t *t, uint32_t y)
{
    uint32_t idx, frac;
    if (y >= 1023u)
        return (uint32_t)t[128];
    idx = y >> 3;
    frac = y & 7u;
    return ((uint32_t)t[idx] * (8u - frac) + (uint32_t)t[idx + 1u] * frac + 4u) >> 3;
}

static inline uint32_t eval_rel_gamma177(const uint16_t *t, uint32_t y)
{
    uint32_t d, idx, frac;
    if (y >= 1023u)
        return (uint32_t)t[176];
    if (y < 128u) {
        idx = y >> 1;
        frac = y & 1u;
        return ((uint32_t)t[idx] * (2u - frac) + (uint32_t)t[idx + 1u] * frac + 1u) >> 1;
    }
    if (y < 256u) {
        d = y - 128u;
        idx = 64u + (d >> 2);
        frac = d & 3u;
        return ((uint32_t)t[idx] * (4u - frac) + (uint32_t)t[idx + 1u] * frac + 2u) >> 2;
    }
    if (y < 768u) {
        d = y - 256u;
        idx = 96u + (d >> 3);
        frac = d & 7u;
        return ((uint32_t)t[idx] * (8u - frac) + (uint32_t)t[idx + 1u] * frac + 4u) >> 3;
    }
    d = y - 768u;
    idx = 160u + (d >> 4);
    frac = d & 15u;
    return ((uint32_t)t[idx] * (16u - frac) + (uint32_t)t[idx + 1u] * frac + 8u) >> 4;
}

static void write_coef_pair(uint32_t b3, uint32_t B, const int16_t coef[8])
{
    uint32_t b2;
    copy_out(b3 + 0x36u, coef, 8);
    b2 = *(volatile uint32_t *)(uintptr_t)(B + 0x08u);
    if (b2 != 0u)
        copy_out(b2 + 0x6au, coef, 8);
}

/* ---- Hook 1: Matrix + Coef at COORD_VA (0x63dd710e) ---- */
static void stub_coord_impl(uint32_t C, uint32_t B)
{
    A7r4LiveSnapshot live;
    uint32_t mask, b3;
    MatCacheEntry *mc;
    int16_t cur[9];
    int16_t cur_coef[8];
    int16_t final_mat[9];
    const int16_t *obs_mat;
    const int16_t *obs_coef;
    int allowed, i;

    (void)C;
    a7r4_hook_calls[0]++;
    if (!B)
        return;
    a7r4_read_snapshot(&live);
    a7r4_last_sampled[A7R4_HOOK_COORD] = live.generation;
    mask = live.mask;
    b3 = *(volatile uint32_t *)(uintptr_t)(B + 0x0cu);
    if (b3 == 0u)
        return;

    for (i = 0; i < 9; i++)
        cur[i] = rd16(b3 + 0x50u + (uint32_t)(2 * i));
    for (i = 0; i < 8; i++)
        cur_coef[i] = rd16(b3 + 0x36u + (uint32_t)(2 * i));

    mc = find_mat_cache(b3, 0);
    obs_mat = (mc && mc->valid == 2u && mat_eq9(cur, mc->post)) ? mc->stock : cur;
    for (i = 0; i < 9; i++)
        a7r4_obs_stock_mat[i] = obs_mat[i];
    a7r4_obs_stock_mat_ok = 1u;

    obs_coef = (mc && mc->coef_valid == 2u && coef_eq8(cur_coef, mc->coef_post)) ? mc->coef_stock : cur_coef;
    for (i = 0; i < 8; i++)
        a7r4_obs_stock_coef[i] = obs_coef[i];
    a7r4_obs_stock_coef_ok = 1u;

    allowed = lut_allowed_in_current_mode(&live);
    if (!allowed || !(mask & 1u)) {
        if (mc && mc->valid == 2u) {
            if (mat_eq9(cur, mc->post)) {
                write_mat_pair(b3, B, mc->stock);
                a7r4_mat_restore_hits++;
            }
            mc->valid = 0u;
        }
        if (!allowed) {
            if (mc && mc->coef_valid == 2u) {
                if (coef_eq8(cur_coef, mc->coef_post))
                    write_coef_pair(b3, B, mc->coef_stock);
                mc->coef_valid = 0u;
            }
            return;
        }
    } else {
        if (live.flags & A7R4_LUT_FLAG_MATRIX_MUL) {
            const int16_t *stock;
            int r, c, k;
            mc = find_mat_cache(b3, 1);
            if (mc->valid == 2u && mc->b3 == b3 && mat_eq9(cur, mc->post)) {
                stock = mc->stock;
            } else {
                mc->b3 = b3;
                for (i = 0; i < 9; i++)
                    mc->stock[i] = cur[i];
                stock = mc->stock;
            }
            for (r = 0; r < 3; r++) {
                for (c = 0; c < 3; c++) {
                    int32_t sum = 0;
                    for (k = 0; k < 3; k++)
                        sum += (int32_t)live.matrix[r * 3 + k] * (int32_t)stock[k * 3 + c];
                    sum = (sum + 512) >> 10;
                    if (sum > 32767) sum = 32767;
                    else if (sum < -32768) sum = -32768;
                    final_mat[r * 3 + c] = (int16_t)sum;
                }
            }
            write_mat_pair(b3, B, final_mat);
            for (i = 0; i < 9; i++)
                mc->post[i] = final_mat[i];
            mc->valid = 2u;
            a7r4_mat_mul_hits++;
        } else {
            if (mc)
                mc->valid = 0u;
            write_mat_pair(b3, B, live.matrix);
        }
    }

    if (mask & 2u) {
        mc = find_mat_cache(b3, 1);
        if (!(mc->coef_valid == 2u && mc->b3 == b3 && coef_eq8(cur_coef, mc->coef_post))) {
            mc->b3 = b3;
            for (i = 0; i < 8; i++)
                mc->coef_stock[i] = cur_coef[i];
        }
        write_coef_pair(b3, B, live.coef);
        for (i = 0; i < 8; i++)
            mc->coef_post[i] = live.coef[i];
        mc->coef_valid = 2u;
    } else if (mc && mc->coef_valid == 2u) {
        if (coef_eq8(cur_coef, mc->coef_post))
            write_coef_pair(b3, B, mc->coef_stock);
        mc->coef_valid = 0u;
    }
}

void stub_coord_c(uint32_t C, uint32_t B)
{
    stub_coord_impl(C, B);
}

/* R4A wrapper 0x63dedad6 tail (after the 12 patched bytes at 0x63dedafc):
 *   mov r0,r5; mov r1,r4; bl 0x63dee282; mov r0,r5; mov r1,r4;
 *   pop.w {r4,r5,r6,lr}; b.w 0x63b133e8
 * Replaced block starts with bl 0x63b10f0c (matrix/coef callee). */
__attribute__((naked, noinline)) void stub_entry(void)
{
    __asm__ volatile(
        "push {r0-r3,r12,lr}\n"
        "ldr  r12, =0x63b10f0d\n"   /* matrix/coef callee (Thumb) */
        "blx  r12\n"
        "ldr  r0, [sp, #0]\n"
        "ldr  r1, [sp, #4]\n"
        "bl   stub_coord_c\n"
        "pop  {r0-r3,r12,lr}\n"
        "mov  r0, r5\n"
        "mov  r1, r4\n"
        "ldr  r12, =0x63dee283\n"
        "blx  r12\n"
        "mov  r0, r5\n"
        "mov  r1, r4\n"
        "pop.w {r4,r5,r6,lr}\n"
        "ldr  r12, =0x63b133e9\n"
        "bx   r12\n"
        ".ltorg\n"
    );
}

static void record_seg(volatile uint32_t dst[9], volatile uint32_t *flag, const uint32_t *seg)
{
    unsigned i;
    if (!seg)
        return;
    for (i = 0u; i < 9u; i++)
        dst[i] = seg[i];
    *flag = 1u;
}

static void record_native_gamma(const uint32_t *native)
{
    unsigned i;
    if (!native)
        return;
    for (i = 0u; i < 96u; i++)
        a7r4_obs_preview_native[i] = native[i];
    a7r4_obs_preview_nat_ok = 1u;
}

static int seg_eq9(const uint32_t *segment, const uint32_t ref[9])
{
    unsigned i;
    for (i = 0u; i < 9u; i++) {
        if (segment[i] != ref[i])
            return 0;
    }
    return 1;
}

static int known_segments(const uint32_t *segment)
{
    unsigned r;
    unsigned n_segs = (unsigned)(sizeof(A7R4_KNOWN_SEGS) / sizeof(A7R4_KNOWN_SEGS[0]));
    if (!segment)
        return 0;
    for (r = 0u; r < n_segs; r++) {
        if (seg_eq9(segment, A7R4_KNOWN_SEGS[r]))
            return 1;
    }
    return 0;
}

/* R4: only explicit Rec.709 / HLG / Cine-log axis vectors are classified as
 * non-standard picture profiles; every other axis vector falls back to
 * CS_STD so the LUT still applies on A7R4 Creative Style tables whose
 * exponent vectors are not identical to the A7R3 reference list. */
static uint32_t classify_gamma_profile(const uint32_t *segment, const uint32_t *native)
{
    static const uint32_t seg_rec709[9] = { 2u, 2u, 4u, 3u, 4u, 3u, 4u, 4u, 3u };
    static const uint32_t seg_cine_log[9] = { 3u, 3u, 4u, 4u, 3u, 3u, 4u, 3u, 3u };
    static const uint32_t seg_hlg[9] = { 3u, 4u, 4u, 3u, 3u, 3u, 4u, 3u, 3u };

    if (!segment)
        return A7R4_GAMMA_PROF_UNKNOWN;
    if (known_segments(segment))
        return A7R4_GAMMA_PROF_CS_STD;
    if (seg_eq9(segment, seg_rec709))
        return A7R4_GAMMA_PROF_REC709;
    if (seg_eq9(segment, seg_hlg))
        return A7R4_GAMMA_PROF_HLG;
    if (seg_eq9(segment, seg_cine_log)) {
        if (!native)
            return A7R4_GAMMA_PROF_UNKNOWN;
        if (native[0] >= 58u && native[15] >= 300u && native[95] <= 845u)
            return A7R4_GAMMA_PROF_SLOG3;
        if (native[15] >= 225u && native[47] >= 420u)
            return A7R4_GAMMA_PROF_SLOG2;
        return A7R4_GAMMA_PROF_CINE;
    }
    return A7R4_GAMMA_PROF_CS_STD;
}

/* ---- Hook 2: Photo (CAP) Gamma at GAMMA_SITE_VA (0x63e130f4 -> cave 0x639bf89c) ---- */
void photo_gamma_submit(const uint32_t *ordinates, const uint32_t *segment,
                        void *context, uint32_t arg)
{
    A7r4LiveSnapshot live;
    a7r4_hook_calls[1]++;
    record_seg(a7r4_obs_photo_seg, &a7r4_obs_photo_ok, segment);
    if (segment) {
        uint32_t prof = classify_gamma_profile(segment, ordinates);
        a7r4_gamma_profile = prof;
        a7r4_pp_active = (prof != A7R4_GAMMA_PROF_CS_STD) ? 1u : 0u;
    }
    a7r4_read_snapshot(&live);
    a7r4_last_sampled[A7R4_HOOK_PHOTO_GAMMA] = live.generation;
    a7r4_lut_active_now = lut_allowed_in_current_mode(&live) ? 1u : 0u;
    if (gamma_can_apply(&live)) {
        a7r4_gamma_applied[1]++;
        if ((live.flags & A7R4_LUT_FLAG_GAMMA_REL) && ordinates) {
            uint16_t rel_t[177];
            const uint16_t *src_rel = (const uint16_t *)live.gamma;
            unsigned n_knots = (live.flags & A7R4_LUT_FLAG_GAMMA_REL177) ? 177u : 129u;
            unsigned i;
            a7r4_gamma_rel_hits[1]++;
            for (i = 0u; i < n_knots; i++)
                rel_t[i] = src_rel[i];
            for (i = 0u; i < 96u; i++) {
                live.gamma[i] = (live.flags & A7R4_LUT_FLAG_GAMMA_REL177)
                    ? eval_rel_gamma177(rel_t, ordinates[i])
                    : eval_rel_gamma129(rel_t, ordinates[i]);
            }
        }
        ordinates = live.gamma;
    } else if (live.sel && (live.mask & 4u)) {
        a7r4_gamma_bypassed[1]++;
    }
    ((void (*)(const uint32_t *, const uint32_t *, void *, uint32_t))(uintptr_t)GAMMA_APPLY_R4)(
        ordinates, segment, context, arg);
}

__attribute__((naked, noinline)) void photo_gamma_entry(void)
{
    __asm__ volatile(
        "push {r0, r1, r2, r3, r4, lr}\n"
        "bl photo_gamma_submit\n"
        "pop {r0, r1, r2, r3, r4, lr}\n"
        "bx lr\n"
    );
}

/* ---- Hook 3: 5x9x9 3D Color Grid adapter at GRID_VA (0x63dda724) ---- */
void grid_adapter_entry(uint8_t *dest, const uint8_t *compact)
{
    A7r4LiveSnapshot live;
    uint32_t native_ptr, pointer;
    uint8_t enabled;
    unsigned i;

    if (!dest || !compact)
        return;
    a7r4_hook_calls[3]++;
    for (i = 0u; i < 18u; i++)
        dest[i] = compact[0x99u + i];

    a7r4_read_snapshot(&live);
    a7r4_last_sampled[A7R4_HOOK_GRID] = live.generation;
    native_ptr = (uint32_t)compact[0xacu] |
                 ((uint32_t)compact[0xadu] << 8) |
                 ((uint32_t)compact[0xaeu] << 16) |
                 ((uint32_t)compact[0xafu] << 24);
    pointer = native_ptr;
    enabled = compact[0xb0u];
    a7r4_obs_grid_en = enabled;
    a7r4_obs_grid_ptr = native_ptr;
    if (lut_allowed_in_current_mode(&live) && (live.mask & 8u)) {
        pointer = (uint32_t)(uintptr_t)live.grid;
        enabled = 1u;
    } else if (live.restore_grid) {
        pointer = native_ptr ? native_ptr : (uint32_t)(uintptr_t)A7R4_ZERO_GRID_1620;
        enabled = 1u;
    }
    *(volatile uint32_t *)(dest + 0x14u) = pointer;
    dest[0x18u] = enabled;
}

/* ---- Hook 4: Preview Gamma at PGAMMA_VA (0x63e068cc) ---- */
void preview_gamma_copy(uint32_t *dest, const uint32_t *native)
{
    A7r4LiveSnapshot live;
    const uint32_t *seg = native ? (native + 96) : 0;
    unsigned i;

    a7r4_hook_calls[2]++;

    record_seg(a7r4_obs_preview_seg, &a7r4_obs_preview_ok, seg);
    if (seg) {
        uint32_t prof = classify_gamma_profile(seg, native);
        a7r4_gamma_profile = prof;
        a7r4_pp_active = (prof != A7R4_GAMMA_PROF_CS_STD) ? 1u : 0u;
    }
    if (native)
        record_native_gamma(native);
    a7r4_read_snapshot(&live);
    a7r4_last_sampled[A7R4_HOOK_PREVIEW_GAMMA] = live.generation;
    a7r4_lut_active_now = lut_allowed_in_current_mode(&live) ? 1u : 0u;
    if (gamma_can_apply(&live)) {
        a7r4_gamma_applied[0]++;
        if ((live.flags & A7R4_LUT_FLAG_GAMMA_REL) && native) {
            const uint16_t *rel = (const uint16_t *)live.gamma;
            a7r4_gamma_rel_hits[0]++;
            for (i = 0u; i < 96u; i++) {
                dest[i] = (live.flags & A7R4_LUT_FLAG_GAMMA_REL177)
                    ? eval_rel_gamma177(rel, native[i])
                    : eval_rel_gamma129(rel, native[i]);
            }
            return;
        }
        for (i = 0u; i < 96u; i++)
            dest[i] = live.gamma[i];
        return;
    }
    if (live.sel && (live.mask & 4u))
        a7r4_gamma_bypassed[0]++;
    if (native) {
        for (i = 0u; i < 96u; i++)
            dest[i] = native[i];
    }
}

/* R4A function 0x63e1d336: hook replaces 14 bytes at 0x63e1d36a
 *   mov r1,r4; mov.w r2,#0x180; str.w r0,[r7,#0x424]; add.w r0,r7,#0x27c
 * followed by blx memcpy (0x63e1d378) which preview_gamma_copy replaces.
 * Continue at 0x63e1d37c (after the memcpy). */
__attribute__((naked, noinline)) void preview_gamma_entry(void)
{
    __asm__ volatile(
        "str.w r0, [r7, #0x424]\n"
        "push {r0, r1, r2, r3, r12, lr}\n"
        "add.w r0, r7, #0x27c\n"
        "mov r1, r4\n"
        "bl preview_gamma_copy\n"
        "pop {r0, r1, r2, r3, r12, lr}\n"
        "ldr r12, =0x63e1d37d\n"
        "bx r12\n"
        ".ltorg\n"
    );
}