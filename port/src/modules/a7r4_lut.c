#include "a7r4_lut.h"
#include "a7r4_kmod.h"
#include "a7r3_sys.h"
#include "../../kmod/a7r4_fl4_abi.h"
#include "../../kmod/a7r4_fl4_data.h"

#define RAM_LOOK_BIN_PATH    "/tmp_bt/a7r4_looks.bin"
#define RAM_LOOK_ZPLOOK_PATH "/tmp_bt/a7r4_looks.zplook"
#define RAM_DIGEST_PATH      "/tmp_bt/a7r4_lut.dig"

/* Legacy ZVLOOK01 (.bin) bundle geometry */
#define ZVL_HEADER           20u
#define ZVL_ENTRY            2156u
#define ZVL_MAX_BYTES        (ZVL_HEADER + (unsigned)A7R4_LUT_MAX_DYN_LOOKS * ZVL_ENTRY + 4u)

/* ZPLOOK01 (.zplook) bundle geometry */
#define ZPL_HEADER           24u
#define ZPL_ENTRY            2604u
#define ZPL_MAX_BYTES        (ZPL_HEADER + A7R4_LUT_MAX_LOOKS_V2 * ZPL_ENTRY + 4u)

#define BUNDLE_BUF_CAP       172032u

#define FMT_NONE             0
#define FMT_ZVLOOK           1
#define FMT_ZPLOOK           2

/* Verified A7R4 v1.20 libInfraFsys.so + libInfraMediaCommon.so offsets */
#define FSYS_GET_DRV_FROM_PATH 0x00017199UL
#define FSYS_GET_DEV_MUTEX_ID  0x000170b9UL
#define FSYS_UNLOCK_DEVICE     0x000267c1UL
#define FSYS_GET_MOUNT_DRIVES  0x000187DDUL
#define FSYS_SET_CONTEXT       0x0002690dUL
#define FSYS_PRFILE_FSFIRST    0x000219B9UL
#define FSYS_PRFILE_FSNEXT     0x00021badUL
#define FSYS_PF2_FOPEN         0x0002e98dUL
#define FSYS_PF2_FREAD         0x0002ea39UL
#define FSYS_PF2_FCLOSE        0x0002e801UL

#define MC_TNTFS_OPENDIR       0x0001a2c1UL
#define MC_TNTFS_CLOSEDIR      0x0001a3c5UL
#define MC_TNTFS_READDIR       0x0001a481UL
#define MC_TNTFS_FOPEN         0x0001aa99UL
#define MC_TNTFS_FCLOSE        0x0001abc1UL
#define MC_TNTFS_FREAD         0x0001ac7dUL

typedef int      (*lut_fsys_get_drv_fn)(const char *path, void **out_drv);
typedef int      (*lut_fsys_get_mutex_fn)(void *dev_name);
typedef int      (*lut_fsys_unlock_dev_fn)(int mutex_id);
typedef unsigned (*lut_fsys_mount_drives_fn)(void);
typedef void     (*lut_fsys_set_ctx_fn)(void *ctx);
typedef int      (*lut_prfile_fsfirst_fn)(void *drv, const char *pat, unsigned attr, void *info);
typedef int      (*lut_prfile_fsnext_fn)(void *drv, void *info);
typedef void    *(*lut_pf2_fopen_fn)(const char *path, const char *mode);
typedef uint32_t (*lut_pf2_fread_fn)(void *buf, uint32_t sz, uint32_t cnt, void *fp);
typedef int      (*lut_pf2_fclose_fn)(void *fp);
typedef void    *(*lut_tntfs_opendir_fn)(const char *path);
typedef void    *(*lut_tntfs_readdir_fn)(void *dir);
typedef int      (*lut_tntfs_closedir_fn)(void *dir);
typedef void    *(*lut_tntfs_fopen_fn)(const char *path, const char *mode);
typedef int      (*lut_tntfs_fread_fn)(void *fp, void *buf, int len);
typedef int      (*lut_tntfs_fclose_fn)(void *fp);

struct lut_pack_desc {
    char label[32];
    char path[80];
    char pf_drive;
    uint8_t is_tmp;
    uint8_t is_tntfs;
    uint8_t is_zplook;
};

struct decoded_look_raw {
    uint32_t mask;
    uint32_t flags;
    uint32_t grid_enabled;
    int16_t  matrix[9];
    int16_t  coef[8];
    uint32_t gamma96[96];
    uint32_t grid1620[405];
    int      monochrome;
};

static int g_lut_installed;
static int g_lut_switch_on;   /* v17: 菜单开关「LUT 内核模块」是否打开（默认关） */
static int g_kmod_ready;
static int g_kmod_abi; /* 0=none, 1=legacy v1, 2=ping-pong v2 */
static uint32_t g_kmod_caps;
static int g_lut_mode = A7R4_LUT_MODE_RELATIVE;
static int g_bundle_fmt;
static int g_num_looks;
static uint32_t g_active_digest;

static int g_selected_idx;
static int g_selected_target;
static int g_strength_idx   = 9; /* 100% (index 9 in 10%..200%) */
static int g_contrast_idx   = 3; /* 0 */
static int g_sat_idx        = 3; /* 0 */
static int g_fade_idx       = 0; /* 0 */
static int g_highlights_idx = 3; /* 0 */
static int g_shadows_idx    = 3; /* 0 */

static int g_pack_count;
static int g_pack_selected = -1;
static struct lut_pack_desc g_packs[A7R4_LUT_MAX_PACKS];

static char g_look_names[A7R4_LUT_MAX_TOTAL][32];
static uint8_t g_bundle_buf[BUNDLE_BUF_CAP] __attribute__((aligned(16)));
static A7r4BankPacket g_bank __attribute__((aligned(16)));
static A7r4LookSlotPacket g_pkt __attribute__((aligned(16)));
static struct decoded_look_raw g_raw_tmp __attribute__((aligned(16)));
static uint8_t g_find_info[2112] __attribute__((aligned(16)));

static lut_fsys_get_drv_fn      g_fsys_get_drv;
static lut_fsys_get_mutex_fn    g_fsys_get_mutex;
static lut_fsys_unlock_dev_fn   g_fsys_unlock_dev;
static lut_fsys_mount_drives_fn g_fsys_mount_drives;
static lut_fsys_set_ctx_fn      g_fsys_set_ctx;
static lut_prfile_fsfirst_fn    g_prfile_fsfirst;
static lut_prfile_fsnext_fn     g_prfile_fsnext;
static lut_pf2_fopen_fn         g_pf2_fopen;
static lut_pf2_fread_fn         g_pf2_fread;
static lut_pf2_fclose_fn        g_pf2_fclose;
static lut_tntfs_opendir_fn     g_tntfs_opendir;
static lut_tntfs_readdir_fn     g_tntfs_readdir;
static lut_tntfs_closedir_fn    g_tntfs_closedir;
static lut_tntfs_fopen_fn       g_tntfs_fopen;
static lut_tntfs_fread_fn       g_tntfs_fread;
static lut_tntfs_fclose_fn      g_tntfs_fclose;

static void mem_copy_u8(void *dst, const void *src, unsigned n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    unsigned i;
    for (i = 0u; i < n; i++)
        d[i] = s[i];
}

static void mem_zero_u8(void *dst, unsigned n)
{
    uint8_t *d = (uint8_t *)dst;
    unsigned i;
    for (i = 0u; i < n; i++)
        d[i] = 0u;
}

static void str_copy_cap(char *dst, const char *src, unsigned cap)
{
    unsigned i = 0u;
    if (!cap)
        return;
    while (src && src[i] && i + 1u < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static char ascii_lo(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ends_with_ci(const char *s, const char *ext)
{
    unsigned slen = 0u, elen = 0u, i;
    if (!s || !ext)
        return 0;
    while (s[slen]) slen++;
    while (ext[elen]) elen++;
    if (slen < elen)
        return 0;
    for (i = 0u; i < elen; i++) {
        if (ascii_lo(s[slen - elen + i]) != ascii_lo(ext[i]))
            return 0;
    }
    return 1;
}

static int str_contains_ci(const char *hay, const char *needle)
{
    unsigned i;
    if (!hay || !needle || !needle[0])
        return 0;
    for (i = 0u; hay[i]; i++) {
        unsigned j = 0u;
        while (needle[j] && hay[i + j] && ascii_lo(hay[i + j]) == needle[j])
            j++;
        if (!needle[j])
            return 1;
    }
    return 0;
}

static int str_has_tok_ci(const char *s, const char *tok)
{
    unsigned i, tlen = 0u;
    if (!s || !tok || !tok[0])
        return 0;
    while (tok[tlen]) tlen++;
    for (i = 0u; s[i]; i++) {
        unsigned j = 0u;
        while (j < tlen && s[i + j] && ascii_lo(s[i + j]) == tok[j])
            j++;
        if (j == tlen) {
            int l_ok = (i == 0u) || s[i - 1u] == '-' || s[i - 1u] == '_' || s[i - 1u] == ' ';
            char rc = s[i + tlen];
            int r_ok = (rc == '\0') || rc == '-' || rc == '_' || rc == ' ';
            if (l_ok && r_ok)
                return 1;
        }
    }
    return 0;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint32_t ieee_crc32(const uint8_t *data, unsigned len)
{
    uint32_t crc = 0xffffffffu;
    unsigned i;
    for (i = 0u; i < len; i++) {
        unsigned b;
        crc ^= data[i];
        for (b = 0u; b < 8u; b++)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

static long kmod_write(unsigned fd, unsigned long buf_arg, unsigned long count)
{
    return a7r3_sys3(A7R3_SYS_WRITE, (long)fd, (long)buf_arg, (long)count);
}

static void probe_kmod_caps(void)
{
    if (g_kmod_abi == 2) {
        long caps = kmod_write(A7R4_LUT_FD_BANK, 0UL, A7R4_LUT_BANK_CMD_CAPS);
        g_kmod_caps = (caps > 0L) ? (uint32_t)caps : 0u;
    } else {
        g_kmod_caps = 0u;
    }
    if (!(g_kmod_caps & A7R4_LUT_CAP_GAMMA_REL))
        g_lut_mode = A7R4_LUT_MODE_CLASSIC;
    else if (g_lut_mode == A7R4_LUT_MODE_PP_LOG && !(g_kmod_caps & A7R4_LUT_CAP_PROF_MATCH))
        g_lut_mode = A7R4_LUT_MODE_PP_OVERLAY;
}

__attribute__((unused)) static int detect_kmod_abi(void)
{
    if (kmod_write(A7R4_LUT_FD_BANK, 0UL, A7R4_LUT_BANK_CMD_PROBE) == 0L)
        return 2;
    if (kmod_write(A7R4_LUT_FD_STAT, 0UL, 0UL) == 0L)
        return 1;
    return 0;
}

static int validate_entry_text(const uint8_t *src, unsigned size, char *short_name)
{
    unsigned i = 0u, used = 0u;
    while (i < size && src[i]) {
        uint8_t first = src[i];
        unsigned j;
        unsigned n = (first >= 0x20u && first < 0x7fu) ? 1u :
                     (first >= 0xc2u && first <= 0xdfu) ? 2u :
                     (first >= 0xe0u && first <= 0xefu) ? 3u :
                     (first >= 0xf0u && first <= 0xf4u) ? 4u : 0u;
        if (!n || i + n >= size)
            return -1;
        for (j = 1u; j < n; j++)
            if ((src[i + j] & 0xc0u) != 0x80u)
                return -1;
        if ((first == 0xe0u && src[i + 1] < 0xa0u) ||
            (first == 0xedu && src[i + 1] >= 0xa0u) ||
            (first == 0xf0u && src[i + 1] < 0x90u) ||
            (first == 0xf4u && src[i + 1] >= 0x90u))
            return -1;
        if (short_name && i + n <= 31u) {
            mem_copy_u8(short_name + i, src + i, n);
            used = i + n;
        }
        i += n;
    }
    if (!i || i == size)
        return -1;
    if (short_name)
        short_name[used] = '\0';
    for (; i < size; i++)
        if (src[i])
            return -1;
    return 0;
}

static int is_monochrome_look(const char *look_id, const int16_t mat[9])
{
    unsigned c;
    if (look_id && look_id[0]) {
        if (str_contains_ci(look_id, "mono") ||
            str_contains_ci(look_id, "sepia") ||
            str_has_tok_ci(look_id, "bw") ||
            str_has_tok_ci(look_id, "se"))
            return 1;
    }
    for (c = 0u; c < 3u; c++) {
        int32_t d01 = (int32_t)mat[c] - (int32_t)mat[3u + c];
        int32_t d12 = (int32_t)mat[3u + c] - (int32_t)mat[6u + c];
        if (d01 < 0) d01 = -d01;
        if (d12 < 0) d12 = -d12;
        if (d01 > 2 || d12 > 2)
            return 0;
    }
    return 1;
}

static void decode_zvlook_entry_pkt(const uint8_t *e, unsigned slot, A7r4LookSlotPacket *pkt)
{
    pkt->slot_idx = (uint32_t)slot;
    pkt->grid_enabled = rd_le32(e + 100u);
    pkt->pad0 = 0u;
    mem_copy_u8(pkt->matrix, e + 112u, (unsigned)sizeof(pkt->matrix));
    mem_copy_u8(pkt->coef, e + 132u, (unsigned)sizeof(pkt->coef));
    mem_copy_u8(pkt->gamma96, e + 148u, (unsigned)sizeof(pkt->gamma96));
    mem_copy_u8(pkt->grid1620, e + 532u, (unsigned)sizeof(pkt->grid1620));
}

static int decode_entry_raw(int fmt, const uint8_t *buf, unsigned idx, struct decoded_look_raw *raw)
{
    char look_id[33];
    unsigned j;

    if (fmt == FMT_ZVLOOK) {
        const uint8_t *e = buf + ZVL_HEADER + idx * ZVL_ENTRY;
        mem_copy_u8(look_id, e, 32u);
        look_id[32] = '\0';
        raw->mask = rd_le32(e + 96u) & 15u;
        raw->flags = 0u; /* ZVLOOK01 carries absolute matrices */
        raw->grid_enabled = rd_le32(e + 100u) ? 1u : 0u;
        mem_copy_u8(raw->matrix, e + 112u, (unsigned)sizeof(raw->matrix));
        mem_copy_u8(raw->coef, e + 132u, (unsigned)sizeof(raw->coef));
        mem_copy_u8(raw->gamma96, e + 148u, (unsigned)sizeof(raw->gamma96));
        mem_copy_u8(raw->grid1620, e + 532u, (unsigned)sizeof(raw->grid1620));
        raw->monochrome = is_monochrome_look(look_id, raw->matrix);
        return 0;
    }
    if (fmt == FMT_ZPLOOK) {
        const uint8_t *e = buf + ZPL_HEADER + idx * ZPL_ENTRY;
        uint32_t prev = 0u;
        mem_copy_u8(look_id, e, 32u);
        look_id[32] = '\0';
        raw->mask = rd_le32(e + 112u) & 15u;
        raw->flags = rd_le32(e + 116u) & (A7R4_LUT_FLAG_MATRIX_MUL | A7R4_LUT_TARGET_MASK);
        raw->grid_enabled = (raw->mask & 8u) ? 1u : 0u;
        mem_copy_u8(raw->matrix, e + 120u, (unsigned)sizeof(raw->matrix));
        mem_copy_u8(raw->coef, e + 156u, (unsigned)sizeof(raw->coef));
        for (j = 0u; j < 96u; j++) {
            uint32_t y16 = rd_le32(e + 2196u + j * 4u);
            uint32_t y10 = (y16 + 32u) >> 6;
            if (y10 > 1023u) y10 = 1023u;
            if (y10 < prev) y10 = prev;
            raw->gamma96[j] = y10;
            prev = y10;
        }
        mem_copy_u8(raw->grid1620, e + 192u, (unsigned)sizeof(raw->grid1620));
        raw->monochrome = is_monochrome_look(look_id, raw->matrix);
        return 0;
    }
    return -1;
}

static int parse_and_validate_bundle(const uint8_t *buf, unsigned len,
                                     int *out_fmt, int *out_count, uint32_t *out_digest,
                                     char names[A7R4_LUT_MAX_TOTAL][32])
{
    uint32_t count, digest;
    unsigned i;

    if (len >= ZPL_HEADER + 4u && len <= ZPL_MAX_BYTES &&
        a7r3_bytes_eq((const char *)buf, "ZPLOOK01", 8u)) {
        if (g_kmod_abi == 1)
            return -1;
        if (rd_le32(buf + 8u) != 1u || rd_le32(buf + 16u) != ZPL_ENTRY)
            return -1;
        count = rd_le32(buf + 12u);
        if (!count || count > A7R4_LUT_MAX_LOOKS_V2 ||
            len != ZPL_HEADER + count * ZPL_ENTRY + 4u)
            return -1;
        digest = rd_le32(buf + len - 4u);
        if (ieee_crc32(buf, len - 4u) != digest)
            return -1;

        str_copy_cap(names[0], "关闭", 32u);
        for (i = 0u; i < count; i++) {
            const uint8_t *e = buf + ZPL_HEADER + i * ZPL_ENTRY;
            unsigned j;
            if (ieee_crc32(e, ZPL_ENTRY - 4u) != rd_le32(e + ZPL_ENTRY - 4u))
                return -1;
            if (validate_entry_text(e, 32u, NULL) != 0 ||
                validate_entry_text(e + 32u, 64u, names[i + 1u]) != 0)
                return -1;
            if (decode_entry_raw(FMT_ZPLOOK, buf, i, &g_raw_tmp) != 0)
                return -1;
            if (!g_raw_tmp.mask)
                return -1;
            for (j = 0u; j < 9u; j++)
                if (g_raw_tmp.matrix[j] < -4096 || g_raw_tmp.matrix[j] > 4096)
                    return -1;
            for (j = 0u; j < 8u; j++)
                if (g_raw_tmp.coef[j] < (j < 4u ? -256 : 0) || g_raw_tmp.coef[j] > 255)
                    return -1;
            for (j = 0u; j < 405u; j++)
                if (g_raw_tmp.grid1620[j] & ~0x007f7f7fu)
                    return -1;
        }
        *out_fmt = FMT_ZPLOOK;
        *out_count = (int)count;
        *out_digest = digest;
        return 0;
    }

    if (len >= ZVL_HEADER + 4u && len <= ZVL_MAX_BYTES &&
        a7r3_bytes_eq((const char *)buf, "ZVLOOK01", 8u)) {
        if (rd_le32(buf + 8u) != 1u || rd_le32(buf + 16u) != ZVL_ENTRY)
            return -1;
        count = rd_le32(buf + 12u);
        if (!count || count > A7R4_LUT_MAX_DYN_LOOKS ||
            len != ZVL_HEADER + count * ZVL_ENTRY + 4u)
            return -1;
        if (g_kmod_abi == 1 && count > A7R4_LUT_VISIBLE_LOOKS)
            return -1;

        digest = rd_le32(buf + len - 4u);
        if (ieee_crc32(buf, len - 4u) != digest)
            return -1;

        str_copy_cap(names[0], "关闭", 32u);
        for (i = 0u; i < count; i++) {
            const uint8_t *e = buf + ZVL_HEADER + i * ZVL_ENTRY;
            unsigned j;
            if (ieee_crc32(e, ZVL_ENTRY - 4u) != rd_le32(e + ZVL_ENTRY - 4u))
                return -1;
            if (validate_entry_text(e, 32u, NULL) != 0 ||
                validate_entry_text(e + 32u, 64u, names[i + 1u]) != 0)
                return -1;
            if (!rd_le32(e + 96u) || rd_le32(e + 100u) > 1u ||
                e[110] || e[111] || e[130] || e[131])
                return -1;
            decode_zvlook_entry_pkt(e, i, &g_pkt);
            for (j = 0u; j < 9u; j++)
                if (g_pkt.matrix[j] < -4096 || g_pkt.matrix[j] > 4096)
                    return -1;
            for (j = 0u; j < 8u; j++)
                if (g_pkt.coef[j] < (j < 4u ? -256 : 0) || g_pkt.coef[j] > 255)
                    return -1;
            for (j = 0u; j < 96u; j++)
                if (g_pkt.gamma96[j] > 1023u || (j && g_pkt.gamma96[j] < g_pkt.gamma96[j - 1u]))
                    return -1;
            for (j = 0u; j < 405u; j++)
                if ((g_pkt.grid1620[j] & ~0x007f7f7fu) || (!g_pkt.grid_enabled && g_pkt.grid1620[j]))
                    return -1;
        }
        *out_fmt = FMT_ZVLOOK;
        *out_count = (int)count;
        *out_digest = digest;
        return 0;
    }

    return -1;
}

static uint32_t u32_div_round(uint32_t num, uint32_t den)
{
    uint32_t q = 0u, r = 0u, n;
    int bit;
    if (den == 0u)
        return 0u;
    n = num + (den >> 1);
    for (bit = 31; bit >= 0; bit--) {
        r = (r << 1) | ((n >> (unsigned)bit) & 1u);
        if (r >= den) {
            r -= den;
            q |= (1u << (unsigned)bit);
        }
    }
    return q;
}

static int interp_signed(int y0, int x_off, int x_span, int dy)
{
    uint32_t mag = (dy < 0) ? (uint32_t)(-dy) : (uint32_t)dy;
    uint32_t step = u32_div_round((uint32_t)x_off * mag, (uint32_t)x_span);
    return y0 + ((dy < 0) ? -(int)step : (int)step);
}

static int eval_look_rel_x(const uint32_t gamma96[96], int x)
{
    int y0 = 2 * (int)gamma96[0] - (int)gamma96[1];
    int s0 = (int)A7R4_STOCK_GAMMA[0];
    unsigned j;

    if (y0 < 0)
        y0 = 0;
    else if (y0 > (int)gamma96[0])
        y0 = (int)gamma96[0];

    if (x <= 0)
        return y0;
    if (x <= s0)
        return interp_signed(y0, x, s0, (int)gamma96[0] - y0);

    for (j = 1u; j < 80u; j++) {
        int sx0 = (int)A7R4_STOCK_GAMMA[j - 1u];
        int sx1 = (int)A7R4_STOCK_GAMMA[j];
        if (x <= sx1 && sx1 > sx0)
            return interp_signed((int)gamma96[j - 1u], x - sx0, sx1 - sx0,
                                 (int)gamma96[j] - (int)gamma96[j - 1u]);
    }
    return (int)gamma96[79];
}

static int eval_target_baseline(uint32_t target, unsigned idx)
{
    static const uint8_t knots[9] = { 0u, 15u, 31u, 47u, 63u, 71u, 79u, 87u, 95u };
    static const uint16_t tbl_slog2[9] = { 38u, 269u, 366u, 471u, 692u, 805u, 871u, 918u, 918u };
    static const uint16_t tbl_slog3[9] = { 84u, 336u, 412u, 489u, 646u, 724u, 770u, 803u, 803u };
    static const uint16_t tbl_hlg[9]   = { 15u,  77u, 176u, 267u, 571u, 716u, 796u, 850u, 850u };
    const uint16_t *tbl;
    unsigned k;

    if (target == A7R4_LUT_TARGET_SLOG2)
        tbl = tbl_slog2;
    else if (target == A7R4_LUT_TARGET_SLOG3)
        tbl = tbl_slog3;
    else if (target == A7R4_LUT_TARGET_HLG)
        tbl = tbl_hlg;
    else
        return (int)A7R4_STOCK_GAMMA[idx];

    if (idx >= 95u)
        return (int)tbl[8];
    for (k = 1u; k < 9u; k++) {
        if (idx <= (unsigned)knots[k]) {
            int k0 = (int)knots[k - 1u];
            int k1 = (int)knots[k];
            return interp_signed((int)tbl[k - 1u], (int)idx - k0, k1 - k0,
                                 (int)tbl[k] - (int)tbl[k - 1u]);
        }
    }
    return (int)tbl[8];
}

static inline int scale_s7(int v, int s_q10)
{
    static const uint8_t soft_s7_tbl[64] = {
        48u, 49u, 50u, 51u, 51u, 52u, 52u, 53u,
        53u, 54u, 54u, 54u, 55u, 55u, 55u, 56u,
        56u, 56u, 56u, 56u, 57u, 57u, 57u, 57u,
        57u, 57u, 58u, 58u, 58u, 58u, 58u, 58u,
        58u, 58u, 58u, 59u, 59u, 59u, 59u, 59u,
        59u, 59u, 59u, 59u, 59u, 59u, 59u, 59u,
        59u, 59u, 60u, 60u, 60u, 60u, 60u, 60u,
        60u, 60u, 60u, 60u, 60u, 60u, 60u, 60u
    };
    int mag = (v < 0) ? -v : v;
    int sc = (mag * s_q10 + 512) >> 10;
    int res;

    if (s_q10 > 1024 && sc > 48) {
        int e = sc - 48;
        sc = (e < 64) ? (int)soft_s7_tbl[e] : 62;
    }
    res = (v < 0) ? -sc : sc;
    if (res < -64)
        return -64;
    if (res > 63)
        return 63;
    return res;
}

static void build_bank_packet(const struct decoded_look_raw *raw, uint32_t sel, A7r4BankPacket *pkt)
{
    static const int8_t lvl7[7] = { -6, -4, -2, 0, 2, 4, 6 };
    static const int16_t eye[9] = { 1024, 0, 0, 0, 1024, 0, 0, 0, 1024 };
    static const int16_t stock_mat[9] = { 1141, -205, 88, -52, 1229, -154, 70, -225, 1179 };
    static const int weights[3] = { 306, 601, 117 };
    const int16_t *base_mat_ref;

    int ti = g_strength_idx;
    int ci = g_contrast_idx;
    int si = g_sat_idx;
    int fi = g_fade_idx;
    int hi = g_highlights_idx;
    int wi = g_shadows_idx;
    int blend, contrast, sat, hl, sh, low, high, gain;
    int use_rel, use_rel177, use_pp, allow_log;
    int has_mat, has_gamma, sat_on_stock;
    uint32_t adj_bits;
    uint32_t target;
    unsigned int floor_v, i, row, col, k;
    int raw_sum[3];
    int matrix[9];
    uint32_t prev = 0u;

    if (ti < 0) ti = 0; else if (ti > 19) ti = 19;
    if (ci < 0) ci = 0; else if (ci > 6)  ci = 6;
    if (si < 0) si = 0; else if (si > 6)  si = 6;
    if (fi < 0) fi = 0; else if (fi > 9)  fi = 9;
    if (hi < 0) hi = 0; else if (hi > 6)  hi = 6;
    if (wi < 0) wi = 0; else if (wi > 6)  wi = 6;

    blend = (int)(((unsigned)(ti + 1) * 52429u + 256u) >> 9);
    contrast = lvl7[ci];
    sat      = raw->monochrome ? 0 : lvl7[si];
    hl       = lvl7[hi];
    sh       = lvl7[wi];
    low      = (contrast - sh) * 2;
    high     = (contrast + hl) * 2;
    floor_v  = (unsigned int)fi * 18u;

    has_mat  = (raw->mask & 1u) != 0u;
    has_gamma = (raw->mask & 4u) != 0u;
    /* Adjust sliders must work on every look: if the look itself does not
     * carry matrix/gamma components, extend the mask so the kernel applies
     * the adjusted stock matrix / stock curve. */
    adj_bits = 0u;
    if (sat != 0 && !has_mat)
        adj_bits |= 1u;
    if ((low != 0 || high != 0 || floor_v != 0u) && !has_gamma)
        adj_bits |= 4u;
    sat_on_stock = (sat != 0 && !has_mat) ? 1 : 0;

    target = (raw->flags & A7R4_LUT_TARGET_MASK) >> A7R4_LUT_TARGET_SHIFT;
    if (target != A7R4_LUT_TARGET_STD) {
        use_rel = 0;
        use_rel177 = 0;
        use_pp = 0;
        allow_log = (g_lut_mode == A7R4_LUT_MODE_PP_LOG) &&
                    ((g_kmod_caps & A7R4_LUT_CAP_PROF_MATCH) != 0u);
    } else {
        use_rel = (g_lut_mode != A7R4_LUT_MODE_CLASSIC) &&
                  ((g_kmod_caps & A7R4_LUT_CAP_GAMMA_REL) != 0u);
        use_rel177 = use_rel && ((g_kmod_caps & A7R4_LUT_CAP_GAMMA_REL177) != 0u);
        use_pp  = (g_lut_mode >= A7R4_LUT_MODE_PP_OVERLAY) && use_rel &&
                  ((g_kmod_caps & A7R4_LUT_CAP_PP_ALLOW) != 0u);
        allow_log = 0;
    }

    pkt->sel = sel;
    pkt->mask = (raw->mask | adj_bits) & 15u;
    pkt->flags = raw->flags |
                 (use_rel    ? A7R4_LUT_FLAG_GAMMA_REL    : 0u) |
                 (use_rel177 ? A7R4_LUT_FLAG_GAMMA_REL177 : 0u) |
                 (use_pp     ? A7R4_LUT_FLAG_PP_ALLOW     : 0u) |
                 (allow_log  ? A7R4_LUT_FLAG_LOG_MATCH    : 0u) |
                 (sat_on_stock ? A7R4_LUT_FLAG_MATRIX_MUL : 0u);
    pkt->grid_enabled = raw->grid_enabled ? 1u : 0u;
    pkt->pad0 = 0u;

    for (row = 0u; row < 3u; row++)
        raw_sum[row] = (int)raw->matrix[row * 3u] +
                       (int)raw->matrix[row * 3u + 1u] +
                       (int)raw->matrix[row * 3u + 2u];

    base_mat_ref = ((raw->flags & A7R4_LUT_FLAG_MATRIX_MUL) || target != A7R4_LUT_TARGET_STD)
                       ? eye : stock_mat;
    if (sat_on_stock) {
        /* Saturation-only relative matrix: kernel multiplies it with the
         * camera's live matrix, so the look's own color matrix is untouched. */
        for (i = 0u; i < 9u; i++)
            matrix[i] = (int)eye[i];
    } else {
        for (i = 0u; i < 9u; i++)
            matrix[i] = base_mat_ref[i] +
                        ((((has_mat ? (int)raw->matrix[i] : (int)base_mat_ref[i]) - base_mat_ref[i]) * blend + 512) >> 10);
    }

    if (blend > 1024 && has_mat && !sat_on_stock) {
        for (row = 0u; row < 3u; row++) {
            int cur_sum = matrix[row * 3u] + matrix[row * 3u + 1u] + matrix[row * 3u + 2u];
            if (raw_sum[row] > 256 && cur_sum > 256 && cur_sum != raw_sum[row]) {
                for (col = 0u; col < 3u; col++) {
                    int v = matrix[row * 3u + col];
                    uint32_t mag = (v < 0) ? (uint32_t)(-v) : (uint32_t)v;
                    uint32_t sc = u32_div_round(mag * (uint32_t)raw_sum[row], (uint32_t)cur_sum);
                    matrix[row * 3u + col] = (v < 0) ? -(int)sc : (int)sc;
                }
            }
        }
    }

    gain = 1024 + sat * 64;
    for (row = 0u; row < 3u; row++) {
        for (col = 0u; col < 3u; col++) {
            int acc = 0;
            for (k = 0u; k < 3u; k++) {
                int mix = ((1024 - gain) * weights[k]) >> 10;
                if (row == k)
                    mix += gain;
                acc += mix * matrix[k * 3u + col];
            }
            acc = (acc + 512) >> 10;
            if (acc > 4096) acc = 4096;
            else if (acc < -4096) acc = -4096;
            pkt->matrix[row * 3u + col] = (int16_t)acc;
        }
    }

    for (i = 0u; i < 8u; i++) {
        static const int16_t slog_scoef[8] = { -60, -24, -60, -24, 64, 64, 64, 64 };
        static const int16_t hlg_scoef[8]  = { -98, -10, -14, -13, 73, 62, 90, 74 };
        int neutral;
        int val;
        if (target == A7R4_LUT_TARGET_SLOG2 || target == A7R4_LUT_TARGET_SLOG3)
            neutral = (int)slog_scoef[i];
        else if (target == A7R4_LUT_TARGET_HLG)
            neutral = (int)hlg_scoef[i];
        else
            neutral = (i < 4u) ? 0 : 128;
        val = neutral + (((raw->coef[i] - neutral) * blend + 512) >> 10);
        if (i >= 4u) {
            val = (val * (1024 + sat * 48) + 512) >> 10;
            if (val < 0) val = 0;
            else if (val > 255) val = 255;
        } else {
            if (val < -256) val = -256;
            else if (val > 255) val = 255;
        }
        pkt->coef[i] = (int16_t)val;
    }

    if (use_rel) {
        uint16_t *rel = (uint16_t *)pkt->gamma96;
        unsigned int n_knots = use_rel177 ? 177u : 129u;
        mem_zero_u8(pkt->gamma96, (unsigned)sizeof(pkt->gamma96));
        for (i = 0u; i < n_knots; i++) {
            int x;
            int y_look;
            int xb;
            uint32_t y;
            if (!use_rel177) {
                x = (i == 128u) ? 1023 : (int)(i * 8u);
            } else if (i <= 64u) {
                x = (int)(i * 2u);
            } else if (i <= 96u) {
                x = (int)(128u + (i - 64u) * 4u);
            } else if (i <= 160u) {
                x = (int)(256u + (i - 96u) * 8u);
            } else if (i < 176u) {
                x = (int)(768u + (i - 160u) * 16u);
            } else {
                x = 1023;
            }
            y_look = has_gamma ? eval_look_rel_x(raw->gamma96, x) : x;
            xb = x + (((y_look - x) * blend + 512) >> 10);
            if (xb < 0) xb = 0; else if (xb > 1023) xb = 1023;
            y = a7r4_lut_tone_ordinate(xb, low, high, floor_v);
            if (y > 1023u) y = 1023u;
            if (y < prev) y = prev;
            rel[i] = (uint16_t)y;
            prev = y;
        }
    } else {
        for (i = 0u; i < 96u; i++) {
            int base = eval_target_baseline(target, i);
            int dst_v = has_gamma ? (int)raw->gamma96[i] : base;
            int x = base + (((dst_v - base) * blend + 512) >> 10);
            uint32_t y;
            if (x < 0) x = 0; else if (x > 1023) x = 1023;
            y = a7r4_lut_tone_ordinate(x, low, high, floor_v);
            if (y > 1023u) y = 1023u;
            if (y < prev) y = prev;
            pkt->gamma96[i] = y;
            prev = y;
        }
    }

    if (pkt->grid_enabled) {
        for (i = 0u; i < 405u; i++) {
            uint32_t w = raw->grid1620[i];
            int a = (int)((w >> 16) & 0x7Fu);
            int b = (int)((w >> 8) & 0x7Fu);
            int c = (int)(w & 0x7Fu);
            int as, bs, cs;
            if (a >= 64) a -= 128;
            if (b >= 64) b -= 128;
            if (c >= 64) c -= 128;
            as = scale_s7(a, blend);
            bs = scale_s7(b, blend);
            cs = scale_s7(c, blend);
            pkt->grid1620[i] = (((uint32_t)(as & 0x7Fu)) << 16) |
                               (((uint32_t)(bs & 0x7Fu)) << 8) |
                               ((uint32_t)(cs & 0x7Fu));
        }
    } else {
        mem_zero_u8(pkt->grid1620, (unsigned)sizeof(pkt->grid1620));
    }
}

static A7r4LookAdjust current_adjust_v1(void)
{
    static const int8_t lvl7[7] = { -6, -4, -2, 0, 2, 4, 6 };
    A7r4LookAdjust a;
    int ci = g_contrast_idx, si = g_sat_idx, fi = g_fade_idx;
    int hi = g_highlights_idx, wi = g_shadows_idx, ti = g_strength_idx;

    if (ci < 0) ci = 0; else if (ci > 6) ci = 6;
    if (si < 0) si = 0; else if (si > 6) si = 6;
    if (fi < 0) fi = 0; else if (fi > 9) fi = 9;
    if (hi < 0) hi = 0; else if (hi > 6) hi = 6;
    if (wi < 0) wi = 0; else if (wi > 6) wi = 6;
    if (ti < 0) ti = 0; else if (ti > 9) ti = 9; /* v1 kmod max strength10 = 10 */

    a.contrast   = lvl7[ci];
    a.saturation = lvl7[si];
    a.highlights = lvl7[hi];
    a.shadows    = lvl7[wi];
    a.fade       = (uint8_t)fi;
    a.strength10 = (uint8_t)(ti + 1);
    return a;
}

static void push_live_apply(void)
{
    int sel = g_selected_idx;
    if (!g_kmod_ready)
        return;
    if (sel < 0 || sel > g_num_looks)
        sel = 0;
    {
        int ci = g_contrast_idx, si = g_sat_idx, fi = g_fade_idx;
        int hi = g_highlights_idx, wi = g_shadows_idx, ti = g_strength_idx;
        unsigned long adj = (unsigned long)(ci & 15) |
                            ((unsigned long)(si & 15) << 4) |
                            ((unsigned long)(fi & 15) << 8) |
                            ((unsigned long)(hi & 15) << 12) |
                            ((unsigned long)(wi & 15) << 16) |
                            ((unsigned long)(ti & 31) << 20);
        a7r3_log_hex("LUTDBG_APPLY_ADJ=", adj);
        (void)ci; (void)si; (void)fi; (void)hi; (void)wi; (void)ti;
    }
    a7r3_log_hex("LUTDBG_APPLY_SEL=", (unsigned long)sel);

    if (g_kmod_abi == 2) {
        if (sel == 0) {
            g_selected_target = 0;
            kmod_write(A7R4_LUT_FD_BANK, 0UL, A7R4_LUT_BANK_CMD_OFF);
            return;
        }
        if (decode_entry_raw(g_bundle_fmt, g_bundle_buf, (unsigned)(sel - 1), &g_raw_tmp) != 0)
            return;
        g_selected_target = (int)((g_raw_tmp.flags & A7R4_LUT_TARGET_MASK) >> A7R4_LUT_TARGET_SHIFT);
        build_bank_packet(&g_raw_tmp, (uint32_t)sel, &g_bank);
        a7r3_log_str("LUTDBG_BANK_WRITE_IN\n");
        kmod_write(A7R4_LUT_FD_BANK, (unsigned long)(uintptr_t)&g_bank, sizeof(g_bank));
        a7r3_log_str("LUTDBG_BANK_WRITE_OUT\n");
        return;
    }

    g_selected_target = 0;
    if (g_kmod_abi == 1) {
        kmod_write(A7R4_LUT_FD_APPLY,
                   (unsigned long)a7r4_lut_pack_adjust(current_adjust_v1()),
                   (unsigned long)sel);
    }
}

static uint32_t read_saved_digest(void)
{
    uint32_t d = 0u;
    int fd = a7r3_open(RAM_DIGEST_PATH, A7R3_O_RDONLY, 0);
    if (fd >= 0) {
        if (a7r3_read(fd, &d, sizeof(d)) != (long)sizeof(d))
            d = 0u;
        a7r3_close(fd);
    }
    return d;
}

static void save_digest(uint32_t d)
{
    int fd = a7r3_open(RAM_DIGEST_PATH, A7R3_O_WRONLY | A7R3_O_CREAT | A7R3_O_TRUNC, 0644);
    if (fd >= 0) {
        a7r3_write(fd, &d, sizeof(d));
        a7r3_close(fd);
    }
}

static int upload_bundle_v1(const uint8_t *buf, int count, uint32_t digest)
{
    int hot = 0;
    unsigned i;
    long rc;

    if (kmod_write(A7R4_LUT_FD_CATALOG, digest, A7R4_LUT_CATALOG_MATCH) == 0L) {
        g_active_digest = digest;
        save_digest(digest);
        push_live_apply();
        return 0;
    }

    rc = kmod_write(A7R4_LUT_FD_CATALOG, 0UL, (unsigned long)count);
    if (rc == -16L) {
        uint32_t prev = g_active_digest ? g_active_digest : read_saved_digest();
        if (!prev)
            return -1;
        rc = kmod_write(A7R4_LUT_FD_CATALOG, prev,
                        A7R4_LUT_CATALOG_HOT_BEGIN + (unsigned long)count);
        if (rc != 0L)
            return -1;
        hot = 1;
    } else if (rc != 0L) {
        return -1;
    }

    for (i = 0u; i < (unsigned)count; i++) {
        decode_zvlook_entry_pkt(buf + ZVL_HEADER + i * ZVL_ENTRY, i, &g_pkt);
        if (kmod_write(A7R4_LUT_FD_LOAD, (unsigned long)(uintptr_t)&g_pkt, sizeof(g_pkt)) != 0L) {
            kmod_write(A7R4_LUT_FD_CATALOG, 0UL,
                       hot ? A7R4_LUT_CATALOG_HOT_ABORT : A7R4_LUT_CATALOG_ABORT);
            return -1;
        }
    }

    if (hot) {
        uint32_t packed = a7r4_lut_pack_adjust(current_adjust_v1());
        if (kmod_write(A7R4_LUT_FD_CATALOG, packed, A7R4_LUT_CATALOG_HOT_SEL) != 0L ||
            kmod_write(A7R4_LUT_FD_CATALOG, digest, A7R4_LUT_CATALOG_HOT_COMMIT) != 0L) {
            kmod_write(A7R4_LUT_FD_CATALOG, 0UL, A7R4_LUT_CATALOG_HOT_ABORT);
            return -1;
        }
    } else {
        if (kmod_write(A7R4_LUT_FD_CATALOG, digest, A7R4_LUT_CATALOG_COMMIT) != 0L) {
            kmod_write(A7R4_LUT_FD_CATALOG, 0UL, A7R4_LUT_CATALOG_ABORT);
            return -1;
        }
    }

    g_active_digest = digest;
    save_digest(digest);
    return 0;
}

static void lut_log_name(const char *tag, const char *name)
{
    char buf[120];
    int n = 0;
    if (tag) { while (*tag && n < 40) buf[n++] = *tag++; }
    if (name) { int k = 0; while (name[k] && n < 118) buf[n++] = name[k++]; }
    buf[n++] = '\n'; buf[n] = 0;
    a7r3_log_str(buf);
}

static int acquire_drive(char drive, void **out_drv, int *out_mutex, uint8_t *out_fs_type)
{
    char root_path[8];
    void *drv = NULL;
    int mutex_id;

    if (!g_fsys_get_drv || !g_fsys_get_mutex || !g_fsys_unlock_dev)
        return -1;
    root_path[0] = drive;
    root_path[1] = ':';
    root_path[2] = '\\';
    root_path[3] = '\0';

    if (g_fsys_get_drv(root_path, &drv) != 0 || !drv)
        return -1;
    /* A7R4 drv layout: dev name at +0xe1c, fs type at +0xde8; no +0x135c state check */
    mutex_id = g_fsys_get_mutex((uint8_t *)drv + 0xe1c);
    *out_fs_type = *((const uint8_t *)drv + 0xde8);
    *out_drv = drv;
    *out_mutex = mutex_id;
    return 0;
}

static int is_supported_ext(const char *fname, uint8_t *out_is_zpl, uint32_t *out_min, uint32_t *out_max)
{
    if (ends_with_ci(fname, ".zplook") || ends_with_ci(fname, ".zpl")) {
        if (g_kmod_abi == 1)
            return 0;
        *out_is_zpl = 1u;
        *out_min = ZPL_HEADER + ZPL_ENTRY + 4u;
        *out_max = ZPL_MAX_BYTES;
        return 1;
    }
    if (ends_with_ci(fname, ".bin")) {
        *out_is_zpl = 0u;
        *out_min = ZVL_HEADER + ZVL_ENTRY + 4u;
        *out_max = ZVL_MAX_BYTES;
        return 1;
    }
    return 0;
}

static void add_pack_candidate(const char *label, const char *path,
                               char pf_drive, uint8_t is_tmp, uint8_t is_tntfs, uint8_t is_zpl)
{
    int i;
    if (g_pack_count >= A7R4_LUT_MAX_PACKS)
        return;
    for (i = 0; i < g_pack_count; i++) {
        if (g_packs[i].is_tmp == is_tmp) {
            const char *a = g_packs[i].path;
            const char *b = path;
            unsigned k = 0u;
            while (a[k] && b[k] && ascii_lo(a[k]) == ascii_lo(b[k]))
                k++;
            if (!a[k] && !b[k])
                return;
        }
    }
    str_copy_cap(g_packs[g_pack_count].label, label, 32u);
    str_copy_cap(g_packs[g_pack_count].path, path, 80u);
    g_packs[g_pack_count].pf_drive = pf_drive;
    g_packs[g_pack_count].is_tmp = is_tmp;
    g_packs[g_pack_count].is_tntfs = is_tntfs;
    g_packs[g_pack_count].is_zplook = is_zpl;
    g_pack_count++;
}

static void scan_sd_dir_packs(char drive, const char *subdir)
{
    void *drv = NULL;
    int mutex_id = 0;
    uint8_t fs_type = 0u;
    char fpath[80];

    a7r3_log_hex("LUTDBG_SCAN_SD=", (unsigned long)(uint8_t)drive);
    if (acquire_drive(drive, &drv, &mutex_id, &fs_type) != 0) {
        a7r3_log_str("LUTDBG_ACQ_FAIL\n");
        return;
    }
    a7r3_log_hex("LUTDBG_ACQ_FS=", (unsigned long)fs_type);
    if (!a7r3_pm_readable(drv, 0xec0u)) {
        g_fsys_unlock_dev(mutex_id);
        return;
    }

    a7r3_log_hex("SDK_LUT_SC_DRV=",
                 ((unsigned long)(uint8_t)drive << 16) | (unsigned long)fs_type);
    lut_log_name("SDK_LUT_DEV=", (const char *)drv + 0xe1c);

    {
        const char *dev_name = (const char *)drv + 0xe1c;
        if (a7r3_pm_readable(dev_name, 11u) && a7r3_bytes_eq(dev_name, "/dev/nflash", 11u)) {
            g_fsys_unlock_dev(mutex_id);
            return;
        }
    }

    if (fs_type != 0x10u && g_prfile_fsfirst && g_prfile_fsnext) {
        char pf_main = *((const char *)drv + 0x0a);
        char trial[3];
        char pat[32];
        int ti, ntrials = 0, rc = -1;
        if (pf_main < 'A' || pf_main > 'Z')
            pf_main = drive;
        trial[ntrials++] = pf_main;
        if (pf_main >= 'A' && pf_main < 'Z')
            trial[ntrials++] = (char)(pf_main + 1);
        if (drive != pf_main)
            trial[ntrials++] = drive;

        for (ti = 0; ti < ntrials && g_pack_count < A7R4_LUT_MAX_PACKS; ti++) {
            char pf_used = trial[ti];
            int p = 0, matched = 0, nent = 0, sub_case = 0;
            for (sub_case = 0; sub_case < 2 && g_pack_count < A7R4_LUT_MAX_PACKS; sub_case++) {
            const char *sd = sub_case ? NULL : subdir;
            pat[p++] = pf_used;
            pat[p++] = ':';
            pat[p++] = '\\';
            if (sd) {
                unsigned i = 0u;
                while (sd[i] && p + 4 < (int)sizeof(pat))
                    pat[p++] = sd[i++];
            } else {
                unsigned i = 0u;
                while (subdir[i] && p + 4 < (int)sizeof(pat)) {
                    char ch = subdir[i++];
                    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                    pat[p++] = ch;
                }
            }
            pat[p++] = '\\'; pat[p++] = '*'; pat[p] = '\0';

            if (sub_case == 1 && matched > 0)
                break;
            if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                ((uint8_t *)drv)[0x254] = 0u;
            mem_zero_u8(g_find_info, (unsigned)sizeof(g_find_info));
            a7r3_log_str("LUTDBG_FSFIRST_IN\n");
            rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find_info);
            a7r3_log_str("LUTDBG_FSFIRST_OUT\n");
            a7r3_log_hex("SDK_LUT_SC_RC=",
                         ((unsigned long)(uint8_t)drive << 24) |
                         ((unsigned long)(uint8_t)pf_used << 16) |
                         ((unsigned long)sub_case << 12) |
                         ((unsigned long)rc & 0xfffu));
            while (rc == 0 && g_pack_count < A7R4_LUT_MAX_PACKS) {
                const char *fname = *(const char *const *)g_find_info;
                uint8_t fat_attr = g_find_info[0x26];
                uint32_t fsz = rd_le32(g_find_info + 0x08);
                uint8_t is_zpl = 0u;
                uint32_t min_sz = 0u, max_sz = 0u;
                nent++;
                if (nent <= 8 && fname && a7r3_pm_readable(fname, 1u))
                    lut_log_name("SDK_LUT_E=", fname);
                if (fname && a7r3_pm_readable(fname, 1u) && !(fat_attr & 0x10u) &&
                    fname[0] != '.' && is_supported_ext(fname, &is_zpl, &min_sz, &max_sz) &&
                    fsz >= min_sz && fsz <= max_sz) {
                    unsigned k = 0u;
                    fpath[k++] = pf_used; fpath[k++] = ':'; fpath[k++] = '\\';
                    if (sd) {
                        unsigned i = 0u;
                        while (sd[i] && k + 4u < (unsigned)sizeof(fpath))
                            fpath[k++] = sd[i++];
                    } else {
                        unsigned i = 0u;
                        while (subdir[i] && k + 4u < (unsigned)sizeof(fpath)) {
                            char ch = subdir[i++];
                            if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                            fpath[k++] = ch;
                        }
                    }
                    fpath[k++] = '\\';
                    str_copy_cap(fpath + k, fname, (unsigned)sizeof(fpath) - k);
                    add_pack_candidate(fname, fpath, drive, 0u, 0u, is_zpl);
                    matched++;
                }
                rc = g_prfile_fsnext(drv, g_find_info);
            }
            a7r3_log_hex("SDK_LUT_SC_N=",
                         ((unsigned long)(uint8_t)pf_used << 16) |
                         ((unsigned long)sub_case << 12) | ((unsigned long)nent & 0xfffu));
            if (matched > 0)
                break;
            } /* sub_case */
            if (matched > 0)
                break;
            /* keep fpath's drive letter in sync with the drive that matched for later reads */
        }

        /* Diagnostic: list card root once when LUT pack was not found */
        if (subdir[0] == 'L' && g_pack_count == 0 && ntrials > 0) {
            int ti2;
            for (ti2 = 0; ti2 < ntrials && ti2 < 2; ti2++) {
                char L = trial[ti2];
                int nent = 0;
                int k = 0;
                pat[k++] = L; pat[k++] = ':'; pat[k++] = '\\'; pat[k++] = '*'; pat[k] = '\0';
                if (a7r3_pm_writable((uint8_t *)drv + 0x254, 1u))
                    ((uint8_t *)drv)[0x254] = 0u;
                mem_zero_u8(g_find_info, (unsigned)sizeof(g_find_info));
                rc = g_prfile_fsfirst(drv, pat, 0x80u, g_find_info);
                a7r3_log_hex("SDK_LUT_ROOTRC=",
                             ((unsigned long)(uint8_t)drive << 24) |
                             ((unsigned long)ti2 << 16) | ((unsigned long)rc & 0xffu));
                while (rc == 0 && nent < 16) {
                    const char *fname = *(const char *const *)g_find_info;
                    uint8_t fat_attr = g_find_info[0x26];
                    nent++;
                    if (fname && a7r3_pm_readable(fname, 1u))
                        lut_log_name((fat_attr & 0x10u) ? "SDK_LUT_RD=" : "SDK_LUT_RF=", fname);
                    rc = g_prfile_fsnext(drv, g_find_info);
                }
            }
        }
    } else if (fs_type == 0x10u && g_tntfs_opendir && g_tntfs_readdir && g_tntfs_closedir) {
        void *dir;
        unsigned dlen = 0u, i = 0u;
        int sub_case = 0, nent = 0;
        for (sub_case = 0; sub_case < 2 && g_pack_count < A7R4_LUT_MAX_PACKS; sub_case++) {
            int before = g_pack_count;
            dlen = 0u;
            fpath[dlen++] = drive; fpath[dlen++] = ':'; fpath[dlen++] = '\\';
            i = 0u;
            while (subdir[i] && dlen + 2u < sizeof(fpath)) {
                char ch = subdir[i++];
                if (sub_case && ch >= 'A' && ch <= 'Z')
                    ch = (char)(ch + 32);
                fpath[dlen++] = ch;
            }
            fpath[dlen] = '\0';
            dir = g_tntfs_opendir(fpath);
            a7r3_log_hex("SDK_LUT_TN_RC=",
                         ((unsigned long)(uint8_t)drive << 24) |
                         ((unsigned long)sub_case << 16) |
                         ((unsigned long)fs_type << 8) |
                         (dir ? 0UL : 2UL));
            if (dir) {
                nent = 0;
                while (g_pack_count < A7R4_LUT_MAX_PACKS) {
                    const uint8_t *ent = (const uint8_t *)g_tntfs_readdir(dir);
                    uint8_t d_type, is_zpl = 0u;
                    uint32_t min_sz = 0u, max_sz = 0u;
                    const char *fname;
                    if (!ent || !a7r3_pm_readable(ent, 0x14u))
                        break;
                    d_type = ent[0x12];
                    fname = (const char *)(ent + 0x13);
                    nent++;
                    if (nent <= 8 && a7r3_pm_readable(fname, 1u))
                        lut_log_name("SDK_LUT_TE=", fname);
                    if (d_type != 4u && fname[0] != '\0' && fname[0] != '.' &&
                        is_supported_ext(fname, &is_zpl, &min_sz, &max_sz)) {
                        char full[80];
                        unsigned fi = 0u;
                        str_copy_cap(full, fpath, (unsigned)sizeof(full));
                        while (full[fi]) fi++;
                        if (fi + 2u < sizeof(full)) {
                            full[fi++] = '\\';
                            str_copy_cap(full + fi, fname, (unsigned)sizeof(full) - fi);
                        }
                        add_pack_candidate(fname, full, drive, 0u, 1u, is_zpl);
                    }
                }
                g_tntfs_closedir(dir);
            }
            a7r3_log_hex("SDK_LUT_TN_N=",
                         ((unsigned long)sub_case << 16) | ((unsigned long)nent & 0xfffu));
            if (g_pack_count > before)
                break;
        }
    }

    g_fsys_unlock_dev(mutex_id);
}

static void scan_all_packs(void)
{
    static const char *const dirs[2] = { "LUT", "ZVC" };
    g_pack_count = 0;
    a7r3_log_str("LUTDBG_SCAN_BEGIN\n");

    if (g_fsys_mount_drives) {
        unsigned drives = g_fsys_mount_drives();
        int d_idx;
        a7r3_log_hex("SDK_LUT_DRIVES=", (unsigned long)drives);
        if (drives == 0u)
            drives = 0x7u;
        for (d_idx = 0; d_idx < 26 && g_pack_count < A7R4_LUT_MAX_PACKS; d_idx++) {
            unsigned dir_i;
            if (!(drives & (1u << (unsigned)d_idx)))
                continue;
            for (dir_i = 0u; dir_i < 2u && g_pack_count < A7R4_LUT_MAX_PACKS; dir_i++)
                scan_sd_dir_packs((char)('A' + d_idx), dirs[dir_i]);
        }
    }

    a7r3_log_str("LUTDBG_SCAN_DIRS_DONE\n");
    if (g_kmod_abi != 1 && a7r3_file_exists(RAM_LOOK_ZPLOOK_PATH))
        add_pack_candidate("内置默认 (.zplook)", RAM_LOOK_ZPLOOK_PATH, 0, 1u, 0u, 1u);
    if (a7r3_file_exists(RAM_LOOK_BIN_PATH))
        add_pack_candidate("内置默认 (.bin)", RAM_LOOK_BIN_PATH, 0, 1u, 0u, 0u);
    a7r3_log_str("LUTDBG_SCAN_END\n");
}

static int read_pack_to_buf(const struct lut_pack_desc *pk, unsigned *out_len)
{
    unsigned total = 0u;

    if (pk->is_tmp) {
        int fd = a7r3_open(pk->path, A7R3_O_RDONLY, 0);
        if (fd < 0)
            return -1;
        while (total < BUNDLE_BUF_CAP) {
            long got = a7r3_read(fd, g_bundle_buf + total, BUNDLE_BUF_CAP - total);
            if (got <= 0)
                break;
            total += (unsigned)got;
        }
        a7r3_close(fd);
        *out_len = total;
        return (total >= ZVL_HEADER + 4u) ? 0 : -1;
    }

    {
        void *drv = NULL;
        int mutex_id = 0;
        uint8_t fs_type = 0u;
        if (acquire_drive(pk->pf_drive, &drv, &mutex_id, &fs_type) != 0)
            return -1;

        if (!pk->is_tntfs && fs_type != 0x10u && g_fsys_set_ctx &&
            g_pf2_fopen && g_pf2_fread && g_pf2_fclose) {
            /* A7R4: pf2 context pointer sits at drv+0x250, main drive letter at drv+0x0a */
            void *ctx = *(void *const *)((const uint8_t *)drv + 0x250);
            void *fp;
            char pf_path[80];
            char pf_letter = (pk->path[1] == ':') ? pk->path[0] : *((const char *)drv + 0x0a);
            if (pf_letter < 'A' || pf_letter > 'Z')
                pf_letter = pk->pf_drive;
            str_copy_cap(pf_path, pk->path, (unsigned)sizeof(pf_path));
            pf_path[0] = pf_letter;
            g_fsys_set_ctx(ctx);
            fp = g_pf2_fopen(pf_path, "r");
            if (fp) {
                while (total < BUNDLE_BUF_CAP) {
                    uint32_t got = g_pf2_fread(g_bundle_buf + total, 1u, BUNDLE_BUF_CAP - total, fp);
                    if (got == 0u)
                        break;
                    total += got;
                }
                g_pf2_fclose(fp);
            }
        } else if (pk->is_tntfs && fs_type == 0x10u &&
                   g_tntfs_fopen && g_tntfs_fread && g_tntfs_fclose) {
            void *fp = g_tntfs_fopen(pk->path, "rb");
            if (fp) {
                while (total < BUNDLE_BUF_CAP) {
                    int got = g_tntfs_fread(fp, g_bundle_buf + total, (int)(BUNDLE_BUF_CAP - total));
                    if (got <= 0)
                        break;
                    total += (unsigned)got;
                }
                g_tntfs_fclose(fp);
            }
        }
        g_fsys_unlock_dev(mutex_id);
    }

    *out_len = total;
    return (total >= ZVL_HEADER + 4u) ? 0 : -1;
}

static int activate_pack_index(int pack_idx)
{
    static char tmp_names[A7R4_LUT_MAX_TOTAL][32];
    unsigned len = 0u;
    int fmt = FMT_NONE, cnt = 0;
    uint32_t digest = 0u;
    unsigned i;

    if (!g_kmod_ready || pack_idx < 0 || pack_idx >= g_pack_count)
        return -1;
    a7r3_log_hex("LUTDBG_READ_PACK=", (unsigned long)(unsigned)pack_idx);
    if (read_pack_to_buf(&g_packs[pack_idx], &len) != 0) {
        a7r3_log_str("LUTDBG_READ_FAIL\n");
        a7r3_log_hex("SDK_LUT_RDFAIL=", (unsigned long)(unsigned)pack_idx);
        return -1;
    }
    a7r3_log_hex("LUTDBG_READ_LEN=", (unsigned long)len);
    if (parse_and_validate_bundle(g_bundle_buf, len, &fmt, &cnt, &digest, tmp_names) != 0) {
        a7r3_log_hex("SDK_LUT_PARSEFAIL=",
                     ((unsigned long)(unsigned)pack_idx << 24) | (len & 0xffffffUL));
        return -1;
    }

    if (g_kmod_abi == 1) {
        if (fmt != FMT_ZVLOOK || upload_bundle_v1(g_bundle_buf, cnt, digest) != 0)
            return -1;
    }

    for (i = 0u; i <= (unsigned)cnt; i++)
        str_copy_cap(g_look_names[i], tmp_names[i], 32u);
    g_bundle_fmt = fmt;
    g_num_looks = cnt;
    g_active_digest = digest;
    g_pack_selected = pack_idx;
    g_selected_idx = 0;
    push_live_apply();
    a7r3_log_hex("SDK_LUT_LOADED=",
                 ((unsigned long)(unsigned)cnt << 24) | (digest & 0xffffffUL));
    return cnt;
}

static int try_load_bundle_internal(int prefer_sd)
{
    int i, cnt;
    if (!g_kmod_ready)
        return -1;

    scan_all_packs();
    a7r3_log_hex("SDK_LUT_PACKS=", (unsigned long)(unsigned)g_pack_count);
    a7r3_log_str("LUTDBG_TRY_ACT\n");
    if (g_pack_count <= 0)
        return 0;

    if (!prefer_sd) {
        for (i = 0; i < g_pack_count; i++) {
            if (g_packs[i].is_tmp) {
                cnt = activate_pack_index(i);
                if (cnt > 0)
                    return cnt;
            }
        }
    }

    for (i = 0; i < g_pack_count; i++) {
        if (!g_packs[i].is_tmp && g_packs[i].is_zplook) {
            cnt = activate_pack_index(i);
            if (cnt > 0)
                return cnt;
        }
    }
    for (i = 0; i < g_pack_count; i++) {
        cnt = activate_pack_index(i);
        if (cnt > 0)
            return cnt;
    }
    return 0;
}

int a7r4_lut_install(void)
{
    unsigned long fsys_base, mc_base;

    if (g_lut_installed)
        return 0;

    str_copy_cap(g_look_names[0], "关闭", 32u);
    g_bundle_fmt = FMT_NONE;
    g_num_looks = 0;
    g_selected_idx = 0;
    g_pack_count = 0;
    g_pack_selected = -1;
#ifdef A7R4_LUT_SKIP_ENGINE
    /* Diagnostic: kernel module was loaded by a7r4_kmod.c; skip engine bring-up. */
    g_kmod_abi = 0;
    g_kmod_ready = 0;
#else
    g_kmod_abi = detect_kmod_abi();
    g_kmod_ready = (g_kmod_abi > 0);
#endif
    a7r3_log_hex("LUTDBG_ABI=", (unsigned long)g_kmod_abi);
    probe_kmod_caps();
    a7r3_log_hex("LUTDBG_CAPS=", (unsigned long)g_kmod_caps);

    fsys_base = a7r3_mod_base("/libInfraFsys.so");
    if (fsys_base) {
        g_fsys_get_drv      = (lut_fsys_get_drv_fn)(uintptr_t)(fsys_base + FSYS_GET_DRV_FROM_PATH);
        g_fsys_get_mutex    = (lut_fsys_get_mutex_fn)(uintptr_t)(fsys_base + FSYS_GET_DEV_MUTEX_ID);
        g_fsys_unlock_dev   = (lut_fsys_unlock_dev_fn)(uintptr_t)(fsys_base + FSYS_UNLOCK_DEVICE);
        g_fsys_mount_drives = (lut_fsys_mount_drives_fn)(uintptr_t)(fsys_base + FSYS_GET_MOUNT_DRIVES);
        g_fsys_set_ctx      = (lut_fsys_set_ctx_fn)(uintptr_t)(fsys_base + FSYS_SET_CONTEXT);
        g_prfile_fsfirst    = (lut_prfile_fsfirst_fn)(uintptr_t)(fsys_base + FSYS_PRFILE_FSFIRST);
        g_prfile_fsnext     = (lut_prfile_fsnext_fn)(uintptr_t)(fsys_base + FSYS_PRFILE_FSNEXT);
        g_pf2_fopen         = (lut_pf2_fopen_fn)(uintptr_t)(fsys_base + FSYS_PF2_FOPEN);
        g_pf2_fread         = (lut_pf2_fread_fn)(uintptr_t)(fsys_base + FSYS_PF2_FREAD);
        g_pf2_fclose        = (lut_pf2_fclose_fn)(uintptr_t)(fsys_base + FSYS_PF2_FCLOSE);
    }
    mc_base = a7r3_mod_base("/libInfraMediaCommon.so");
    if (mc_base) {
        g_tntfs_opendir  = (lut_tntfs_opendir_fn)(uintptr_t)(mc_base + MC_TNTFS_OPENDIR);
        g_tntfs_closedir = (lut_tntfs_closedir_fn)(uintptr_t)(mc_base + MC_TNTFS_CLOSEDIR);
        g_tntfs_readdir  = (lut_tntfs_readdir_fn)(uintptr_t)(mc_base + MC_TNTFS_READDIR);
        g_tntfs_fopen    = (lut_tntfs_fopen_fn)(uintptr_t)(mc_base + MC_TNTFS_FOPEN);
        g_tntfs_fclose   = (lut_tntfs_fclose_fn)(uintptr_t)(mc_base + MC_TNTFS_FCLOSE);
        g_tntfs_fread    = (lut_tntfs_fread_fn)(uintptr_t)(mc_base + MC_TNTFS_FREAD);
    }

    a7r3_log_str("LUTDBG_FSYS_OK\n");
    if (g_kmod_ready) {
        a7r3_log_str("LUTDBG_LOAD_BEGIN\n");
        try_load_bundle_internal(0);
        a7r3_log_str("LUTDBG_LOAD_END\n");
        push_live_apply();
        a7r3_log_str("LUTDBG_APPLY_END\n");
    }

    g_lut_installed = 1;
    a7r3_log_hex("SDK_LUT_ABI=", (unsigned long)(unsigned)g_kmod_abi);
    a7r3_log_hex("SDK_LUT_READY=",
                 ((unsigned long)(g_kmod_ready ? 1u : 0u) << 16) |
                 ((unsigned long)(unsigned)g_num_looks & 0xffffu));
    return 0;
}

void a7r4_lut_remove(void)
{
    if (!g_lut_installed)
        return;
    g_selected_idx = 0;
    if (g_kmod_ready) {
        if (g_kmod_abi == 2)
            kmod_write(A7R4_LUT_FD_BANK, 0UL, 1UL);
        else
            kmod_write(A7R4_LUT_FD_SEL, 0UL, 0UL);
    }
    g_lut_installed = 0;
    a7r3_log_hex("SDK_LUT_RESTORED=", 1UL);
}

void a7r4_lut_reset(void)
{
    g_selected_idx   = 0;
    g_strength_idx   = 9;
    g_contrast_idx   = 3;
    g_sat_idx        = 3;
    g_fade_idx       = 0;
    g_highlights_idx = 3;
    g_shadows_idx    = 3;
    g_lut_mode       = (g_kmod_caps & A7R4_LUT_CAP_GAMMA_REL)
                       ? A7R4_LUT_MODE_RELATIVE
                       : A7R4_LUT_MODE_CLASSIC;
    push_live_apply();
}

int a7r4_lut_get_enabled(void)
{
    return g_lut_switch_on ? 1 : 0;
}

void a7r4_lut_set_enabled(int on)
{
    if (on) {
        int krc;
        if (g_lut_switch_on)
            return;
        krc = a7r4_kmod_ensure_fl4();
        a7r3_log_hex("A7R4_LUTMOD_KMOD=", (unsigned long)krc);
        if (krc > 0) {
            if (g_lut_installed)
                a7r4_lut_remove();
            g_lut_switch_on = 1;
            a7r4_lut_install();
        }
    } else {
        if (g_lut_installed)
            a7r4_lut_remove();
        g_lut_switch_on = 0;
    }
    a7r3_log_hex("A7R4_LUTMOD=", (unsigned long)g_lut_switch_on);
}

int a7r4_lut_is_ready(void)
{
    if (!g_lut_installed)
        return 0;
#ifndef A7R4_LUT_SKIP_ENGINE
    if (!g_kmod_ready) {
        int abi = detect_kmod_abi();
        if (abi > 0) {
            g_kmod_abi = abi;
            g_kmod_ready = 1;
            probe_kmod_caps();
            try_load_bundle_internal(0);
        }
    }
#endif
    return g_kmod_ready;
}

int a7r4_lut_get_abi(void)
{
    return g_kmod_abi;
}

int a7r4_lut_get_caps(void)
{
    return (int)g_kmod_caps;
}

int a7r4_lut_get_mode(void)
{
    return g_lut_mode;
}

void a7r4_lut_set_mode(int mode)
{
    if (mode < 0 || mode >= A7R4_LUT_MODE_COUNT)
        mode = A7R4_LUT_MODE_CLASSIC;
    if (!(g_kmod_caps & A7R4_LUT_CAP_GAMMA_REL))
        mode = A7R4_LUT_MODE_CLASSIC;
    else if (mode == A7R4_LUT_MODE_PP_LOG && !(g_kmod_caps & A7R4_LUT_CAP_PROF_MATCH))
        mode = A7R4_LUT_MODE_PP_OVERLAY;
    g_lut_mode = mode;
    push_live_apply();
}

int a7r4_lut_get_pp_active(void)
{
    int st = a7r4_lut_get_live_status(NULL, NULL);
    if (st < 0)
        return 0;
    return ((uint32_t)st & 1u) ? 1 : 0;
}

int a7r4_lut_get_live_status(int *out_prof, int *out_active)
{
    long st;
    if (out_prof)
        *out_prof = 0;
    if (out_active)
        *out_active = 0;
    if (!g_kmod_ready || g_kmod_abi != 2)
        return -1;
    st = kmod_write(A7R4_LUT_FD_BANK, 0UL, A7R4_LUT_BANK_CMD_STATUS);
    if (st < 0L)
        return -1;
    if (out_prof) {
        if (g_kmod_caps & A7R4_LUT_CAP_PROF_MATCH)
            *out_prof = (int)(((uint32_t)st >> 4) & 7u);
        else
            *out_prof = ((uint32_t)st & 1u) ? (int)A7R4_GAMMA_PROF_UNKNOWN : 0;
    }
    if (out_active) {
        if (g_kmod_caps & A7R4_LUT_CAP_PROF_MATCH)
            *out_active = (((uint32_t)st & 0x80u) != 0u) ? 1 : 0;
        else
            *out_active = (g_selected_idx > 0 && (((uint32_t)st & 1u) == 0u || g_lut_mode >= A7R4_LUT_MODE_PP_OVERLAY)) ? 1 : 0;
    }
    return (int)st;
}

void a7r4_lut_debug_status_dump(void)
{
    if (!g_kmod_ready || g_kmod_abi != 2)
        return;
    (void)kmod_write(A7R4_LUT_FD_STAT, 0UL, 0UL);
}

int a7r4_lut_get_selected_target(void)
{
    return (g_selected_idx > 0) ? g_selected_target : 0;
}

int a7r4_lut_count(void)
{
    return 1 + g_num_looks;
}

const char *a7r4_lut_get_name(int idx)
{
    if (idx <= 0 || idx > g_num_looks)
        return "关闭";
    return g_look_names[idx][0] ? g_look_names[idx] : "LUT";
}

int a7r4_lut_get_selected(void) { return g_selected_idx; }

void a7r4_lut_select(int idx)
{
    if (idx < 0 || idx > g_num_looks)
        idx = 0;
    g_selected_idx = idx;
    push_live_apply();
    a7r3_log_hex("SDK_LUT_SEL=", (unsigned long)(unsigned)idx);
}

int a7r4_lut_get_strength(void) { return g_strength_idx; }

void a7r4_lut_set_strength(int idx)
{
    int max_i = (g_kmod_abi == 1) ? 9 : 19;
    if (idx < 0) idx = 0;
    if (idx > max_i) idx = max_i;
    g_strength_idx = idx;
    push_live_apply();
}

int a7r4_lut_get_contrast(void) { return g_contrast_idx; }

void a7r4_lut_set_contrast(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 6) idx = 6;
    g_contrast_idx = idx;
    push_live_apply();
}

int a7r4_lut_get_sat(void) { return g_sat_idx; }

void a7r4_lut_set_sat(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 6) idx = 6;
    g_sat_idx = idx;
    push_live_apply();
}

int a7r4_lut_get_fade(void) { return g_fade_idx; }

void a7r4_lut_set_fade(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 9) idx = 9;
    g_fade_idx = idx;
    push_live_apply();
}

int a7r4_lut_get_highlights(void) { return g_highlights_idx; }

void a7r4_lut_set_highlights(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 6) idx = 6;
    g_highlights_idx = idx;
    push_live_apply();
}

int a7r4_lut_get_shadows(void) { return g_shadows_idx; }

void a7r4_lut_set_shadows(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 6) idx = 6;
    g_shadows_idx = idx;
    push_live_apply();
}

int a7r4_lut_pack_count(void) { return g_pack_count; }

const char *a7r4_lut_pack_name(int idx)
{
    if (idx < 0 || idx >= g_pack_count)
        return "刷新LUT包";
    return g_packs[idx].label[0] ? g_packs[idx].label : "LUT包";
}

int a7r4_lut_pack_selected(void)
{
    return (g_pack_selected >= 0 && g_pack_selected < g_pack_count) ? g_pack_selected : 0;
}

int a7r4_lut_pack_select(int idx)
{
    int cnt;
    if (!a7r4_lut_is_ready())
        return -1;
    if (idx < 0 || idx >= g_pack_count)
        return a7r4_lut_rescan_sd_sync();
    cnt = activate_pack_index(idx);
    return (cnt >= 0) ? cnt : -1;
}

int a7r4_lut_rescan_sd_sync(void)
{
    if (!a7r4_lut_is_ready())
        return -1;
    return try_load_bundle_internal(1);
}
