/* Shared dynamic LUT ABI (0x7E57..0x7E61) between a7r4_fl4.ko and a7r4_lut.c. */
#ifndef A7R4_FL4_ABI_H
#define A7R4_FL4_ABI_H

#include <stddef.h>
#include <stdint.h>

#define A7R4_LUT_MAX_DYN_LOOKS  24
#define A7R4_LUT_VISIBLE_LOOKS  18u
#define A7R4_LUT_MAX_LOOKS_V2   64u
#define A7R4_LUT_ID_BYTES       32u
#define A7R4_LUT_NAME_BYTES     64u

#define A7R4_LUT_FD_SEL         0x7E57u
#define A7R4_LUT_FD_MASK        0x7E58u
#define A7R4_LUT_FD_STAT        0x7E59u
#define A7R4_LUT_FD_ADJ         0x7E5Au
#define A7R4_LUT_FD_TONE        0x7E5Bu
#define A7R4_LUT_FD_LOAD        0x7E5Cu
#define A7R4_LUT_FD_APPLY       0x7E5Du
#define A7R4_LUT_FD_CATALOG     0x7E5Eu
#define A7R4_LUT_FD_BULB14      0x7E5Fu
#define A7R4_LUT_FD_ASPECT43    0x7E60u
#define A7R4_LUT_FD_BANK        0x7E61u
#define A7R4_LUT_FD_VIDEO       0x7E62u
#define A7R4_LUT_FD_STAPLE      0x7E63u
#define A7R4_LUT_FD_LONGEXP     0x7E64u

#define A7R4_LUT_FLAG_MATRIX_MUL   (1u << 1)
#define A7R4_LUT_FLAG_GAMMA_REL    (1u << 2)
#define A7R4_LUT_FLAG_PP_ALLOW     (1u << 3)
#define A7R4_LUT_FLAG_LOG_MATCH    (1u << 4)
#define A7R4_LUT_FLAG_GAMMA_REL177 (1u << 5)

#define A7R4_LUT_TARGET_SHIFT    8u
#define A7R4_LUT_TARGET_MASK     (7u << A7R4_LUT_TARGET_SHIFT)
#define A7R4_LUT_TARGET_STD      0u
#define A7R4_LUT_TARGET_SLOG2    1u
#define A7R4_LUT_TARGET_SLOG3    2u
#define A7R4_LUT_TARGET_HLG      3u

#define A7R4_GAMMA_PROF_CS_STD   0u
#define A7R4_GAMMA_PROF_REC709   1u
#define A7R4_GAMMA_PROF_CINE     2u
#define A7R4_GAMMA_PROF_SLOG2    3u
#define A7R4_GAMMA_PROF_SLOG3    4u
#define A7R4_GAMMA_PROF_HLG      5u
#define A7R4_GAMMA_PROF_UNKNOWN  6u

#define A7R4_LUT_CAP_GAMMA_REL    (1u << 0)
#define A7R4_LUT_CAP_PP_ALLOW     (1u << 1)
#define A7R4_LUT_CAP_PROF_MATCH   (1u << 2)
#define A7R4_LUT_CAP_GAMMA_REL177 (1u << 3)

#define A7R4_LUT_BANK_CMD_PROBE  0u
#define A7R4_LUT_BANK_CMD_OFF    1u
#define A7R4_LUT_BANK_CMD_CAPS   2u
#define A7R4_LUT_BANK_CMD_STATUS 3u

#define A7R4_BULB14_CMD_OFF     0u
#define A7R4_BULB14_CMD_ON      1u
#define A7R4_BULB14_CMD_QUERY   2u

#define A7R4_ASPECT43_CMD_OFF   0u
#define A7R4_ASPECT43_CMD_ON    1u
#define A7R4_ASPECT43_CMD_QUERY 2u

#define A7R4_STAPLE_CMD_OFF     0u
#define A7R4_STAPLE_CMD_ON      1u
#define A7R4_STAPLE_CMD_QUERY   2u
#define A7R4_STAPLE_CMD_HITS    3u

#define A7R4_LEXP_KCMD_OFF       0u
#define A7R4_LEXP_KCMD_BLOCK_OFF 1u /* patches 0x638d1b94: skips body S2_OFF (release, msg[9]=0) */
#define A7R4_LEXP_KCMD_BLOCK_ON  2u /* patches 0x638d1c36: skips body S2_ON (press, msg[9]=1) */
#define A7R4_LEXP_KCMD_QUERY     3u

#define A7R4_VID_CMD_QUERY      0u
#define A7R4_VID_CMD_SET        1u
#define A7R4_VID_CMD_UNHOOK     2u
#define A7R4_VID_CMD_HEVC_STATE 3u /* query: 1 if last encoder config was converted to HEVC */
#define A7R4_VID_CMD_NR_QUERY   4u /* query: 0=clean unhooked, 1=NR hooked, <0=mismatch */

#define A7R4_VID_MAGIC          0x56494431u /* 'VID1' */
#define A7R4_VID_FLAG_ENABLED   (1u << 0)
#define A7R4_VID_FLAG_HEVC      (1u << 1) /* 4K H.264 -> H.265 (needs ENABLED hooks) */
#define A7R4_VID_FLAG_NR_MOV    (1u << 2) /* disable CAMNRMOV (Block 1) in movie ApiIdx {2,4,7} */
#define A7R4_VID_FLAG_NR_STL    (1u << 3) /* also disable CAMNRSTL (Block 2) in movie ApiIdx==2 */
#define A7R4_VID_FLAG_NR_MASK   (A7R4_VID_FLAG_NR_MOV | A7R4_VID_FLAG_NR_STL)
#define A7R4_VID_FLAG_CHROMA422 (1u << 4) /* H.264 High 4:2:2 (profile_idc=122, chroma=2) */
#define A7R4_VID_FLAG_BIT10     (1u << 5) /* 10-bit encoder container (bit_depth=1, requires CHROMA422) */

#define A7R4_VID_OS_OFF         0u
#define A7R4_VID_OS_AUTO        1u /* FF->4K, S35->5K */
#define A7R4_VID_OS_FF4K        2u
#define A7R4_VID_OS_S35_5K      3u

#define A7R4_VID_GOP_STOCK      0u
#define A7R4_VID_GOP_SHORT      1u
#define A7R4_VID_GOP_ULTRA      2u

typedef struct {
    uint32_t magic;        /* A7R4_VID_MAGIC */
    uint32_t flags;        /* bit0: A7R4_VID_FLAG_ENABLED */
    uint16_t bitrate_mbps; /* 0 = stock, else 60..260 */
    uint8_t  oversample;   /* A7R4_VID_OS_* */
    uint8_t  gop_mode;     /* A7R4_VID_GOP_* */
    uint32_t reserved;
} A7r4VideoConfig;

#define A7R4_LUT_CATALOG_COMMIT    0x100u
#define A7R4_LUT_CATALOG_ABORT     0x101u
#define A7R4_LUT_CATALOG_MATCH     0x102u
#define A7R4_LUT_CATALOG_HOT_BEGIN 0x200u /* + entry count; buf arg = old digest */
#define A7R4_LUT_CATALOG_HOT_SEL   0x240u /* + new slot; buf arg = packed adjust */
#define A7R4_LUT_CATALOG_HOT_COMMIT 0x260u
#define A7R4_LUT_CATALOG_HOT_ABORT  0x261u

typedef struct {
    uint32_t slot_idx;      /* 0..23 (maps to sel 1..24) */
    uint32_t grid_enabled;  /* 0 = identity zero grid, 1 = use grid1620 */
    int16_t  matrix[9];
    int16_t  coef[8];
    uint16_t pad0;
    uint32_t gamma96[96];
    uint32_t grid1620[405];
} A7r4LookSlotPacket;

typedef struct {
    int8_t  contrast;
    int8_t  saturation;
    int8_t  highlights;
    int8_t  shadows;
    uint8_t fade;
    uint8_t strength10;
} A7r4LookAdjust;

typedef struct {
    uint32_t sel;           /* 0 = OFF, 1..64 = active look */
    uint32_t mask;          /* bit0=mat, bit1=coef, bit2=gamma, bit3=grid */
    uint32_t flags;         /* bit1 = A7R4_LUT_FLAG_MATRIX_MUL */
    uint32_t grid_enabled;  /* 0 = zero identity grid, 1 = use grid1620 */
    int16_t  matrix[9];
    int16_t  coef[8];
    uint16_t pad0;
    uint32_t gamma96[96];
    uint32_t grid1620[405];
} A7r4BankPacket;

typedef struct {
    uint32_t generation;
    uint32_t sel;
    uint32_t mask;
    uint32_t flags;
    uint32_t strength10;
    uint32_t restore_grid;
    int32_t  tone_low;
    int32_t  tone_high;
    uint32_t fade_floor;
    int16_t  matrix[9];
    int16_t  coef[8];
    uint16_t pad;
    uint32_t gamma[96];
    const uint32_t *grid;
} A7r4LiveSnapshot;

enum A7r4Fl4Hook {
    A7R4_HOOK_COORD = 0,
    A7R4_HOOK_PHOTO_GAMMA,
    A7R4_HOOK_PREVIEW_GAMMA,
    A7R4_HOOK_GRID,
    A7R4_HOOK_COUNT
};

static inline int a7r4_lut_adjust_valid(A7r4LookAdjust a)
{
    return a.contrast >= -9 && a.contrast <= 9 &&
           a.saturation >= -9 && a.saturation <= 9 &&
           a.highlights >= -9 && a.highlights <= 9 &&
           a.shadows >= -9 && a.shadows <= 9 &&
           a.fade <= 9 && a.strength10 >= 1 && a.strength10 <= 20;
}

/* Packed scalar in the write buf argument; kernel never dereferences it for FD_APPLY. */
static inline uint32_t a7r4_lut_pack_adjust(A7r4LookAdjust a)
{
    return (uint32_t)(a.contrast + 9) |
           ((uint32_t)(a.saturation + 9) << 5) |
           ((uint32_t)(a.highlights + 9) << 10) |
           ((uint32_t)(a.shadows + 9) << 15) |
           ((uint32_t)a.fade << 20) |
           ((uint32_t)a.strength10 << 24);
}

static inline A7r4LookAdjust a7r4_lut_unpack_adjust(uint32_t bits)
{
    A7r4LookAdjust a;
    a.contrast   = (int8_t)((int)(bits & 31u) - 9);
    a.saturation = (int8_t)((int)((bits >> 5) & 31u) - 9);
    a.highlights = (int8_t)((int)((bits >> 10) & 31u) - 9);
    a.shadows    = (int8_t)((int)((bits >> 15) & 31u) - 9);
    a.fade       = (uint8_t)((bits >> 20) & 15u);
    a.strength10 = (uint8_t)((bits >> 24) & 15u);
    return a;
}

/* Alter 10-bit output ordinates without changing the native 9-segment input axis. */
static inline uint32_t a7r4_lut_tone_ordinate(int x, int low, int high, uint32_t floor)
{
    int y = (x < 471) ? (x - ((low * ((x * (471 - x)) >> 8)) >> 4))
                      : (x + ((high * (((x - 471) * (1023 - x)) >> 8)) >> 4));
    uint32_t n;
    if (y < 0)
        y = 0;
    else if (y > 1023)
        y = 1023;
    n = (uint32_t)y * (1023u - floor) + 511u;
    /* Exact division by 1023 over this numerator range */
    return floor + ((n + 1u + (n >> 10)) >> 10);
}

_Static_assert(sizeof(A7r4LookSlotPacket) == 2048, "slot packet size");
_Static_assert(sizeof(A7r4BankPacket) == 2056, "bank packet size");
_Static_assert(offsetof(A7r4LookSlotPacket, coef) == 26, "slot coef offset");
_Static_assert(offsetof(A7r4LookSlotPacket, gamma96) == 44, "slot gamma offset");
_Static_assert(offsetof(A7r4LookSlotPacket, grid1620) == 428, "slot grid offset");
_Static_assert(sizeof(A7r4LookAdjust) == 6, "adjust layout");
_Static_assert(sizeof(A7r4VideoConfig) == 16, "video config size");

#endif /* A7R4_FL4_ABI_H */
