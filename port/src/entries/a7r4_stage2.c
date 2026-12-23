/*
 * a7r4_stage2.c — Sony ILCE-7RM4 (FW 1.20) 扩展菜单移植 · 阶段 2a
 *   = 阶段 1（快门音效） + native_tab7（第 7 个原生标签页"拓展菜单"）
 *   frame_mask / gesture / menu_touch / dual_hud 为真实实现；pb_focus 暂用桩
 *
 * 功能：
 *   1) 锚点自检：把静态分析得到的 A7R4 vtable 槽 / GOT 值在真机内存里逐项核对并写日志
 *      (/tmp_bt/a7r4_addon.log)，全部通过/失败项都记录，绝不盲目改内存。
 *   2) 若关键锚点通过：安装【快门音效 shuntter_sfx】模块（自包含、不依赖 framebuffer /
 *      7 号标签页菜单），并默认设为 BOTH 模式 + 播放一次预览音。
 *
 * 安全：所有改动都在 RAM 内；自检不通过则不安装任何 hook。重启相机即恢复。
 */
#include "a7r3_sys.h"
#include "a7r3_input.h"
#include "a7r3_shutter_sfx.h"
#include "a7r3_native_tab7.h"
#include "a7r3_frame_mask.h"
#include "a7r3_gesture.h"
#include "a7r3_menu_touch.h"
#include "a7r3_dual_hud.h"
#include "a7r4_pbctx.h"
#include "a7r3_pb_focus.h"
#include "a7r4_lut.h"
#include "a7r4_kmod.h"
#include "a7r4_focus_bracket.h"

#define A7R4_LOG_PATH "/tmp_bt/a7r4_addon.log"
#define A7R4_GATE_OFF "/tmp_bt/addon_off"
#define A7R4_GATE_QUIT "/tmp_bt/addon_quit"
#define A7R4_OPTS_PATH "/tmp_bt/a7r4_opts"

extern int a7r4_sfx_opt_parse;
extern int a7r4_sfx_opt_trigger;
extern int a7r4_sfx_opt_syssnd;
extern int a7r4_sfx_opt_sdscan;
extern int a7r4_sfx_opt_calib;
extern int a7r4_sfx_opt_adf;

extern int pthread_create(unsigned long *tid, const void *attr,
                          void *(*fn)(void *), void *arg)
    __attribute__((weak));

/* ---------- 自检表：vtable 槽内容必须等于 base + expect ---------- */
struct slot_check {
    const char *lib;      /* 库名后缀（a7r3_mod_base 用） */
    const char *name;     /* 日志名 */
    unsigned slot_off;    /* 槽地址（相对库基址） */
    unsigned expect_off;  /* 期望值（相对库基址，Thumb 奇地址） */
};

static const struct slot_check g_slot_checks[] = {
    /* libObj.so */
    { "libObj.so", "RECCNT_PARSE", 0x0139c418, 0x008e80bd },
    { "libObj.so", "SYSSND_STOP",   0x0137d4d0, 0x0030ee8d },
    { "libObj.so", "SYSSND_RESUME", 0x0137d4f0, 0x0030ed71 },
    { "libObj.so", "SYSSND_SUSPEND",0x0137d4f4, 0x0030ebc1 },
    /* viewUnified2.so : PAS_MenuListTab */
    { "viewUnified2.so", "MLT_UPDATE", 0x00a5261c, 0x006e2db9 },
    { "viewUnified2.so", "MLT_NAV",    0x00a52620, 0x006e2203 },
    { "viewUnified2.so", "MLT_CAT",    0x00a52624, 0x006e21bb },
    /* CategorizedItem / GroupedItem */
    { "viewUnified2.so", "CAT_UPD", 0x00a6345c, 0x0074bbc5 },
    { "viewUnified2.so", "CAT_NAV", 0x00a63460, 0x0074b179 },
    { "viewUnified2.so", "GRP_UPD", 0x00a55a54, 0x006f7d49 },
    { "viewUnified2.so", "GRP_NAV", 0x00a55a58, 0x006f7b1d },
    /* ViewSettingMenu */
    { "viewUnified2.so", "VS_D1", 0x009fa3c0, 0x00268a1d },
    { "viewUnified2.so", "VS_D0", 0x009fa3c4, 0x00268a89 },
    { "viewUnified2.so", "VS_EV", 0x009fa4c0, 0x002773f9 },
    /* ViewSinglePb */
    { "viewUnified2.so", "VSPB_D1",    0x009f1808, 0x00185929 },
    { "viewUnified2.so", "VSPB_D0",    0x009f180c, 0x00185981 },
    { "viewUnified2.so", "VSPB_OPEN",  0x009f18c4, 0x001914ed },
    { "viewUnified2.so", "VSPB_CLOSE", 0x009f18c8, 0x0019158f },
    { "viewUnified2.so", "VSPB_EXIT",  0x009f18d8, 0x00191c59 },
    { "viewUnified2.so", "VSPB_EV",    0x009f1908, 0x00192ee9 },
    { "viewUnified2.so", "VSPB_ACT",   0x009f1914, 0x00195651 },
    /* viewUnified7.so : ViewWhiteBalance */
    { "viewUnified7.so", "WB_D1", 0x00072ad0, 0x00056a31 },
    { "viewUnified7.so", "WB_D0", 0x00072ad4, 0x00056a79 },
    { "viewUnified7.so", "WB_EV", 0x00072bd0, 0x0005a1ad },
    /* libmpr.so : FeaCore */
    { "libmpr.so", "FEACORE_SENDCB", 0x00a5f6dc, 0x0052b0c1 },
};

/* ---------- 自检表：GOT 槽/全局指针，只检查非零并回显 ---------- */
struct ptr_check {
    const char *lib;
    const char *name;
    unsigned off;
};

static const struct ptr_check g_ptr_checks[] = {
    { "libObj.so", "GOT_TEXT_SETSTR",    0x013b14e8 },
    { "libObj.so", "GOT_PLAY_SINGLE",    0x013b22cc },
    { "libObj.so", "GOT_OBJMSG_GETID",   0x013b2b10 },
    { "libObj.so", "GOT_OBJMSG_GETPRM",  0x013b1f10 },
    { "libObj.so", "GOT_BACKUP_READ",    0x013b2b94 },
    { "libObj.so", "GOT_GET_RESID",      0x013b0fe0 },
    { "libObj.so", "GOT_REC_DTOR",       0x013b0f3c },
    { "libObj.so", "INFRATP_PTR",        0x014714d0 },
    { "libObj.so", "INFRAINPUT_PTR",     0x014714fc },
    { "viewUnified2.so", "VPTR_VIEW_SETTING", 0x009fa3a0 },
    { "viewUnified2.so", "VPTR_PROC_MGR",     0x009fde58 },
    { "viewUnified2.so", "POPUP_OPEN_GOT",    0x00a69e18 },
    { "viewUnified7.so", "VPTR_WB",           0x00072ab0 },
    { "libmpr.so",       "VPTR_FEACORE",      0x00a5f6c0 },
};

static unsigned long find_lib(const char *needle)
{
    unsigned long b = a7r3_mod_base(needle);
    if (!b) {
        /* 有些固件 maps 里路径名不同，尝试不带前导斜杠 */
        if (needle[0] == '/')
            b = a7r3_mod_base(needle + 1);
    }
    return b;
}

static int run_selftest(int *out_slot_ok, int *out_slot_total)
{
    static const char *const libs[] = {
        "viewUnified2.so", "viewUnified7.so", "libObj.so", "libmpr.so",
        "libBizFw.so", "libInfraFsys.so", "libInfraMediaCommon.so",
    };
    unsigned long bases[7];
    unsigned i, ok = 0, total = 0;
    int bad = 0;

    for (i = 0; i < 7u; i++) {
        bases[i] = find_lib(libs[i]);
        a7r3_log_str("A7R4_BASE ");
        a7r3_log_str(libs[i]);
        a7r3_log_str("=");
        a7r3_log_hex("", bases[i]);
    }

    a7r3_log_hex("A7R4_MAPS_LEN=", (unsigned long)a7r3_maps_last_len());
    a7r3_log_hex("A7R4_MAPS_TRUNC=", (unsigned long)a7r3_maps_was_truncated());

    for (i = 0; i < (unsigned)(sizeof(g_slot_checks) / sizeof(g_slot_checks[0])); i++) {
        const struct slot_check *c = &g_slot_checks[i];
        unsigned long b = find_lib(c->lib);
        unsigned long got = 0;
        if (!b) {
            a7r3_log_str("A7R4_CHK SKIP ");
            a7r3_log_str(c->name);
            a7r3_log_str(" lib_not_mapped\n");
            continue;
        }
        total++;
        if (a7r3_pm_readable((const void *)(uintptr_t)(b + c->slot_off), 4u))
            got = *(volatile unsigned long *)(uintptr_t)(b + c->slot_off);
        if (b && got == b + c->expect_off) {
            ok++;
            a7r3_log_str("A7R4_CHK OK   ");
            a7r3_log_str(c->name);
            a7r3_log_hex(" got=", got);
        } else {
            bad++;
            a7r3_log_str("A7R4_CHK BAD  ");
            a7r3_log_str(c->name);
            a7r3_log_hex(" got=", got);
            a7r3_log_hex(" want=", b + c->expect_off);
        }
    }

    for (i = 0; i < (unsigned)(sizeof(g_ptr_checks) / sizeof(g_ptr_checks[0])); i++) {
        const struct ptr_check *c = &g_ptr_checks[i];
        unsigned long b = find_lib(c->lib);
        unsigned long v = 0;
        if (b && a7r3_pm_readable((const void *)(uintptr_t)(b + c->off), 4u))
            v = *(volatile unsigned long *)(uintptr_t)(b + c->off);
        a7r3_log_str("A7R4_PTR ");
        a7r3_log_str(c->name);
        a7r3_log_hex("=", v);
    }

    a7r3_log_hex("A7R4_CHK_SLOT_OK=", ok);
    a7r3_log_hex("A7R4_CHK_SLOT_TOTAL=", total);
    if (out_slot_ok) *out_slot_ok = (int)ok;
    if (out_slot_total) *out_slot_total = (int)total;
    return bad;
}

static int opt_match(const char *tok, unsigned len, const char *key)
{
    unsigned i = 0;
    while (key[i] && i < len && tok[i] == key[i])
        i++;
    if (key[i] != 0)
        return 0;
    return (i == len) || (tok[i] == '=');
}

static int opt_val_int(const char *tok, unsigned len)
{
    unsigned i = 0;
    int v = 0;
    while (i < len && tok[i] != '=')
        i++;
    if (i < len)
        i++;
    while (i < len && tok[i] >= '0' && tok[i] <= '9') {
        v = v * 10 + (tok[i] - '0');
        i++;
    }
    return v;
}

/* v16: LUT 内核模块 fl4.ko 与 LUT 引擎默认不加载（实测它会导致相机偶发自动重启）；
 * 想试用 LUT 可在 /tmp_bt/a7r4_opts 里写 lut=1 重新开启。 */
static int a7r4_lut_enable = 0;

/* 读 /tmp_bt/a7r4_opts（空格/换行分隔的 key=val），缺省时保持保守默认值 */
static void load_opts(int *out_mode, int *out_preview, int *out_refresh,
                     int *out_sel, int *out_vol)
{
    char buf[256];
    int fd, n, i, start, len;

    *out_mode = A7R3_SFX_MODE_BOTH;
    *out_preview = 0;
    *out_refresh = 1;
    *out_sel = -1;
    *out_vol = -1;
    fd = a7r3_open(A7R4_OPTS_PATH, 0, 0);
    if (fd < 0)
        return;
    n = (int)a7r3_read(fd, buf, sizeof(buf) - 1u);
    a7r3_close(fd);
    if (n <= 0)
        return;
    buf[n] = 0;
    i = 0;
    while (i < n) {
        while (i < n && (buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\r' || buf[i] == '\t'))
            i++;
        start = i;
        while (i < n && !(buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\r' || buf[i] == '\t'))
            i++;
        len = i - start;
        if (len <= 0)
            continue;
        if (opt_match(buf + start, (unsigned)len, "parse"))
            a7r4_sfx_opt_parse = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "trigger"))
            a7r4_sfx_opt_trigger = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "syssnd"))
            a7r4_sfx_opt_syssnd = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "mode"))
            *out_mode = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "preview"))
            *out_preview = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "refresh"))
            *out_refresh = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "sdscan"))
            a7r4_sfx_opt_sdscan = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "calib"))
            a7r4_sfx_opt_calib = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "adf"))
            a7r4_sfx_opt_adf = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "sel"))
            *out_sel = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "vol"))
            *out_vol = opt_val_int(buf + start, (unsigned)len);
        else if (opt_match(buf + start, (unsigned)len, "lut"))
            a7r4_lut_enable = opt_val_int(buf + start, (unsigned)len);
    }
}


/* ===== Stage 2a: native 7th tab (native_tab7) ===== */
static int g_tab7_state; /* 0 = 未安装（待定锚点）, 1 = 已安装 */

/* 读 /tmp_bt/a7r4_opts 中 tab 相关开关（缺省全开 0x1f）：
 *   tabtext=0 / tabmgr=0 / tabroot=0 / tabplace=0 / tabpopup=0 各自关闭对应部分 */
static unsigned load_tab_opts(void)
{
    char buf[192];
    int fd, n, i, start, len;
    unsigned mask = 0x1fu;

    fd = a7r3_open(A7R4_OPTS_PATH, 0, 0);
    if (fd < 0)
        return mask;
    n = (int)a7r3_read(fd, buf, sizeof(buf) - 1u);
    a7r3_close(fd);
    if (n <= 0)
        return mask;
    buf[n] = 0;
    i = 0;
    while (i < n) {
        while (i < n && (buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\r' || buf[i] == '\t'))
            i++;
        start = i;
        while (i < n && !(buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\r' || buf[i] == '\t'))
            i++;
        len = i - start;
        if (len <= 0)
            continue;
        if (opt_match(buf + start, (unsigned)len, "tabtext")) {
            if (!opt_val_int(buf + start, (unsigned)len)) mask &= ~1u;
        } else if (opt_match(buf + start, (unsigned)len, "tabmgr")) {
            if (!opt_val_int(buf + start, (unsigned)len)) mask &= ~2u;
        } else if (opt_match(buf + start, (unsigned)len, "tabroot")) {
            if (!opt_val_int(buf + start, (unsigned)len)) mask &= ~4u;
        } else if (opt_match(buf + start, (unsigned)len, "tabplace")) {
            if (!opt_val_int(buf + start, (unsigned)len)) mask &= ~8u;
        } else if (opt_match(buf + start, (unsigned)len, "tabpopup")) {
            if (!opt_val_int(buf + start, (unsigned)len)) mask &= ~16u;
        }
    }
    return mask;
}

static void a7r4_tab7_try(int *out_installed_now)
{
    int rc;
    if (out_installed_now)
        *out_installed_now = 0;
    if (g_tab7_state != 0)
        return;
    if (!a7r3_native_tab7_probe())
        return;
    rc = a7r3_native_tab7_install();
    a7r3_log_hex("A7R4_TAB7_INSTALL_RC=", (unsigned long)rc);
    if (rc == 0) {
        g_tab7_state = 1;
        if (out_installed_now)
            *out_installed_now = 1;
    } else {
        /* 失败可能是菜单状态瞬时不对；下次周期再试 */
        a7r3_nanosleep_ms(800u);
    }
}

static void *a7r4_worker(void *arg)
{
    unsigned last_chk_ms = 0u;
    int slot_ok = 0, slot_total = 0;
    int bad;
    int rc, irc, prc, krc, lrc;
    int opt_mode, opt_preview, opt_refresh, opt_sel, opt_vol;

    (void)arg;

    a7r3_log_init(A7R4_LOG_PATH);
    a7r3_log_str("A7R4_ADDON_ALIVE stage2a\n");
    a7r3_maps_reload();

    bad = run_selftest(&slot_ok, &slot_total);
    a7r3_log_hex("A7R4_CHK_BAD=", (unsigned long)bad);

    if (bad == 0) {
        a7r3_log_str("A7R4_SELFTEST_PASS\n");
        load_opts(&opt_mode, &opt_preview, &opt_refresh, &opt_sel, &opt_vol);
        a7r3_log_hex("A7R4_OPT=",
                     ((unsigned long)(a7r4_sfx_opt_parse & 1) << 24) |
                     ((unsigned long)(a7r4_sfx_opt_trigger & 1) << 20) |
                     ((unsigned long)(a7r4_sfx_opt_syssnd & 1) << 16) |
                     ((unsigned long)(a7r4_sfx_opt_sdscan & 1) << 12) |
                     ((unsigned long)(a7r4_sfx_opt_calib & 1) << 8) |
                     ((unsigned long)(opt_refresh & 1) << 4) |
                     (unsigned long)(opt_preview & 1));
        a7r3_log_hex("A7R4_OPT_MODE=", (unsigned long)opt_mode);
        a7r3_log_hex("A7R4_OPT_PREVIEW=", (unsigned long)opt_preview);
        a7r3_log_hex("A7R4_OPT_REFRESH=", (unsigned long)opt_refresh);
        a7r3_log_hex("A7R4_OPT_ADF=", (unsigned long)a7r4_sfx_opt_adf);
        rc = a7r3_shutter_sfx_install();
        a7r3_log_hex("A7R4_SFX_INSTALL_RC=", (unsigned long)rc);
        if (rc == 0) {
            a7r3_shutter_sfx_set_mode(opt_mode);
            if (opt_vol >= 0)
                a7r3_shutter_sfx_set_volume(opt_vol);
            if (opt_refresh)
                a7r3_shutter_sfx_refresh_state();
            if (opt_sel > 0) {
                int waited = 0;
                while (a7r3_shutter_sfx_sd_count() == 0 && waited < 3000) {
                    a7r3_nanosleep_ms(100u);
                    waited += 100;
                }
                a7r3_shutter_sfx_select(opt_sel);
            } else if (opt_sel < 0 && a7r4_sfx_opt_sdscan) {
                /* 未指定 sel：等扫描结果，有 SD 音效则默认选第一个 */
                int waited = 0;
                while (a7r3_shutter_sfx_sd_count() == 0 && waited < 3000) {
                    a7r3_nanosleep_ms(100u);
                    waited += 100;
                }
                if (a7r3_shutter_sfx_sd_count() > 0) {
                    a7r3_shutter_sfx_select(1);
                    a7r3_log_hex("A7R4_SFX_AUTO_SEL=", 1UL);
                }
            }
            a7r3_log_hex("A7R4_SFX_SEL=", (unsigned long)a7r3_shutter_sfx_get_selected());
            /* frame_mask: live-view framing mask overlay (ACT_IconGridLine slots) */
            rc = a7r3_frame_mask_install();
            a7r3_log_hex("A7R4_MASK_RC=", (unsigned long)rc);
            if (rc == 0)
                a7r3_log_hex("A7R4_MASK_STYLE_NOW=", (unsigned long)a7r3_frame_mask_get_style());
            /* gesture: swipe page-turn + pinch zoom (needs input hooks + ViewSinglePb ctx) */
            irc = a7r3_input_install();
            a7r3_log_hex("A7R4_INPUT_RC=", (unsigned long)irc);
            prc = a7r4_pbctx_install();
            a7r3_log_hex("A7R4_PBCTX_RC=", (unsigned long)prc);
            /* pb_focus: playback AF reticle (FeaCore SendCallback + a7r4_fb overlay) */
            rc = a7r3_pb_focus_install();
            a7r3_log_hex("A7R4_PBFOCUS_RC=", (unsigned long)rc);
            a7r3_log_hex("A7R4_PBFOCUS_MODE=", (unsigned long)a7r3_pb_focus_get_mode());
            a7r3_gesture_install();
            a7r3_gesture_set_enabled(1);
            a7r3_log_hex("A7R4_GESTURE_ON=", (unsigned long)a7r3_gesture_get_enabled());
            /* dual_hud: level + histogram simultaneous overlay (embedded payload from A7R4 uxc) */
            rc = a7r3_dual_hud_install();
            a7r3_log_hex("A7R4_DUAL_RC=", (unsigned long)rc);
            if (rc == 0)
                a7r3_log_hex("A7R4_DUAL_PAYLOAD=", (unsigned long)a7r3_dual_hud_has_payload());
            /* menu_touch: native settings menu tap control (needs VSM/CAT/GRP/MLT hooks) */
            rc = a7r3_menu_touch_install();
            a7r3_log_hex("A7R4_MTOUCH_RC=", (unsigned long)rc);
            if (rc == 0) {
                a7r3_menu_touch_set_enabled(1);
                a7r3_log_hex("A7R4_MTOUCH_ON=", (unsigned long)a7r3_menu_touch_get_enabled());
            }
            if (opt_preview) {
                a7r3_nanosleep_ms(600u);
                a7r3_shutter_sfx_preview();
                a7r3_log_str("A7R4_SFX_PREVIEW_SENT\n");
            }
            /* LUT: load card kernel module a7r4_fl4.ko then the user-space LUT engine */
#ifdef A7R4_DIAG_NO_LUT
            (void)krc; (void)lrc;
            a7r3_log_str("A7R4_DIAG_NO_LUT=1\n");
#else
            if (a7r4_lut_enable) {
                a7r4_lut_set_enabled(1);
                a7r3_log_hex("A7R4_LUT_READY=",
                             ((unsigned long)(a7r4_lut_is_ready() ? 1 : 0) << 16) |
                             ((unsigned long)a7r4_lut_count() & 0xffffUL));
            } else {
                (void)krc; (void)lrc;
                a7r3_log_str("A7R4_LUT_SKIP=1\n");
            }
#endif
        }

        {
            int waited = 0;
            int probed = 0;
            int first_rc = -1;
            while (waited < 15000) {
                probed = a7r3_native_tab7_probe();
                if (probed)
                    break;
                a7r3_nanosleep_ms(200u);
                waited += 200;
            }
            a7r3_log_hex("A7R4_TAB7_PROBE=", (unsigned long)probed);
            a7r3_log_hex("A7R4_TAB7_WAIT_MS=", (unsigned long)waited);
            if (probed) {
                /* 立即尝试安装一次并记录结果；之后若未成功由主循环每秒重试 */
                a7r4_tab7_try(&first_rc);
                if (g_tab7_state != 1)
                    a7r3_log_str("A7R4_TAB7_SKIP_NOT_READY\n");
            }
        }
    } else {
        /* 自检未通过：什么 hook 都不装，只留日志 */
        a7r3_log_str("A7R4_SELFTEST_FAIL_NO_HOOK\n");
    }

    for (;;) {
        unsigned now;
        static int loop_entered = 0;
        if (!loop_entered) {
            loop_entered = 1;
            a7r3_log_hex("A7R4_LOOP_ENTER=", (unsigned long)a7r3_now_ms());
        }
        a7r3_nanosleep_ms(15u);
#ifndef A7R4_DIAG_NO_TICK
        a7r3_gesture_tick();
        a7r3_menu_touch_tick();
        a7r3_pb_focus_tick(0);
        a7r4_fbr_tick();
#endif
        now = a7r3_now_ms();

        if ((unsigned)(now - last_chk_ms) >= 500u) {
            static unsigned last_tab_mask = 0xffffffffu;
            unsigned tmask;
            last_chk_ms = now;
            {
                static unsigned last_raw = 0u, last_tp = 0u;
                unsigned raw = a7r3_input_gesture_raw_count();
                unsigned tp = a7r3_input_tp_msg_count();
                static unsigned last_qc[24];
                unsigned i, qn = a7r3_input_qid_n();
                if (raw != last_raw || tp != last_tp) {
                    last_raw = raw; last_tp = tp;
                    a7r3_log_hex("A7R4_GES_RAW=", (unsigned long)raw);
                    a7r3_log_hex("A7R4_TP_MSGS=", (unsigned long)tp);
                }
                for (i = 0u; i < qn && i < 24u; i++) {
                    unsigned c = a7r3_input_qid_count(i);
                    if (c != last_qc[i]) {
                        last_qc[i] = c;
                        a7r3_log_hex("A7R4_NQCK=",
                            ((unsigned long)(a7r3_input_qid_at(i) & 0xffffu) << 16) | (c & 0xffffu));
                    }
                }
                {
                    static unsigned l_open = 0u, l_close = 0u, l_ev = 0u, l_act = 0u;
                    unsigned oh = 0u, ch = 0u, eh = 0u, ah = 0u;
                    a7r4_pbctx_get_counts(&oh, &ch, &eh, &ah);
                    if (oh != l_open || ch != l_close) {
                        l_open = oh; l_close = ch;
                        a7r3_log_hex("A7R4_PB_OPEN_HITS=", (unsigned long)oh);
                        a7r3_log_hex("A7R4_PB_CLOSE_HITS=", (unsigned long)ch);
                    }
                    (void)l_ev; (void)l_act; (void)eh; (void)ah;
                }
            }
            {
                static unsigned l_dp = 0u, l_dg = 0u, l_dr = 0u;
                unsigned dp = 0u, dg = 0u, dr = 0u;
                if (a7r3_dual_hud_take_stats(&dp, &dg, &dr)) {
                    l_dp = dp; l_dg = dg; l_dr = dr;
                    a7r3_log_hex("A7R4_DUAL_PARSE=", (unsigned long)dp);
                    a7r3_log_hex("A7R4_DUAL_GATE1=", (unsigned long)dg);
                    a7r3_log_hex("A7R4_DUAL_ROUTE=", (unsigned long)dr);
                }
                (void)l_dp; (void)l_dg; (void)l_dr;
            }
            {
                static unsigned l_taps = 0u, l_acts = 0u;
                unsigned mt = 0u, ma = 0u;
                if (a7r3_menu_touch_take_stats(&mt, &ma)) {
                    l_taps = mt; l_acts = ma;
                    a7r3_log_hex("A7R4_MT_TOUCH_TAPS=", (unsigned long)mt);
                    a7r3_log_hex("A7R4_MT_TOUCH_ACTS=", (unsigned long)ma);
                }
                (void)l_taps; (void)l_acts;
            }
            {
                static unsigned last_lut_st = 0xffffffffu;
                static unsigned last_lut_dump_ms = 0u;
                if (a7r4_lut_is_ready()) {
                    int lst = a7r4_lut_get_live_status(NULL, NULL);
                    if (lst >= 0 && ((unsigned)lst != last_lut_st ||
                                     (unsigned)(now - last_lut_dump_ms) >= 3000u)) {
                        last_lut_st = (unsigned)lst;
                        last_lut_dump_ms = now;
                        a7r3_log_hex("SDK_LUT_LIVE=", (unsigned long)(unsigned)lst);
                        a7r3_log_hex("SDK_LUT_CUR=", (unsigned long)(unsigned)a7r4_lut_get_selected());
                        a7r4_kmod_klog_clear();
                        a7r4_lut_debug_status_dump();
                        a7r4_kmod_dump_klog();
                    }
                }
            }
            tmask = load_tab_opts();
            a7r3_native_tab7_set_opts(tmask);
            if (tmask != last_tab_mask) {
                last_tab_mask = tmask;
                a7r3_log_hex("A7R4_TAB_OPT=", (unsigned long)tmask);
            }
            if (opt_refresh)
                a7r3_shutter_sfx_refresh_state();
            {
                static unsigned last_t7_ms = 0u;
                if ((unsigned)(now - last_t7_ms) >= 1000u) {
                    unsigned m = 0u, g = 0u, tx = 0u;
                    last_t7_ms = now;
                    if (g_tab7_state == 0) {
                        int just = 0;
                        unsigned before = a7r3_now_ms();
                        a7r4_tab7_try(&just);
                        if (just) {
                            a7r3_log_str("A7R4_TAB7_LATE_INSTALL\n");
                            a7r3_log_hex("A7R4_TAB7_LATE_MS=", (unsigned long)(a7r3_now_ms() - before));
                        }
                    }
                    if (a7r3_native_tab7_take_stats(&m, &g, &tx)) {
                        a7r3_log_hex("A7R4_TAB7_STAT_MLT=", (unsigned long)m);
                        a7r3_log_hex("A7R4_TAB7_STAT_MGR=", (unsigned long)g);
                        a7r3_log_hex("A7R4_TAB7_STAT_TEXT=", (unsigned long)tx);
                    }
                }
            }
            /* v7: FB_PROBE（向 0x7a804c 投 16B 消息的 4 组测试）已删除。
             * v6b 证明：进入主循环后一旦向 0x7a804c 发消息，相机立刻重启掉线。
             * 另：旧块的 `fb_t0 = now | 1u` 在 now 为偶数时会 underflow 成
             * 0xFFFFFFFF，导致 4 组测试在第一次 500ms 检查就全部触发。 */
        }
        if (a7r3_file_exists(A7R4_GATE_QUIT)) {
            a7r3_native_tab7_remove();
            a7r3_frame_mask_remove();
            a7r3_gesture_remove();
            a7r3_menu_touch_remove();
            a7r3_dual_hud_remove();
            a7r3_pb_focus_remove();
            a7r4_pbctx_remove();
            a7r3_input_remove();
            a7r4_lut_remove();
            a7r3_shutter_sfx_set_mode(A7R3_SFX_MODE_OFF);
            a7r3_shutter_sfx_uninstall();
            a7r3_log_str("A7R4_ADDON_QUIT\n");
            return NULL;
        }
    }
}

__attribute__((constructor)) static void a7r4_stage1_ctor(void)
{
    unsigned long tid = 0;
    int (*volatile pcreate)(unsigned long *, const void *,
                            void *(*)(void *), void *) = pthread_create;
    if (!a7r3_comm_is_im())
        return;
    if (a7r3_file_exists(A7R4_GATE_OFF))
        return;
    if (pcreate)
        pcreate(&tid, NULL, a7r4_worker, NULL);
}