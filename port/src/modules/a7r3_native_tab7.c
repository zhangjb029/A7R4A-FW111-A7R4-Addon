#include "a7r3_native_tab7.h"
#include "a7r3_dual_hud.h"
#include "a7r3_input.h"
#include "a7r3_menu_touch.h"
#include "a7r3_pb_focus.h"
#include "a7r3_shutter_sfx.h"
#include "a7r3_frame_mask.h"
#include "a7r4_lut.h"
#include "a7r4_focus_bracket.h"
#include "a7r3_sys.h"

/* Verified A7R3 v3.10 viewUnified2.so & libObj.so offsets */
#define VU2_MENU_ROOT_OFF         0x00a51c60UL
#define VU2_MLT_UPDATE_SLOT       0xa5261cUL /* PAS_MenuListTab vtable +0x1ac */
#define VU2_MLT_UPDATE_REAL       0x6e2db9UL /* Thumb */
#define VU2_MLT_PLACE_WGT_REAL    0x6e11ebUL /* Thumb */
#define VU2_MLT_GET_ROW_CNT_REAL  0x6e1093UL /* Thumb: int(mlt*, int cat, int page) */
#define VU2_MLT_TAB_COUNT_OFF     0x1e4u      /* A7R4: A7R3 0x1c8 + 0x1c */
#define VU2_MLT_CUR_CAT_OFF       0x1f0u      /* A7R4: A7R3 0x1d4 + 0x1c */
#define VU2_MLT_CUR_PAGE_OFF      0x1f4u      /* A7R4: A7R3 0x1d8 + 0x1c */
/* A7R4 PAS_MenuListTab layout (from 6d6de4/6d8150 disasm, verified vs ctor 6d5c7c):
 *   tab bg   widget @ self + 0x960 + 0x1c
 *   tab icon widget @ self + 0xb80 + i*0x220 + 0x1c   (i=6 -> 0x185c)
 *   tab bar  widget @ self + 0x1a40 + i*0x220 + 0x3c  (i=6 -> 0x273c)
 *   (A7R3 values were 0x960 / 0x1840 / 0x2720; A7R4 adds the +0x1c/+0x3c field shift.) */
#define VU2_MLT_TAB_BG_OFF        0x97cu
#define VU2_MLT_TAB6_ICON_OFF     0x185cu
#define VU2_MLT_TAB6_BAR_OFF      0x273cu
#define GEN_ICON_SET_IMG_VT_IDX   (0x104u / 4u)
#define SONY_TAB_BG_6TAB          0x020cc146u

#define VU2_PROC_MGR_GUARD        0x00a48b0cUL
#define VU2_PROC_MGR_INST         0x00a48b10UL
#define VU2_PROC_MGR_VPTR         0x9fde58UL
#define PROC_MGR_VT_COPY_WORDS    31u          /* -2 RTTI/offset words + 29 slots (A7R4 vtable @0x9f7200 has 29 entries, slots 26..28 were missed!) */
#define VU2_POPUP_OPEN_GOT        0xa69e18UL
#define VU2_POPUP_OPEN_REAL       0x6e9201UL /* Thumb */
#define VU2_POPUP_OPEN_PLT0       0x1749c8UL /* viewUnified2.so .plt[0] lazy stub */
#define VU2_POPUP_OPEN_FLAG_OFF   0u          /* A7R4: not resolved yet (mlt popup layout differs); disabled */

#define LIBOBJ_TEXT_SETSTR_ID_GOT    0x13b14e8UL
#define LIBOBJ_TEXT_SETSTR_ID_REAL   0x634421UL /* Thumb */
#define LIBOBJ_TEXT_SETSTR_CSTR_REAL 0x6345b9UL /* Thumb */
#define LIBOBJ_ICON_SET_SCALING      0x12f8c7UL /* Thumb: GEN_Icon::setScalingFlag(bool) */
#define LIBOBJ_ICON_SET_FILTER       0x12fb09UL /* Thumb: GEN_Icon::setImageFilter(bool) */
#define LIBOBJ_RES_GET_IMG_SIZE      0x61e9f9UL /* Thumb: ResourceManager::getImageSize */

#define SONY_TAB7_BG_NORM            0x0205d9b5u
#define SONY_TAB7_FG_ICON            0x0205cb79u

/* Sony native string / icon IDs reused for ON/OFF option rows */
#define SONY_STR_ON               0x0204e109u
#define SONY_STR_OFF              0x0204e0d2u
#define SONY_ICON_ON              0x020ce47eu
#define SONY_ICON_OFF             0x020ce47cu
#define SONY_STAT_ON              0x020ce47du
#define SONY_STAT_OFF             0x020ce491u

/* Custom virtual proc_ids (far above Sony's 0x259 range) */
#define PROC_ID_EXT_BASE          0x7f01
#define PROC_ID_EXT_EV_SHIELD     0x7f01
#define PROC_ID_EXT_DUAL_HUD      0x7f02
#define PROC_ID_EXT_PB_FOCUS      0x7f03
#define PROC_ID_EXT_SFX_ENABLE    0x7f04
#define PROC_ID_EXT_SFX_VOL       0x7f05
#define PROC_ID_EXT_SFX_PREVIEW   0x7f06
#define PROC_ID_EXT_SFX_SELECT    0x7f07
#define PROC_ID_EXT_SFX_RESCAN    0x7f08
#define PROC_ID_EXT_RESET_ALL     0x7f09
#define PROC_ID_EXT_MENU_TOUCH    0x7f0a
#define PROC_ID_EXT_FRAME_MASK       0x7f0b
#define PROC_ID_EXT_FRAME_MASK_STYLE 0x7f0c
#define PROC_ID_EXT_LUT_SELECT     0x7f0d
#define PROC_ID_EXT_LUT_STRENGTH   0x7f0e
#define PROC_ID_EXT_LUT_CONTRAST   0x7f0f
#define PROC_ID_EXT_LUT_SAT        0x7f10
#define PROC_ID_EXT_LUT_FADE       0x7f11
#define PROC_ID_EXT_LUT_HIGHLIGHTS 0x7f12
#define PROC_ID_EXT_LUT_SHADOWS    0x7f13
#define PROC_ID_EXT_LUT_PACK       0x7f14
#define PROC_ID_EXT_LUT_RESCAN     0x7f15
#define PROC_ID_EXT_LUT_MODE       0x7f16
#define PROC_ID_EXT_FB_COUNT       0x7f17
#define PROC_ID_EXT_FB_STEP        0x7f18
#define PROC_ID_EXT_FB_DIR         0x7f19
#define PROC_ID_EXT_FB_START       0x7f1a
#define PROC_ID_EXT_FB_STOP        0x7f1b
#define PROC_ID_EXT_LUT_ENABLE     0x7f1c
#define PROC_ID_EXT_MAX            0x7f1c

/* Custom synthetic string resource IDs */
#define STR_SYN_BASE              0x7f010000u
#define STR_SYN_TAB_TITLE         0x7f010001u
#define STR_SYN_EV_SHIELD_T       0x7f010002u
#define STR_SYN_EV_SHIELD_G       0x7f010003u
#define STR_SYN_DUAL_HUD_T        0x7f010004u
#define STR_SYN_DUAL_HUD_G        0x7f010005u
#define STR_SYN_PB_FOCUS_T        0x7f010006u
#define STR_SYN_PB_FOCUS_G        0x7f010007u
#define STR_SYN_SFX_EN_T          0x7f010008u
#define STR_SYN_SFX_EN_G          0x7f010009u
#define STR_SYN_SFX_VOL_T         0x7f01000au
#define STR_SYN_SFX_VOL_G         0x7f01000bu
#define STR_SYN_SFX_PREV_T        0x7f01000cu
#define STR_SYN_SFX_PREV_G        0x7f01000du
#define STR_SYN_SFX_SEL_T         0x7f01000eu
#define STR_SYN_SFX_SEL_G         0x7f01000fu
#define STR_SYN_SFX_SCAN_T        0x7f010010u
#define STR_SYN_SFX_SCAN_G        0x7f010011u
#define STR_SYN_RESET_T           0x7f010012u
#define STR_SYN_RESET_G           0x7f010013u
#define STR_SYN_VOL_LOW           0x7f010014u
#define STR_SYN_VOL_MID           0x7f010015u
#define STR_SYN_VOL_HIGH          0x7f010016u
#define STR_SYN_TOUCH_T           0x7f010017u
#define STR_SYN_TOUCH_G           0x7f010018u
#define STR_SYN_SFX_MODE_OFF      0x7f010019u
#define STR_SYN_SFX_MODE_MECH     0x7f01001au
#define STR_SYN_SFX_MODE_ESHUT    0x7f01001bu
#define STR_SYN_SFX_MODE_BOTH     0x7f01001cu
#define STR_SYN_SFX_SCAN_DONE     0x7f01001du
#define STR_SYN_SFX_SCAN_OK       0x7f01001eu
#define STR_SYN_PB_SMALL          0x7f01001fu
#define STR_SYN_PB_LARGE          0x7f010020u
#define STR_SYN_MASK_T            0x7f010021u
#define STR_SYN_MASK_G            0x7f010022u
#define STR_SYN_MASK_11           0x7f010023u
#define STR_SYN_MASK_235          0x7f010024u
#define STR_SYN_MASK_43           0x7f010025u
#define STR_SYN_MASK_STYLE_T      0x7f010026u
#define STR_SYN_MASK_STYLE_G      0x7f010027u
#define STR_SYN_MASK_STYLE_SEMI   0x7f010028u
#define STR_SYN_MASK_STYLE_SOLID  0x7f010029u
#define STR_SYN_MASK_STYLE_LINE   0x7f01002au
#define STR_SYN_ON                0x7f01002bu
#define STR_SYN_OFF               0x7f01002cu
#define STR_SYN_SFX_ITEM_BASE     0x7f010080u
#define STR_SYN_LUT_SEL_T         0x7f0100a0u
#define STR_SYN_LUT_SEL_G         0x7f0100a1u
#define STR_SYN_LUT_STR_T         0x7f0100a2u
#define STR_SYN_LUT_STR_G         0x7f0100a3u
#define STR_SYN_LUT_CON_T         0x7f0100a4u
#define STR_SYN_LUT_CON_G         0x7f0100a5u
#define STR_SYN_LUT_SAT_T         0x7f0100a6u
#define STR_SYN_LUT_SAT_G         0x7f0100a7u
#define STR_SYN_LUT_FADE_T        0x7f0100a8u
#define STR_SYN_LUT_FADE_G        0x7f0100a9u
#define STR_SYN_LUT_HL_T          0x7f0100aau
#define STR_SYN_LUT_HL_G          0x7f0100abu
#define STR_SYN_LUT_SH_T          0x7f0100acu
#define STR_SYN_LUT_SH_G          0x7f0100adu
#define STR_SYN_LUT_PACK_T        0x7f0100aeu
#define STR_SYN_LUT_PACK_G        0x7f0100afu
#define STR_SYN_LUT_SCAN_T        0x7f0100b0u
#define STR_SYN_LUT_SCAN_G        0x7f0100b1u
#define STR_SYN_LUT_SCAN_DONE     0x7f0100b2u
#define STR_SYN_LUT_SCAN_OK       0x7f0100b3u
#define STR_SYN_LUT_MODE_T        0x7f0100b4u
#define STR_SYN_LUT_MODE_G        0x7f0100b5u
#define STR_SYN_LUT_ITEM_BASE     0x7f0100d0u /* up to 65 LUT items */
#define STR_SYN_LUT_PACK_BASE     0x7f010120u /* up to 16 LUT packs */
#define STR_SYN_LUT_STR_BASE      0x7f010140u /* 20 items: 10%..200% */
#define STR_SYN_LUT_LVL_BASE      0x7f010160u /* 7 items: -6..+6 */
#define STR_SYN_LUT_FADE_BASE     0x7f010170u /* 10 items: 0..9 */
#define STR_SYN_LUT_MODE_BASE     0x7f010180u /* 4 items */

/* Page 5 「焦点包围」 synthetic strings */
#define STR_SYN_FB_COUNT_T        0x7f010190u
#define STR_SYN_FB_COUNT_G        0x7f010191u
#define STR_SYN_FB_STEP_T         0x7f010192u
#define STR_SYN_FB_STEP_G         0x7f010193u
#define STR_SYN_FB_DIR_T          0x7f010194u
#define STR_SYN_FB_DIR_G          0x7f010195u
#define STR_SYN_FB_START_T        0x7f010196u
#define STR_SYN_FB_START_G        0x7f010197u
#define STR_SYN_FB_STOP_T         0x7f010198u
#define STR_SYN_FB_STOP_G         0x7f010199u
#define STR_SYN_FB_STEP_BASE      0x7f0101a0u /* 3 items: 小/中/大 */
#define STR_SYN_FB_DIR_BASE       0x7f0101a4u /* 2 items: 近→远/远→近 */
#define STR_SYN_FB_COUNT_BASE     0x7f0101c0u /* 28 items: 3..30 张 */
#define STR_SYN_FB_GO             0x7f0101e0u
#define STR_SYN_FB_STOPGO         0x7f0101e1u
#define STR_SYN_FB_CANCEL         0x7f0101e2u
#define STR_SYN_LUT_EN_T          0x7f0101e4u
#define STR_SYN_LUT_EN_G          0x7f0101e5u

/* Exact 40-byte A7R3 CmnViewSettingNode layout */
struct cmn_setting_prop_rec {
    int32_t key;
    int32_t kind;
    uint32_t value;
};

struct cmn_setting_props {
    const struct cmn_setting_prop_rec *recs;
    int count;
};

struct cmn_setting_node {
    unsigned vptr;
    void **children;
    int count;
    const struct cmn_setting_props *properties;
    void *parent;
    int depth;
    int selected;
    int selectable;
    int physical;
    unsigned state;
};

typedef int  (*mlt_update_fn)(void *self);
typedef void (*mlt_place_wgt_fn)(void *self, void *widget, const int16_t rect[4], int visible);
typedef int  (*mlt_get_row_cnt_fn)(void *self, int cat, int page);
typedef void (*gen_icon_set_img_fn)(void *icon, unsigned res_id, int flag);
typedef void (*gen_icon_set_bool_fn)(void *icon, int flag);
typedef void (*res_get_img_size_fn)(unsigned res_id, uint16_t *out_w, uint16_t *out_h);
typedef void (*text_setstr_id_fn)(void *sprite, unsigned res_id);
typedef void (*text_setstr_cstr_fn)(void *sprite, const char *utf8);
typedef int  (*popup_open_fn)(void *popup, void *open_info, void *node);

typedef int (*mgr_get_value_fn)(void *mgr, int proc_id, int *out_val);
typedef int (*mgr_set_value_fn)(void *mgr, int proc_id, int val);
typedef int (*mgr_query_fn)(void *mgr, int proc_id);
typedef int (*mgr_query_val_fn)(void *mgr, int proc_id, int val);
typedef int (*mgr_exec_fn)(void *mgr, int proc_id);

/* Hook state */
static int g_tab7_installed;
static unsigned long g_vu2_base;
static unsigned long g_obj_base;

static struct cmn_setting_node *g_root_node;
static void **g_orig_root_children;
static int g_orig_root_count;
static void *g_root_children7[7];

static volatile unsigned long *g_mlt_update_slot;
static unsigned long g_orig_mlt_update;
static mlt_update_fn g_real_mlt_update;
static mlt_place_wgt_fn g_mlt_place_wgt;
static mlt_get_row_cnt_fn g_mlt_get_row_cnt;
static gen_icon_set_bool_fn g_icon_set_scaling;
static gen_icon_set_bool_fn g_icon_set_filter;
static uint16_t g_tab7_fg_w;
static uint16_t g_tab7_fg_h;

static unsigned long g_mgr_vt_raw[PROC_MGR_VT_COPY_WORDS];
static volatile unsigned long *g_mgr_vptr_slot;
static unsigned long g_orig_mgr_vptr;
static mgr_get_value_fn g_real_get_value;
static mgr_set_value_fn g_real_set_value;
static mgr_query_fn     g_real_is_grayout;
static mgr_query_val_fn g_real_is_grayout_val;
static mgr_query_fn     g_real_is_disable;
static mgr_query_val_fn g_real_is_disable_val;
static mgr_exec_fn      g_real_exec;

static volatile unsigned long *g_text_setstr_got;
static unsigned long g_orig_text_setstr_got;
static text_setstr_id_fn g_real_text_setstr_id;
static text_setstr_cstr_fn g_real_text_setstr_cstr;

static volatile unsigned long *g_popup_open_got;
static unsigned long g_orig_popup_open_got;
static popup_open_fn g_real_popup_open;
static void *volatile g_last_mlt;
static volatile int g_scan_popup_opening;
static char g_scan_popup_msg[64];
static char g_scan_row_msg[32];
static volatile int g_lut_popup_opening;
static char g_lut_scan_popup_msg[64];
static char g_lut_scan_row_msg[32];

static volatile unsigned g_mlt_hits;
static volatile unsigned g_mgr_hits;
static volatile unsigned g_text_hits;
static unsigned g_last_mlt_hits;
static unsigned g_last_mgr_hits;
static unsigned g_last_text_hits;

/* =========================================================================
 * Custom CmnViewSettingNode Tree for Tab 6 (2 Pages, 9 Native Setting Items)
 * ========================================================================= */

static const struct cmn_setting_prop_rec g_tab7_recs[] = {
    { 0x00, 0, 0xffffffffu },
    { 0x02, 0, SONY_TAB7_FG_ICON }, /* Foreground white icon overlay (paired with 0x0205d9b5/b7/b4) */
    { 0x06, 0, 0xffffffffu },
    { 0x13, 1, 2u },                /* Tab theme group */
    { 0x1d, 0, SONY_TAB7_BG_NORM }, /* Sony unused 7th tab background normal */
    { 0x1e, 0, 0x0205d9b7u },       /* Sony unused 7th tab background active */
    { 0x1f, 0, 0x0205d9b4u },       /* Sony unused 7th tab background highlight */
};
static const struct cmn_setting_props g_tab7_props = { g_tab7_recs, 7 };

static const struct cmn_setting_prop_rec g_page1_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 1u },
};
static const struct cmn_setting_props g_page1_props = { g_page1_recs, 3 };

static const struct cmn_setting_prop_rec g_page2_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 2u },
};
static const struct cmn_setting_props g_page2_props = { g_page2_recs, 3 };

#define DECL_TOGGLE_ITEM(TAG, STR_T, STR_G, PROC_ID) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 2u }, \
        { 0x0c, 1, 0u }, /* style 0: level-2 option list popup */ \
        { 0x0e, 1, (uint32_t)(PROC_ID) }, \
        { 0x20, 1, 0u }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 6 };

#define DECL_EXEC_ITEM(TAG, STR_T, STR_G, PROC_ID) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 2u }, \
        { 0x0c, 1, 4u }, /* style 4: direct action item */ \
        { 0x0e, 1, (uint32_t)(PROC_ID) }, \
        { 0x20, 1, 0u }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 6 };

DECL_TOGGLE_ITEM(g_p1_ev,   STR_SYN_EV_SHIELD_T, STR_SYN_EV_SHIELD_G, PROC_ID_EXT_EV_SHIELD)
DECL_TOGGLE_ITEM(g_p1_dual, STR_SYN_DUAL_HUD_T,  STR_SYN_DUAL_HUD_G,  PROC_ID_EXT_DUAL_HUD)
DECL_TOGGLE_ITEM(g_p1_pb,   STR_SYN_PB_FOCUS_T,  STR_SYN_PB_FOCUS_G,  PROC_ID_EXT_PB_FOCUS)
DECL_TOGGLE_ITEM(g_p1_tch,  STR_SYN_TOUCH_T,     STR_SYN_TOUCH_G,     PROC_ID_EXT_MENU_TOUCH)
DECL_TOGGLE_ITEM(g_p1_sfx,  STR_SYN_SFX_EN_T,    STR_SYN_SFX_EN_G,    PROC_ID_EXT_SFX_ENABLE)
DECL_TOGGLE_ITEM(g_p1_vol,  STR_SYN_SFX_VOL_T,   STR_SYN_SFX_VOL_G,   PROC_ID_EXT_SFX_VOL)

DECL_TOGGLE_ITEM(g_p2_sel,  STR_SYN_SFX_SEL_T,   STR_SYN_SFX_SEL_G,   PROC_ID_EXT_SFX_SELECT)
DECL_EXEC_ITEM  (g_p2_prv,  STR_SYN_SFX_PREV_T,  STR_SYN_SFX_PREV_G,  PROC_ID_EXT_SFX_PREVIEW)
DECL_TOGGLE_ITEM(g_p2_scan,   STR_SYN_SFX_SCAN_T,   STR_SYN_SFX_SCAN_G,   PROC_ID_EXT_SFX_RESCAN)
DECL_TOGGLE_ITEM(g_p2_mask,   STR_SYN_MASK_T,       STR_SYN_MASK_G,       PROC_ID_EXT_FRAME_MASK)
DECL_TOGGLE_ITEM(g_p2_mstyle, STR_SYN_MASK_STYLE_T, STR_SYN_MASK_STYLE_G, PROC_ID_EXT_FRAME_MASK_STYLE)
DECL_EXEC_ITEM  (g_p2_rst,    STR_SYN_RESET_T,      STR_SYN_RESET_G,      PROC_ID_EXT_RESET_ALL)

#define DECL_OPT_REC(TAG, STR_T, STR_G, ICON, STAT, VAL) \
    static const struct cmn_setting_prop_rec TAG##_recs[] = { \
        { 0x00, 0, (STR_T) }, \
        { 0x01, 0, (ICON) }, \
        { 0x05, 0, (STAT) }, \
        { 0x06, 0, (STR_G) }, \
        { 0x0b, 1, 0u }, \
        { 0x0c, 1, 1u }, \
        { 0x0f, 1, (uint32_t)(VAL) }, \
        { 0x10, 1, (uint32_t)(VAL) }, \
    }; \
    static const struct cmn_setting_props TAG##_props = { TAG##_recs, 8 };

/* Shared ON/OFF option children for binary toggles */
DECL_OPT_REC(g_opt_on_ev,   STR_SYN_ON,  STR_SYN_EV_SHIELD_G, SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_ev,  STR_SYN_OFF, STR_SYN_EV_SHIELD_G, SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_dh,   STR_SYN_ON,  STR_SYN_DUAL_HUD_G,  SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_dh,  STR_SYN_OFF, STR_SYN_DUAL_HUD_G,  SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_tch,  STR_SYN_ON,  STR_SYN_TOUCH_G,     SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_tch, STR_SYN_OFF, STR_SYN_TOUCH_G,     SONY_ICON_OFF, SONY_STAT_OFF, 1u)
DECL_OPT_REC(g_opt_on_lut,  STR_SYN_ON,  STR_SYN_LUT_EN_G,    SONY_ICON_ON,  SONY_STAT_ON,  0u)
DECL_OPT_REC(g_opt_off_lut, STR_SYN_OFF, STR_SYN_LUT_EN_G,    SONY_ICON_OFF, SONY_STAT_OFF, 1u)

/* Playback focus reticle style options (0=Off, 1=Small, 2=Large) */
DECL_OPT_REC(g_opt_pb_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_PB_FOCUS_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_pb_m1, STR_SYN_PB_SMALL,     STR_SYN_PB_FOCUS_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_pb_m2, STR_SYN_PB_LARGE,     STR_SYN_PB_FOCUS_G, 0u, 0u, 2u)

/* Live-view framing mask options (0=Off, 1=4:3, 2=1:1, 3=2.35:1) */
DECL_OPT_REC(g_opt_mask_m0, STR_SYN_SFX_MODE_OFF, STR_SYN_MASK_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_mask_m1, STR_SYN_MASK_43,      STR_SYN_MASK_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_mask_m2, STR_SYN_MASK_11,      STR_SYN_MASK_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_mask_m3, STR_SYN_MASK_235,     STR_SYN_MASK_G, 0u, 0u, 3u)

/* Live-view framing mask display style options (0=Semi, 1=Solid, 2=Line) */
DECL_OPT_REC(g_opt_mstyle_m0, STR_SYN_MASK_STYLE_SEMI,  STR_SYN_MASK_STYLE_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_mstyle_m1, STR_SYN_MASK_STYLE_SOLID, STR_SYN_MASK_STYLE_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_mstyle_m2, STR_SYN_MASK_STYLE_LINE,  STR_SYN_MASK_STYLE_G, 0u, 0u, 2u)

/* Shutter SFX mode options (0=Off, 1=Mech, 2=EShut, 3=Both) */
DECL_OPT_REC(g_opt_sfx_m0, STR_SYN_SFX_MODE_OFF,   STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_OFF)
DECL_OPT_REC(g_opt_sfx_m1, STR_SYN_SFX_MODE_MECH,  STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_MECH)
DECL_OPT_REC(g_opt_sfx_m2, STR_SYN_SFX_MODE_ESHUT, STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_ESHUT)
DECL_OPT_REC(g_opt_sfx_m3, STR_SYN_SFX_MODE_BOTH,  STR_SYN_SFX_EN_G, 0u, 0u, A7R3_SFX_MODE_BOTH)

/* SD scan completion options (2 children required for ViewSettingMenu Level-2 popup) */
DECL_OPT_REC(g_opt_scan_done, STR_SYN_SFX_SCAN_DONE, STR_SYN_SFX_SCAN_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_scan_ok,   STR_SYN_SFX_SCAN_OK,   STR_SYN_SFX_SCAN_G, 0u, 0u, 1u)

/* Volume options (0=Low, 1=Mid, 2=High) */
DECL_OPT_REC(g_opt_vol0, STR_SYN_VOL_LOW,  STR_SYN_SFX_VOL_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_vol1, STR_SYN_VOL_MID,  STR_SYN_SFX_VOL_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_vol2, STR_SYN_VOL_HIGH, STR_SYN_SFX_VOL_G, 0u, 0u, 2u)

/* Sound track dynamic option table (0..16) */
static struct cmn_setting_prop_rec g_sfx_opt_recs[A7R3_SFX_MAX_TOTAL][8];
static struct cmn_setting_props g_sfx_opt_props[A7R3_SFX_MAX_TOTAL];
static struct cmn_setting_node g_sfx_opt_nodes[A7R3_SFX_MAX_TOTAL];
static void *g_sfx_opt_ptrs[A7R3_SFX_MAX_TOTAL];

static struct cmn_setting_node g_opt_nodes_onoff[8];
static void *g_ev_opt_ptrs[2]    = { &g_opt_nodes_onoff[0], &g_opt_nodes_onoff[1] };
static void *g_dh_opt_ptrs[2]    = { &g_opt_nodes_onoff[2], &g_opt_nodes_onoff[3] };
static void *g_tch_opt_ptrs[2]   = { &g_opt_nodes_onoff[4], &g_opt_nodes_onoff[5] };
static void *g_lutopt_ptrs[2]    = { &g_opt_nodes_onoff[6], &g_opt_nodes_onoff[7] };

static struct cmn_setting_node g_pb_mode_nodes[3];
static void *g_pb_mode_ptrs[3]   = {
    &g_pb_mode_nodes[0], &g_pb_mode_nodes[1], &g_pb_mode_nodes[2]
};

static struct cmn_setting_node g_mask_mode_nodes[4];
static void *g_mask_mode_ptrs[4] = {
    &g_mask_mode_nodes[0], &g_mask_mode_nodes[1],
    &g_mask_mode_nodes[2], &g_mask_mode_nodes[3]
};

static struct cmn_setting_node g_mstyle_nodes[3];
static void *g_mstyle_ptrs[3] = {
    &g_mstyle_nodes[0], &g_mstyle_nodes[1], &g_mstyle_nodes[2]
};

static struct cmn_setting_node g_sfx_mode_nodes[4];
static void *g_sfx_mode_ptrs[4]  = {
    &g_sfx_mode_nodes[0], &g_sfx_mode_nodes[1],
    &g_sfx_mode_nodes[2], &g_sfx_mode_nodes[3]
};

static struct cmn_setting_node g_scan_opt_nodes[2];
static void *g_scan_opt_ptrs[2] = { &g_scan_opt_nodes[0], &g_scan_opt_nodes[1] };

static struct cmn_setting_node g_vol_nodes[3];
static void *g_vol_ptrs[3] = { &g_vol_nodes[0], &g_vol_nodes[1], &g_vol_nodes[2] };

static struct cmn_setting_node g_p1_nodes[6];
static void *g_p1_ptrs[6] = {
    &g_p1_nodes[0], &g_p1_nodes[1], &g_p1_nodes[2],
    &g_p1_nodes[3], &g_p1_nodes[4], &g_p1_nodes[5]
};

static struct cmn_setting_node g_p2_nodes[6];
static void *g_p2_ptrs[6] = {
    &g_p2_nodes[0], &g_p2_nodes[1], &g_p2_nodes[2],
    &g_p2_nodes[3], &g_p2_nodes[4], &g_p2_nodes[5]
};

static struct cmn_setting_node g_page_nodes[5];
static void *g_tab7_page_ptrs[5] = {
    &g_page_nodes[0], &g_page_nodes[1], &g_page_nodes[2], &g_page_nodes[3],
    &g_page_nodes[4]
};

static struct cmn_setting_node g_tab7_node;

/* =========================================================================
 * LUT pages (page 3 & 4) declarations
 * ========================================================================= */
static struct cmn_setting_node g_p3_nodes[6];
static void *g_p3_ptrs[6] = {
    &g_p3_nodes[0], &g_p3_nodes[1], &g_p3_nodes[2],
    &g_p3_nodes[3], &g_p3_nodes[4], &g_p3_nodes[5]
};
static struct cmn_setting_node g_p4_nodes[5];
static void *g_p4_ptrs[5] = {
    &g_p4_nodes[0], &g_p4_nodes[1], &g_p4_nodes[2], &g_p4_nodes[3],
    &g_p4_nodes[4]
};

/* =========================================================================
 * Page 5 「焦点包围」 declarations: 张数 / 步长 / 方向 / 开始 / 停止
 * ========================================================================= */
static struct cmn_setting_node g_p5_nodes[5];
static void *g_p5_ptrs[5] = {
    &g_p5_nodes[0], &g_p5_nodes[1], &g_p5_nodes[2], &g_p5_nodes[3], &g_p5_nodes[4]
};

DECL_TOGGLE_ITEM(g_p5_fcnt,   STR_SYN_FB_COUNT_T, STR_SYN_FB_COUNT_G, PROC_ID_EXT_FB_COUNT)
DECL_TOGGLE_ITEM(g_p5_fstep,  STR_SYN_FB_STEP_T,  STR_SYN_FB_STEP_G,  PROC_ID_EXT_FB_STEP)
DECL_TOGGLE_ITEM(g_p5_fdir,   STR_SYN_FB_DIR_T,   STR_SYN_FB_DIR_G,   PROC_ID_EXT_FB_DIR)
DECL_TOGGLE_ITEM(g_p5_fstart, STR_SYN_FB_START_T, STR_SYN_FB_START_G, PROC_ID_EXT_FB_START)
DECL_TOGGLE_ITEM(g_p5_fstop,  STR_SYN_FB_STOP_T,  STR_SYN_FB_STOP_G,  PROC_ID_EXT_FB_STOP)

/* 步长 小/中/大 */
DECL_OPT_REC(g_opt_fbr_step0, STR_SYN_FB_STEP_BASE + 0u, STR_SYN_FB_STEP_G, 0u, 0u, A7R4_FBR_STEP_SMALL)
DECL_OPT_REC(g_opt_fbr_step1, STR_SYN_FB_STEP_BASE + 1u, STR_SYN_FB_STEP_G, 0u, 0u, A7R4_FBR_STEP_MEDIUM)
DECL_OPT_REC(g_opt_fbr_step2, STR_SYN_FB_STEP_BASE + 2u, STR_SYN_FB_STEP_G, 0u, 0u, A7R4_FBR_STEP_LARGE)
static struct cmn_setting_node g_fbr_step_nodes[3];
static void *g_fbr_step_ptrs[3] = {
    &g_fbr_step_nodes[0], &g_fbr_step_nodes[1], &g_fbr_step_nodes[2]
};

/* 方向 近→远 / 远→近 */
DECL_OPT_REC(g_opt_fbr_dir0, STR_SYN_FB_DIR_BASE + 0u, STR_SYN_FB_DIR_G, 0u, 0u, A7R4_FBR_DIR_NEAR_FAR)
DECL_OPT_REC(g_opt_fbr_dir1, STR_SYN_FB_DIR_BASE + 1u, STR_SYN_FB_DIR_G, 0u, 0u, A7R4_FBR_DIR_FAR_NEAR)
static struct cmn_setting_node g_fbr_dir_nodes[2];
static void *g_fbr_dir_ptrs[2] = {
    &g_fbr_dir_nodes[0], &g_fbr_dir_nodes[1]
};

/* 开始/停止 确认选项（Level-2 弹窗至少需要 2 个子项） */
DECL_OPT_REC(g_opt_fbr_go0,     STR_SYN_FB_GO,     STR_SYN_FB_START_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_fbr_go1,     STR_SYN_FB_CANCEL, STR_SYN_FB_START_G, 0u, 0u, 1u)
static struct cmn_setting_node g_fbr_go_nodes[2];
static void *g_fbr_go_ptrs[2] = {
    &g_fbr_go_nodes[0], &g_fbr_go_nodes[1]
};
DECL_OPT_REC(g_opt_fbr_stopgo0, STR_SYN_FB_STOPGO, STR_SYN_FB_STOP_G,  0u, 0u, 0u)
DECL_OPT_REC(g_opt_fbr_stopgo1, STR_SYN_FB_CANCEL, STR_SYN_FB_STOP_G,  0u, 0u, 1u)
static struct cmn_setting_node g_fbr_stopgo_nodes[2];
static void *g_fbr_stopgo_ptrs[2] = {
    &g_fbr_stopgo_nodes[0], &g_fbr_stopgo_nodes[1]
};

/* 张数 3..30：动态生成的 28 个选项节点（选项值 == 张数本身） */
static struct cmn_setting_prop_rec g_fbr_cnt_recs[A7R4_FBR_COUNT_NUM][8];
static struct cmn_setting_props   g_fbr_cnt_props[A7R4_FBR_COUNT_NUM];
static struct cmn_setting_node    g_fbr_cnt_nodes[A7R4_FBR_COUNT_NUM];
static void *g_fbr_cnt_ptrs[A7R4_FBR_COUNT_NUM];

DECL_TOGGLE_ITEM(g_p3_lut_sel,  STR_SYN_LUT_SEL_T,  STR_SYN_LUT_SEL_G,  PROC_ID_EXT_LUT_SELECT)
DECL_TOGGLE_ITEM(g_p3_lut_str,  STR_SYN_LUT_STR_T,  STR_SYN_LUT_STR_G,  PROC_ID_EXT_LUT_STRENGTH)
DECL_TOGGLE_ITEM(g_p3_lut_con,  STR_SYN_LUT_CON_T,  STR_SYN_LUT_CON_G,  PROC_ID_EXT_LUT_CONTRAST)
DECL_TOGGLE_ITEM(g_p3_lut_sat,  STR_SYN_LUT_SAT_T,  STR_SYN_LUT_SAT_G,  PROC_ID_EXT_LUT_SAT)
DECL_TOGGLE_ITEM(g_p3_lut_pack, STR_SYN_LUT_PACK_T, STR_SYN_LUT_PACK_G, PROC_ID_EXT_LUT_PACK)
DECL_TOGGLE_ITEM(g_p3_lut_scan, STR_SYN_LUT_SCAN_T, STR_SYN_LUT_SCAN_G, PROC_ID_EXT_LUT_RESCAN)

DECL_TOGGLE_ITEM(g_p4_lut_fade, STR_SYN_LUT_FADE_T, STR_SYN_LUT_FADE_G, PROC_ID_EXT_LUT_FADE)
DECL_TOGGLE_ITEM(g_p4_lut_hl,   STR_SYN_LUT_HL_T,   STR_SYN_LUT_HL_G,   PROC_ID_EXT_LUT_HIGHLIGHTS)
DECL_TOGGLE_ITEM(g_p4_lut_sh,   STR_SYN_LUT_SH_T,   STR_SYN_LUT_SH_G,   PROC_ID_EXT_LUT_SHADOWS)
DECL_TOGGLE_ITEM(g_p4_lut_mode, STR_SYN_LUT_MODE_T, STR_SYN_LUT_MODE_G, PROC_ID_EXT_LUT_MODE)
DECL_TOGGLE_ITEM(g_p4_lut_en,   STR_SYN_LUT_EN_T,   STR_SYN_LUT_EN_G,   PROC_ID_EXT_LUT_ENABLE)

/* dynamic LUT list (65) & pack list (16) */
static struct cmn_setting_prop_rec g_lut_opt_recs[A7R4_LUT_MAX_TOTAL][8];
static struct cmn_setting_props   g_lut_opt_props[A7R4_LUT_MAX_TOTAL];
static struct cmn_setting_node    g_lut_opt_nodes[A7R4_LUT_MAX_TOTAL];
static void *g_lut_opt_ptrs[A7R4_LUT_MAX_TOTAL];
static struct cmn_setting_prop_rec g_lut_pack_recs[A7R4_LUT_MAX_PACKS][8];
static struct cmn_setting_props   g_lut_pack_props[A7R4_LUT_MAX_PACKS];
static struct cmn_setting_node    g_lut_pack_nodes[A7R4_LUT_MAX_PACKS];
static void *g_lut_pack_ptrs[A7R4_LUT_MAX_PACKS];

DECL_OPT_REC(g_opt_lstr0, STR_SYN_LUT_STR_BASE + 0u, STR_SYN_LUT_STR_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_lstr1, STR_SYN_LUT_STR_BASE + 1u, STR_SYN_LUT_STR_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_lstr2, STR_SYN_LUT_STR_BASE + 2u, STR_SYN_LUT_STR_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_lstr3, STR_SYN_LUT_STR_BASE + 3u, STR_SYN_LUT_STR_G, 0u, 0u, 3u)
DECL_OPT_REC(g_opt_lstr4, STR_SYN_LUT_STR_BASE + 4u, STR_SYN_LUT_STR_G, 0u, 0u, 4u)
DECL_OPT_REC(g_opt_lstr5, STR_SYN_LUT_STR_BASE + 5u, STR_SYN_LUT_STR_G, 0u, 0u, 5u)
DECL_OPT_REC(g_opt_lstr6, STR_SYN_LUT_STR_BASE + 6u, STR_SYN_LUT_STR_G, 0u, 0u, 6u)
DECL_OPT_REC(g_opt_lstr7, STR_SYN_LUT_STR_BASE + 7u, STR_SYN_LUT_STR_G, 0u, 0u, 7u)
DECL_OPT_REC(g_opt_lstr8, STR_SYN_LUT_STR_BASE + 8u, STR_SYN_LUT_STR_G, 0u, 0u, 8u)
DECL_OPT_REC(g_opt_lstr9, STR_SYN_LUT_STR_BASE + 9u, STR_SYN_LUT_STR_G, 0u, 0u, 9u)
DECL_OPT_REC(g_opt_lstr10, STR_SYN_LUT_STR_BASE + 10u, STR_SYN_LUT_STR_G, 0u, 0u, 10u)
DECL_OPT_REC(g_opt_lstr11, STR_SYN_LUT_STR_BASE + 11u, STR_SYN_LUT_STR_G, 0u, 0u, 11u)
DECL_OPT_REC(g_opt_lstr12, STR_SYN_LUT_STR_BASE + 12u, STR_SYN_LUT_STR_G, 0u, 0u, 12u)
DECL_OPT_REC(g_opt_lstr13, STR_SYN_LUT_STR_BASE + 13u, STR_SYN_LUT_STR_G, 0u, 0u, 13u)
DECL_OPT_REC(g_opt_lstr14, STR_SYN_LUT_STR_BASE + 14u, STR_SYN_LUT_STR_G, 0u, 0u, 14u)
DECL_OPT_REC(g_opt_lstr15, STR_SYN_LUT_STR_BASE + 15u, STR_SYN_LUT_STR_G, 0u, 0u, 15u)
DECL_OPT_REC(g_opt_lstr16, STR_SYN_LUT_STR_BASE + 16u, STR_SYN_LUT_STR_G, 0u, 0u, 16u)
DECL_OPT_REC(g_opt_lstr17, STR_SYN_LUT_STR_BASE + 17u, STR_SYN_LUT_STR_G, 0u, 0u, 17u)
DECL_OPT_REC(g_opt_lstr18, STR_SYN_LUT_STR_BASE + 18u, STR_SYN_LUT_STR_G, 0u, 0u, 18u)
DECL_OPT_REC(g_opt_lstr19, STR_SYN_LUT_STR_BASE + 19u, STR_SYN_LUT_STR_G, 0u, 0u, 19u)
static struct cmn_setting_node g_lut_str_nodes[20];
static void *g_lut_str_ptrs[20] = {
    &g_lut_str_nodes[0], &g_lut_str_nodes[1], &g_lut_str_nodes[2], &g_lut_str_nodes[3], &g_lut_str_nodes[4], &g_lut_str_nodes[5], &g_lut_str_nodes[6], &g_lut_str_nodes[7], &g_lut_str_nodes[8], &g_lut_str_nodes[9], &g_lut_str_nodes[10], &g_lut_str_nodes[11], &g_lut_str_nodes[12], &g_lut_str_nodes[13], &g_lut_str_nodes[14], &g_lut_str_nodes[15], &g_lut_str_nodes[16], &g_lut_str_nodes[17], &g_lut_str_nodes[18], &g_lut_str_nodes[19]
};
/* Each level-list item (contrast / saturation / highlights / shadows) gets
 * its OWN option nodes: the camera menu stores the current child/selection
 * inside the node, so sharing one node array across four items shows the
 * wrong current value. */
#define DECL_LVL_OPT_SET(NAME) \
    static struct cmn_setting_prop_rec g_##NAME##_recs[7][8]; \
    static struct cmn_setting_props   g_##NAME##_props[7]; \
    static struct cmn_setting_node    g_##NAME##_nodes[7]; \
    static void *g_##NAME##_ptrs[7];
DECL_LVL_OPT_SET(lvl_con)
DECL_LVL_OPT_SET(lvl_sat)
DECL_LVL_OPT_SET(lvl_hl)
DECL_LVL_OPT_SET(lvl_sh)
DECL_OPT_REC(g_opt_lfade0, STR_SYN_LUT_FADE_BASE + 0u, STR_SYN_LUT_FADE_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_lfade1, STR_SYN_LUT_FADE_BASE + 1u, STR_SYN_LUT_FADE_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_lfade2, STR_SYN_LUT_FADE_BASE + 2u, STR_SYN_LUT_FADE_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_lfade3, STR_SYN_LUT_FADE_BASE + 3u, STR_SYN_LUT_FADE_G, 0u, 0u, 3u)
DECL_OPT_REC(g_opt_lfade4, STR_SYN_LUT_FADE_BASE + 4u, STR_SYN_LUT_FADE_G, 0u, 0u, 4u)
DECL_OPT_REC(g_opt_lfade5, STR_SYN_LUT_FADE_BASE + 5u, STR_SYN_LUT_FADE_G, 0u, 0u, 5u)
DECL_OPT_REC(g_opt_lfade6, STR_SYN_LUT_FADE_BASE + 6u, STR_SYN_LUT_FADE_G, 0u, 0u, 6u)
DECL_OPT_REC(g_opt_lfade7, STR_SYN_LUT_FADE_BASE + 7u, STR_SYN_LUT_FADE_G, 0u, 0u, 7u)
DECL_OPT_REC(g_opt_lfade8, STR_SYN_LUT_FADE_BASE + 8u, STR_SYN_LUT_FADE_G, 0u, 0u, 8u)
DECL_OPT_REC(g_opt_lfade9, STR_SYN_LUT_FADE_BASE + 9u, STR_SYN_LUT_FADE_G, 0u, 0u, 9u)
static struct cmn_setting_node g_lut_fade_nodes[10];
static void *g_lut_fade_ptrs[10] = {
    &g_lut_fade_nodes[0], &g_lut_fade_nodes[1], &g_lut_fade_nodes[2], &g_lut_fade_nodes[3], &g_lut_fade_nodes[4], &g_lut_fade_nodes[5], &g_lut_fade_nodes[6], &g_lut_fade_nodes[7], &g_lut_fade_nodes[8], &g_lut_fade_nodes[9]
};
DECL_OPT_REC(g_opt_lmode0, STR_SYN_LUT_MODE_BASE + 0u, STR_SYN_LUT_MODE_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_lmode1, STR_SYN_LUT_MODE_BASE + 1u, STR_SYN_LUT_MODE_G, 0u, 0u, 1u)
DECL_OPT_REC(g_opt_lmode2, STR_SYN_LUT_MODE_BASE + 2u, STR_SYN_LUT_MODE_G, 0u, 0u, 2u)
DECL_OPT_REC(g_opt_lmode3, STR_SYN_LUT_MODE_BASE + 3u, STR_SYN_LUT_MODE_G, 0u, 0u, 3u)
static struct cmn_setting_node g_lut_mode_nodes[4];
static void *g_lut_mode_ptrs[4] = {
    &g_lut_mode_nodes[0], &g_lut_mode_nodes[1], &g_lut_mode_nodes[2], &g_lut_mode_nodes[3]
};
DECL_OPT_REC(g_opt_lscan_done, STR_SYN_LUT_SCAN_DONE, STR_SYN_LUT_SCAN_G, 0u, 0u, 0u)
DECL_OPT_REC(g_opt_lscan_ok,   STR_SYN_LUT_SCAN_OK,   STR_SYN_LUT_SCAN_G, 0u, 0u, 1u)
static struct cmn_setting_node g_lut_scan_nodes[2];
static void *g_lut_scan_ptrs[2] = { &g_lut_scan_nodes[0], &g_lut_scan_nodes[1] };

static const struct cmn_setting_prop_rec g_page3_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 3u },
};
static const struct cmn_setting_props g_page3_props = { g_page3_recs, 3 };

static const struct cmn_setting_prop_rec g_page4_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 4u },
};
static const struct cmn_setting_props g_page4_props = { g_page4_recs, 3 };

static const struct cmn_setting_prop_rec g_page5_recs[] = {
    { 0x00, 0, STR_SYN_TAB_TITLE },
    { 0x06, 0, STR_SYN_TAB_TITLE },
    { 0x0b, 1, 5u },
};
static const struct cmn_setting_props g_page5_props = { g_page5_recs, 3 };



static void zero_node(struct cmn_setting_node *n, unsigned vptr,
                      void **children, int count,
                      const struct cmn_setting_props *props)
{
    n->vptr = vptr;
    n->children = children;
    n->count = count;
    n->properties = props;
    n->parent = NULL;
    n->depth = 0;
    n->selected = -1;
    n->selectable = 1;
    n->physical = -1;
    n->state = 1u;
}

static void init_lvl_opt_table(unsigned node_vptr,
                               struct cmn_setting_prop_rec (*recs)[8],
                               struct cmn_setting_props *props,
                               struct cmn_setting_node *nodes,
                               void **ptrs,
                               uint32_t guide_id)
{
    unsigned i;
    for (i = 0u; i < 7u; i++) {
        uint32_t sid = STR_SYN_LUT_LVL_BASE + i;
        recs[i][0] = (struct cmn_setting_prop_rec){ 0x00, 0, sid };
        recs[i][1] = (struct cmn_setting_prop_rec){ 0x01, 0, 0u };
        recs[i][2] = (struct cmn_setting_prop_rec){ 0x05, 0, 0u };
        recs[i][3] = (struct cmn_setting_prop_rec){ 0x06, 0, guide_id };
        recs[i][4] = (struct cmn_setting_prop_rec){ 0x0b, 1, 0u };
        recs[i][5] = (struct cmn_setting_prop_rec){ 0x0c, 1, 1u };
        recs[i][6] = (struct cmn_setting_prop_rec){ 0x0f, 1, i };
        recs[i][7] = (struct cmn_setting_prop_rec){ 0x10, 1, i };
        props[i].recs = recs[i];
        props[i].count = 8;
        zero_node(&nodes[i], node_vptr, NULL, 0, &props[i]);
        ptrs[i] = &nodes[i];
    }
}

static void build_native_tree_nodes(unsigned node_vptr)
{
    unsigned i;
    static const struct cmn_setting_props *const onoff_props[8] = {
        &g_opt_on_ev_props,  &g_opt_off_ev_props,
        &g_opt_on_dh_props,  &g_opt_off_dh_props,
        &g_opt_on_tch_props, &g_opt_off_tch_props,
        &g_opt_on_lut_props, &g_opt_off_lut_props,
    };

    for (i = 0u; i < 8u; i++)
        zero_node(&g_opt_nodes_onoff[i], node_vptr, NULL, 0, onoff_props[i]);

    zero_node(&g_pb_mode_nodes[0], node_vptr, NULL, 0, &g_opt_pb_m0_props);
    zero_node(&g_pb_mode_nodes[1], node_vptr, NULL, 0, &g_opt_pb_m1_props);
    zero_node(&g_pb_mode_nodes[2], node_vptr, NULL, 0, &g_opt_pb_m2_props);

    zero_node(&g_mask_mode_nodes[0], node_vptr, NULL, 0, &g_opt_mask_m0_props);
    zero_node(&g_mask_mode_nodes[1], node_vptr, NULL, 0, &g_opt_mask_m1_props);
    zero_node(&g_mask_mode_nodes[2], node_vptr, NULL, 0, &g_opt_mask_m2_props);
    zero_node(&g_mask_mode_nodes[3], node_vptr, NULL, 0, &g_opt_mask_m3_props);

    zero_node(&g_mstyle_nodes[0], node_vptr, NULL, 0, &g_opt_mstyle_m0_props);
    zero_node(&g_mstyle_nodes[1], node_vptr, NULL, 0, &g_opt_mstyle_m1_props);
    zero_node(&g_mstyle_nodes[2], node_vptr, NULL, 0, &g_opt_mstyle_m2_props);

    zero_node(&g_sfx_mode_nodes[0], node_vptr, NULL, 0, &g_opt_sfx_m0_props);
    zero_node(&g_sfx_mode_nodes[1], node_vptr, NULL, 0, &g_opt_sfx_m1_props);
    zero_node(&g_sfx_mode_nodes[2], node_vptr, NULL, 0, &g_opt_sfx_m2_props);
    zero_node(&g_sfx_mode_nodes[3], node_vptr, NULL, 0, &g_opt_sfx_m3_props);
    zero_node(&g_scan_opt_nodes[0], node_vptr, NULL, 0, &g_opt_scan_done_props);
    zero_node(&g_scan_opt_nodes[1], node_vptr, NULL, 0, &g_opt_scan_ok_props);

    zero_node(&g_vol_nodes[0], node_vptr, NULL, 0, &g_opt_vol0_props);
    zero_node(&g_vol_nodes[1], node_vptr, NULL, 0, &g_opt_vol1_props);
    zero_node(&g_vol_nodes[2], node_vptr, NULL, 0, &g_opt_vol2_props);

    for (i = 0u; i < A7R3_SFX_MAX_TOTAL; i++) {
        uint32_t sid = STR_SYN_SFX_ITEM_BASE + i;
        g_sfx_opt_recs[i][0] = (struct cmn_setting_prop_rec){ 0x00, 0, sid };
        g_sfx_opt_recs[i][1] = (struct cmn_setting_prop_rec){ 0x01, 0, 0u };
        g_sfx_opt_recs[i][2] = (struct cmn_setting_prop_rec){ 0x05, 0, 0u };
        g_sfx_opt_recs[i][3] = (struct cmn_setting_prop_rec){ 0x06, 0, STR_SYN_SFX_SEL_G };
        g_sfx_opt_recs[i][4] = (struct cmn_setting_prop_rec){ 0x0b, 1, 0u };
        g_sfx_opt_recs[i][5] = (struct cmn_setting_prop_rec){ 0x0c, 1, 1u };
        g_sfx_opt_recs[i][6] = (struct cmn_setting_prop_rec){ 0x0f, 1, i };
        g_sfx_opt_recs[i][7] = (struct cmn_setting_prop_rec){ 0x10, 1, i };
        g_sfx_opt_props[i].recs = g_sfx_opt_recs[i];
        g_sfx_opt_props[i].count = 8;
        zero_node(&g_sfx_opt_nodes[i], node_vptr, NULL, 0, &g_sfx_opt_props[i]);
        g_sfx_opt_ptrs[i] = &g_sfx_opt_nodes[i];
    }

    zero_node(&g_p1_nodes[0], node_vptr, g_ev_opt_ptrs,   2, &g_p1_ev_props);
    zero_node(&g_p1_nodes[1], node_vptr, g_dh_opt_ptrs,   2, &g_p1_dual_props);
    zero_node(&g_p1_nodes[2], node_vptr, g_pb_mode_ptrs,  3, &g_p1_pb_props);
    zero_node(&g_p1_nodes[3], node_vptr, g_tch_opt_ptrs,  2, &g_p1_tch_props);
    zero_node(&g_p1_nodes[4], node_vptr, g_sfx_mode_ptrs, 4, &g_p1_sfx_props);
    zero_node(&g_p1_nodes[5], node_vptr, g_vol_ptrs,      3, &g_p1_vol_props);

    zero_node(&g_p2_nodes[0], node_vptr, g_sfx_opt_ptrs,  A7R3_SFX_MAX_TOTAL, &g_p2_sel_props);
    zero_node(&g_p2_nodes[1], node_vptr, NULL,            0,                  &g_p2_prv_props);
    zero_node(&g_p2_nodes[2], node_vptr, g_scan_opt_ptrs, 2,                  &g_p2_scan_props);
    zero_node(&g_p2_nodes[3], node_vptr, g_mask_mode_ptrs, 4,                 &g_p2_mask_props);
    zero_node(&g_p2_nodes[4], node_vptr, g_mstyle_ptrs,   3,                  &g_p2_mstyle_props);
    zero_node(&g_p2_nodes[5], node_vptr, NULL,            0,                  &g_p2_rst_props);

    for (i = 0u; i < A7R4_LUT_MAX_TOTAL; i++) {
        uint32_t sid = STR_SYN_LUT_ITEM_BASE + i;
        g_lut_opt_recs[i][0] = (struct cmn_setting_prop_rec){ 0x00, 0, sid };
        g_lut_opt_recs[i][1] = (struct cmn_setting_prop_rec){ 0x01, 0, 0u };
        g_lut_opt_recs[i][2] = (struct cmn_setting_prop_rec){ 0x05, 0, 0u };
        g_lut_opt_recs[i][3] = (struct cmn_setting_prop_rec){ 0x06, 0, STR_SYN_LUT_SEL_G };
        g_lut_opt_recs[i][4] = (struct cmn_setting_prop_rec){ 0x0b, 1, 0u };
        g_lut_opt_recs[i][5] = (struct cmn_setting_prop_rec){ 0x0c, 1, 1u };
        g_lut_opt_recs[i][6] = (struct cmn_setting_prop_rec){ 0x0f, 1, i };
        g_lut_opt_recs[i][7] = (struct cmn_setting_prop_rec){ 0x10, 1, i };
        g_lut_opt_props[i].recs = g_lut_opt_recs[i];
        g_lut_opt_props[i].count = 8;
        zero_node(&g_lut_opt_nodes[i], node_vptr, NULL, 0, &g_lut_opt_props[i]);
        g_lut_opt_ptrs[i] = &g_lut_opt_nodes[i];
    }
    for (i = 0u; i < A7R4_LUT_MAX_PACKS; i++) {
        uint32_t sid = STR_SYN_LUT_PACK_BASE + i;
        g_lut_pack_recs[i][0] = (struct cmn_setting_prop_rec){ 0x00, 0, sid };
        g_lut_pack_recs[i][1] = (struct cmn_setting_prop_rec){ 0x01, 0, 0u };
        g_lut_pack_recs[i][2] = (struct cmn_setting_prop_rec){ 0x05, 0, 0u };
        g_lut_pack_recs[i][3] = (struct cmn_setting_prop_rec){ 0x06, 0, STR_SYN_LUT_PACK_G };
        g_lut_pack_recs[i][4] = (struct cmn_setting_prop_rec){ 0x0b, 1, 0u };
        g_lut_pack_recs[i][5] = (struct cmn_setting_prop_rec){ 0x0c, 1, 1u };
        g_lut_pack_recs[i][6] = (struct cmn_setting_prop_rec){ 0x0f, 1, i };
        g_lut_pack_recs[i][7] = (struct cmn_setting_prop_rec){ 0x10, 1, i };
        g_lut_pack_props[i].recs = g_lut_pack_recs[i];
        g_lut_pack_props[i].count = 8;
        zero_node(&g_lut_pack_nodes[i], node_vptr, NULL, 0, &g_lut_pack_props[i]);
        g_lut_pack_ptrs[i] = &g_lut_pack_nodes[i];
    }
    zero_node(&g_lut_str_nodes[0], node_vptr, NULL, 0, &g_opt_lstr0_props);
    zero_node(&g_lut_str_nodes[1], node_vptr, NULL, 0, &g_opt_lstr1_props);
    zero_node(&g_lut_str_nodes[2], node_vptr, NULL, 0, &g_opt_lstr2_props);
    zero_node(&g_lut_str_nodes[3], node_vptr, NULL, 0, &g_opt_lstr3_props);
    zero_node(&g_lut_str_nodes[4], node_vptr, NULL, 0, &g_opt_lstr4_props);
    zero_node(&g_lut_str_nodes[5], node_vptr, NULL, 0, &g_opt_lstr5_props);
    zero_node(&g_lut_str_nodes[6], node_vptr, NULL, 0, &g_opt_lstr6_props);
    zero_node(&g_lut_str_nodes[7], node_vptr, NULL, 0, &g_opt_lstr7_props);
    zero_node(&g_lut_str_nodes[8], node_vptr, NULL, 0, &g_opt_lstr8_props);
    zero_node(&g_lut_str_nodes[9], node_vptr, NULL, 0, &g_opt_lstr9_props);
    zero_node(&g_lut_str_nodes[10], node_vptr, NULL, 0, &g_opt_lstr10_props);
    zero_node(&g_lut_str_nodes[11], node_vptr, NULL, 0, &g_opt_lstr11_props);
    zero_node(&g_lut_str_nodes[12], node_vptr, NULL, 0, &g_opt_lstr12_props);
    zero_node(&g_lut_str_nodes[13], node_vptr, NULL, 0, &g_opt_lstr13_props);
    zero_node(&g_lut_str_nodes[14], node_vptr, NULL, 0, &g_opt_lstr14_props);
    zero_node(&g_lut_str_nodes[15], node_vptr, NULL, 0, &g_opt_lstr15_props);
    zero_node(&g_lut_str_nodes[16], node_vptr, NULL, 0, &g_opt_lstr16_props);
    zero_node(&g_lut_str_nodes[17], node_vptr, NULL, 0, &g_opt_lstr17_props);
    zero_node(&g_lut_str_nodes[18], node_vptr, NULL, 0, &g_opt_lstr18_props);
    zero_node(&g_lut_str_nodes[19], node_vptr, NULL, 0, &g_opt_lstr19_props);
    init_lvl_opt_table(node_vptr, g_lvl_con_recs, g_lvl_con_props, g_lvl_con_nodes, g_lvl_con_ptrs, STR_SYN_LUT_CON_G);
    init_lvl_opt_table(node_vptr, g_lvl_sat_recs, g_lvl_sat_props, g_lvl_sat_nodes, g_lvl_sat_ptrs, STR_SYN_LUT_SAT_G);
    init_lvl_opt_table(node_vptr, g_lvl_hl_recs,  g_lvl_hl_props,  g_lvl_hl_nodes,  g_lvl_hl_ptrs,  STR_SYN_LUT_HL_G);
    init_lvl_opt_table(node_vptr, g_lvl_sh_recs,  g_lvl_sh_props,  g_lvl_sh_nodes,  g_lvl_sh_ptrs,  STR_SYN_LUT_SH_G);
    zero_node(&g_lut_fade_nodes[0], node_vptr, NULL, 0, &g_opt_lfade0_props);
    zero_node(&g_lut_fade_nodes[1], node_vptr, NULL, 0, &g_opt_lfade1_props);
    zero_node(&g_lut_fade_nodes[2], node_vptr, NULL, 0, &g_opt_lfade2_props);
    zero_node(&g_lut_fade_nodes[3], node_vptr, NULL, 0, &g_opt_lfade3_props);
    zero_node(&g_lut_fade_nodes[4], node_vptr, NULL, 0, &g_opt_lfade4_props);
    zero_node(&g_lut_fade_nodes[5], node_vptr, NULL, 0, &g_opt_lfade5_props);
    zero_node(&g_lut_fade_nodes[6], node_vptr, NULL, 0, &g_opt_lfade6_props);
    zero_node(&g_lut_fade_nodes[7], node_vptr, NULL, 0, &g_opt_lfade7_props);
    zero_node(&g_lut_fade_nodes[8], node_vptr, NULL, 0, &g_opt_lfade8_props);
    zero_node(&g_lut_fade_nodes[9], node_vptr, NULL, 0, &g_opt_lfade9_props);
    zero_node(&g_lut_mode_nodes[0], node_vptr, NULL, 0, &g_opt_lmode0_props);
    zero_node(&g_lut_mode_nodes[1], node_vptr, NULL, 0, &g_opt_lmode1_props);
    zero_node(&g_lut_mode_nodes[2], node_vptr, NULL, 0, &g_opt_lmode2_props);
    zero_node(&g_lut_mode_nodes[3], node_vptr, NULL, 0, &g_opt_lmode3_props);
    zero_node(&g_lut_scan_nodes[0], node_vptr, NULL, 0, &g_opt_lscan_done_props);
    zero_node(&g_lut_scan_nodes[1], node_vptr, NULL, 0, &g_opt_lscan_ok_props);

    zero_node(&g_p3_nodes[0], node_vptr, g_lut_opt_ptrs,  A7R4_LUT_MAX_TOTAL, &g_p3_lut_sel_props);
    zero_node(&g_p3_nodes[1], node_vptr, g_lut_str_ptrs, 20,                  &g_p3_lut_str_props);
    zero_node(&g_p3_nodes[2], node_vptr, g_lvl_con_ptrs, 7,                   &g_p3_lut_con_props);
    zero_node(&g_p3_nodes[3], node_vptr, g_lvl_sat_ptrs, 7,                   &g_p3_lut_sat_props);
    zero_node(&g_p3_nodes[4], node_vptr, g_lut_pack_ptrs, A7R4_LUT_MAX_PACKS, &g_p3_lut_pack_props);
    zero_node(&g_p3_nodes[5], node_vptr, g_lut_scan_ptrs, 2,                  &g_p3_lut_scan_props);
    zero_node(&g_p4_nodes[0], node_vptr, g_lut_fade_ptrs, 10,                  &g_p4_lut_fade_props);
    zero_node(&g_p4_nodes[1], node_vptr, g_lvl_hl_ptrs, 7,                    &g_p4_lut_hl_props);
    zero_node(&g_p4_nodes[2], node_vptr, g_lvl_sh_ptrs, 7,                    &g_p4_lut_sh_props);
    zero_node(&g_p4_nodes[3], node_vptr, g_lut_mode_ptrs, 4,                  &g_p4_lut_mode_props);
    zero_node(&g_p4_nodes[4], node_vptr, g_lutopt_ptrs,   2,                  &g_p4_lut_en_props);

    /* ---- page 5: 焦点包围 ---- */
    for (i = 0u; i < A7R4_FBR_COUNT_NUM; i++) {
        uint32_t sid = STR_SYN_FB_COUNT_BASE + i;
        uint32_t val = (uint32_t)(A7R4_FBR_COUNT_MIN + (int)i);
        g_fbr_cnt_recs[i][0] = (struct cmn_setting_prop_rec){ 0x00, 0, sid };
        g_fbr_cnt_recs[i][1] = (struct cmn_setting_prop_rec){ 0x01, 0, 0u };
        g_fbr_cnt_recs[i][2] = (struct cmn_setting_prop_rec){ 0x05, 0, 0u };
        g_fbr_cnt_recs[i][3] = (struct cmn_setting_prop_rec){ 0x06, 0, STR_SYN_FB_COUNT_G };
        g_fbr_cnt_recs[i][4] = (struct cmn_setting_prop_rec){ 0x0b, 1, 0u };
        g_fbr_cnt_recs[i][5] = (struct cmn_setting_prop_rec){ 0x0c, 1, 1u };
        g_fbr_cnt_recs[i][6] = (struct cmn_setting_prop_rec){ 0x0f, 1, val };
        g_fbr_cnt_recs[i][7] = (struct cmn_setting_prop_rec){ 0x10, 1, val };
        g_fbr_cnt_props[i].recs = g_fbr_cnt_recs[i];
        g_fbr_cnt_props[i].count = 8;
        zero_node(&g_fbr_cnt_nodes[i], node_vptr, NULL, 0, &g_fbr_cnt_props[i]);
        g_fbr_cnt_ptrs[i] = &g_fbr_cnt_nodes[i];
    }
    zero_node(&g_fbr_step_nodes[0], node_vptr, NULL, 0, &g_opt_fbr_step0_props);
    zero_node(&g_fbr_step_nodes[1], node_vptr, NULL, 0, &g_opt_fbr_step1_props);
    zero_node(&g_fbr_step_nodes[2], node_vptr, NULL, 0, &g_opt_fbr_step2_props);
    zero_node(&g_fbr_dir_nodes[0],  node_vptr, NULL, 0, &g_opt_fbr_dir0_props);
    zero_node(&g_fbr_dir_nodes[1],  node_vptr, NULL, 0, &g_opt_fbr_dir1_props);
    zero_node(&g_fbr_go_nodes[0],     node_vptr, NULL, 0, &g_opt_fbr_go0_props);
    zero_node(&g_fbr_go_nodes[1],     node_vptr, NULL, 0, &g_opt_fbr_go1_props);
    zero_node(&g_fbr_stopgo_nodes[0], node_vptr, NULL, 0, &g_opt_fbr_stopgo0_props);
    zero_node(&g_fbr_stopgo_nodes[1], node_vptr, NULL, 0, &g_opt_fbr_stopgo1_props);

    zero_node(&g_p5_nodes[0], node_vptr, g_fbr_cnt_ptrs,  A7R4_FBR_COUNT_NUM, &g_p5_fcnt_props);
    zero_node(&g_p5_nodes[1], node_vptr, g_fbr_step_ptrs, 3,                  &g_p5_fstep_props);
    zero_node(&g_p5_nodes[2], node_vptr, g_fbr_dir_ptrs,  2,                  &g_p5_fdir_props);
    zero_node(&g_p5_nodes[3], node_vptr, g_fbr_go_ptrs,     2,                  &g_p5_fstart_props);
    zero_node(&g_p5_nodes[4], node_vptr, g_fbr_stopgo_ptrs, 2,                  &g_p5_fstop_props);

    zero_node(&g_page_nodes[0], node_vptr, g_p1_ptrs, 6, &g_page1_props);
    zero_node(&g_page_nodes[1], node_vptr, g_p2_ptrs, 6, &g_page2_props);
    zero_node(&g_page_nodes[2], node_vptr, g_p3_ptrs, 6, &g_page3_props);
    zero_node(&g_page_nodes[3], node_vptr, g_p4_ptrs, 5, &g_page4_props);
    zero_node(&g_page_nodes[4], node_vptr, g_p5_ptrs, 5, &g_page5_props);

    zero_node(&g_tab7_node, node_vptr, g_tab7_page_ptrs, 5, &g_tab7_props);
}

/* =========================================================================
 * Hook 1: TextSprite::SetString(res_id) -> resolve synthetic UTF-8 strings
 * ========================================================================= */

static unsigned append_cstr(char *dst, unsigned pos, unsigned cap, const char *s)
{
    while (*s && pos + 1u < cap)
        dst[pos++] = *s++;
    dst[pos] = '\0';
    return pos;
}

static unsigned append_uint(char *dst, unsigned pos, unsigned cap, unsigned val)
{
    static const unsigned p10[10] = {
        1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
        10000u, 1000u, 100u, 10u, 1u
    };
    int started = 0;
    unsigned i;
    for (i = 0u; i < 10u; i++) {
        unsigned base = p10[i];
        unsigned d = 0u;
        while (val >= base) {
            val -= base;
            d++;
        }
        if (d > 0u || started || i == 9u) {
            started = 1;
            if (pos + 1u < cap)
                dst[pos++] = (char)('0' + d);
        }
    }
    dst[pos] = '\0';
    return pos;
}

static void format_scan_strings(int cnt)
{
    unsigned ucnt = (cnt < 0) ? 0u : (unsigned)cnt;
    unsigned pos;

    pos = append_uint(g_scan_row_msg, 0u, (unsigned)sizeof(g_scan_row_msg), ucnt);
    append_cstr(g_scan_row_msg, pos, (unsigned)sizeof(g_scan_row_msg), " 个音效");

    if (cnt > 0) {
        pos = append_cstr(g_scan_popup_msg, 0u, (unsigned)sizeof(g_scan_popup_msg), "刷新成功！找到 ");
        pos = append_uint(g_scan_popup_msg, pos, (unsigned)sizeof(g_scan_popup_msg), ucnt);
        append_cstr(g_scan_popup_msg, pos, (unsigned)sizeof(g_scan_popup_msg), " 个音效");
    } else {
        append_cstr(g_scan_popup_msg, 0u, (unsigned)sizeof(g_scan_popup_msg), "刷新成功（未找到WAV）");
    }
}

static void format_lut_scan_strings(int cnt)
{
    unsigned ucnt = (cnt < 0) ? 0u : (unsigned)cnt;
    unsigned pos;

    pos = append_uint(g_lut_scan_row_msg, 0u, (unsigned)sizeof(g_lut_scan_row_msg), ucnt);
    append_cstr(g_lut_scan_row_msg, pos, (unsigned)sizeof(g_lut_scan_row_msg), " 个 LUT");

    if (cnt > 0) {
        pos = append_cstr(g_lut_scan_popup_msg, 0u, (unsigned)sizeof(g_lut_scan_popup_msg), "刷新成功！找到 ");
        pos = append_uint(g_lut_scan_popup_msg, pos, (unsigned)sizeof(g_lut_scan_popup_msg), ucnt);
        append_cstr(g_lut_scan_popup_msg, pos, (unsigned)sizeof(g_lut_scan_popup_msg), " 个 LUT");
    } else if (cnt == 0) {
        append_cstr(g_lut_scan_popup_msg, 0u, (unsigned)sizeof(g_lut_scan_popup_msg), "刷新成功（未找到 LUT 包）");
    } else {
        append_cstr(g_lut_scan_popup_msg, 0u, (unsigned)sizeof(g_lut_scan_popup_msg), "内核模块未加载");
    }
}

static const char *lookup_synthetic_utf8(unsigned res_id)
{
    if (res_id >= STR_SYN_LUT_ITEM_BASE && res_id < STR_SYN_LUT_ITEM_BASE + A7R4_LUT_MAX_TOTAL)
        return a7r4_lut_get_name((int)(res_id - STR_SYN_LUT_ITEM_BASE));
    if (res_id >= STR_SYN_LUT_PACK_BASE && res_id < STR_SYN_LUT_PACK_BASE + A7R4_LUT_MAX_PACKS)
        return a7r4_lut_pack_name((int)(res_id - STR_SYN_LUT_PACK_BASE));
    if (res_id >= STR_SYN_LUT_STR_BASE && res_id < STR_SYN_LUT_STR_BASE + 20u) {
        unsigned idx = res_id - STR_SYN_LUT_STR_BASE;
        static char lbl[20][8];
        if (!lbl[idx][0]) {
            unsigned pos = append_uint(lbl[idx], 0u, 8u, (idx + 1u) * 10u);
            append_cstr(lbl[idx], pos, 8u, "%");
        }
        return lbl[idx];
    }
    if (res_id >= STR_SYN_LUT_LVL_BASE && res_id < STR_SYN_LUT_LVL_BASE + 7u) {
        static const char *const lv[7] = { "-6", "-4", "-2", "0", "+2", "+4", "+6" };
        return lv[res_id - STR_SYN_LUT_LVL_BASE];
    }
    if (res_id >= STR_SYN_LUT_FADE_BASE && res_id < STR_SYN_LUT_FADE_BASE + 10u) {
        static const char *const fd[10] = { "0","1","2","3","4","5","6","7","8","9" };
        return fd[res_id - STR_SYN_LUT_FADE_BASE];
    }
    if (res_id >= STR_SYN_LUT_MODE_BASE && res_id < STR_SYN_LUT_MODE_BASE + 4u) {
        static const char *const md[4] = { "经典", "相对", "PP 叠加", "PP 日志" };
        return md[res_id - STR_SYN_LUT_MODE_BASE];
    }
    if (res_id >= STR_SYN_FB_COUNT_BASE && res_id < STR_SYN_FB_COUNT_BASE + A7R4_FBR_COUNT_NUM) {
        unsigned idx = res_id - STR_SYN_FB_COUNT_BASE;
        static char lbl[A7R4_FBR_COUNT_NUM][8];
        if (!lbl[idx][0]) {
            unsigned pos = append_uint(lbl[idx], 0u, 8u, (unsigned)(A7R4_FBR_COUNT_MIN + (int)idx));
            append_cstr(lbl[idx], pos, 8u, " 张");
        }
        return lbl[idx];
    }
    if (res_id >= STR_SYN_FB_STEP_BASE && res_id < STR_SYN_FB_STEP_BASE + 3u) {
        static const char *const st[3] = { "小", "中", "大" };
        return st[res_id - STR_SYN_FB_STEP_BASE];
    }
    if (res_id >= STR_SYN_FB_DIR_BASE && res_id < STR_SYN_FB_DIR_BASE + 2u) {
        static const char *const dr[2] = { "近→远", "远→近" };
        return dr[res_id - STR_SYN_FB_DIR_BASE];
    }

    if (res_id >= STR_SYN_SFX_ITEM_BASE &&
        res_id < STR_SYN_SFX_ITEM_BASE + A7R3_SFX_MAX_TOTAL) {
        int idx = (int)(res_id - STR_SYN_SFX_ITEM_BASE);
        return a7r3_shutter_sfx_name(idx);
    }

    switch (res_id) {
    case STR_SYN_LUT_SEL_T:   return "选择 LUT";
    case STR_SYN_LUT_SEL_G:   return "选择 LUT（.zplook / .bin），0 为关闭";
    case STR_SYN_LUT_STR_T:   return "LUT 强度";
    case STR_SYN_LUT_STR_G:   return "调节 LUT 作用强度 10%–200%";
    case STR_SYN_LUT_CON_T:   return "LUT 对比度";
    case STR_SYN_LUT_CON_G:   return "调节 LUT 对比度（-6…+6 两档步进）";
    case STR_SYN_LUT_SAT_T:   return "LUT 饱和度";
    case STR_SYN_LUT_SAT_G:   return "调节 LUT 饱和度（-6…+6 两档步进）";
    case STR_SYN_LUT_FADE_T:  return "LUT 褪色";
    case STR_SYN_LUT_FADE_G:  return "提升 LUT 暗部黑位（0…9）";
    case STR_SYN_LUT_HL_T:    return "LUT 高光";
    case STR_SYN_LUT_HL_G:    return "调节 LUT 高光（-6…+6 两档步进）";
    case STR_SYN_LUT_SH_T:    return "LUT 阴影";
    case STR_SYN_LUT_SH_G:    return "调节 LUT 阴影（-6…+6 两档步进）";
    case STR_SYN_LUT_PACK_T:  return "选择 LUT 包";
    case STR_SYN_LUT_PACK_G:  return "选择 SD 卡 /LUT 或 /ZVC 下的 LUT 包";
    case STR_SYN_LUT_SCAN_T:  return "刷新SD卡 LUT 列表";
    case STR_SYN_LUT_SCAN_G:  return "重新扫描卡1/卡2 /LUT 与 /ZVC 下的 .zplook / .bin";
    case STR_SYN_LUT_SCAN_DONE: {
        int cnt = a7r4_lut_count() - 1;
        if (g_lut_popup_opening) {
            if (g_lut_scan_popup_msg[0] == '\0')
                format_lut_scan_strings(cnt);
            return g_lut_scan_popup_msg;
        }
        format_lut_scan_strings(cnt);
        return g_lut_scan_row_msg;
    }
    case STR_SYN_LUT_SCAN_OK: return "确定";
    case STR_SYN_LUT_EN_T:    return "LUT 内核模块";
    case STR_SYN_LUT_EN_G:    return "打开会加载 LUT 内核模块（可能导致相机偶发自动重启）；关闭则停用 LUT、恢复稳定";
    case STR_SYN_LUT_MODE_T:  return "LUT 工作模式";
    case STR_SYN_LUT_MODE_G:  return "选择 LUT 套用方式：经典 / 相对 / PP 叠加 / PP 日志";
    /* ---- page 5 焦点包围 ---- */
    case STR_SYN_FB_COUNT_T:  return "焦点包围张数";
    case STR_SYN_FB_COUNT_G:  return "设置焦点包围拍摄的张数（3-30 张）";
    case STR_SYN_FB_STEP_T:   return "焦点包围步长";
    case STR_SYN_FB_STEP_G:   return "设置每次对焦推进的步长（小 / 中 / 大）";
    case STR_SYN_FB_DIR_T:    return "焦点包围方向";
    case STR_SYN_FB_DIR_G:    return "设置对焦移动方向：近→远 或 远→近";
    case STR_SYN_FB_START_T:  return "开始焦点包围";
    case STR_SYN_FB_START_G: {
        static char g_fbr_start_guide[128];
        unsigned pos;
        int running = a7r4_fbr_is_running();
        pos = append_cstr(g_fbr_start_guide, 0u, (unsigned)sizeof(g_fbr_start_guide),
                          running ? "焦点包围拍摄中：已拍 " : "按当前设置开始焦点包围：");
        if (running) {
            pos = append_uint(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide),
                              (unsigned)a7r4_fbr_shots_done());
            pos = append_cstr(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide), " / ");
            pos = append_uint(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide),
                              (unsigned)a7r4_fbr_get_count());
            pos = append_cstr(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide), " 张（步长");
        } else {
            pos = append_uint(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide),
                              (unsigned)a7r4_fbr_get_count());
            pos = append_cstr(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide), " 张 / 步长");
        }
        pos = append_cstr(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide),
                          a7r4_fbr_step_name(a7r4_fbr_get_step()));
        pos = append_cstr(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide), " / ");
        append_cstr(g_fbr_start_guide, pos, (unsigned)sizeof(g_fbr_start_guide),
                    a7r4_fbr_dir_name(a7r4_fbr_get_dir()));
        return g_fbr_start_guide;
    }
    case STR_SYN_FB_STOP_T:   return "停止焦点包围";
    case STR_SYN_FB_STOP_G:   return "立即停止正在进行的焦点包围拍摄";
    case STR_SYN_FB_GO:       return "立即开始";
    case STR_SYN_FB_STOPGO:   return "立即停止";
    case STR_SYN_FB_CANCEL:   return "取消";
    case STR_SYN_TAB_TITLE:   return "拓展菜单";
    case STR_SYN_EV_SHIELD_T: return "屏蔽曝光补偿波轮";
    case STR_SYN_EV_SHIELD_G: return "将物理曝光补偿拨盘输入始终固定为 0";
    case STR_SYN_DUAL_HUD_T:  return "水平仪与直方图同显";
    case STR_SYN_DUAL_HUD_G:
        return a7r3_dual_hud_has_payload()
            ? "在电子水平仪模式下同步显示实时直方图"
            : "未加载运行期双显载荷，当前为透传模式";
    case STR_SYN_PB_FOCUS_T:  return "相册显示焦点位置";
    case STR_SYN_PB_FOCUS_G:  return "回放照片时在画面上叠加标注对焦点位置";
    case STR_SYN_PB_SMALL:    return "小";
    case STR_SYN_PB_LARGE:    return "大";
    case STR_SYN_TOUCH_T:     return "菜单触摸控制";
    case STR_SYN_TOUCH_G:     return "开启后支持菜单触摸、左右滑动翻页与回放双指缩放";
    case STR_SYN_SFX_EN_T:    return "快门自定义音效";
    case STR_SYN_SFX_EN_G:    return "设置自定义快门音在机械快门或电子快门下的触发模式";
    case STR_SYN_SFX_MODE_OFF:   return "关闭";
    case STR_SYN_SFX_MODE_MECH:  return "机械快门启用";
    case STR_SYN_SFX_MODE_ESHUT: return "电子快门启用";
    case STR_SYN_SFX_MODE_BOTH:  return "均启用";
    case STR_SYN_SFX_VOL_T:   return "快门音效音量";
    case STR_SYN_SFX_VOL_G:   return "调节机身扬声器播放自定义快门音的音量";
    case STR_SYN_SFX_PREV_T:  return "试听当前快门音效";
    case STR_SYN_SFX_PREV_G:  return "立即通过机身扬声器试听当前选择的快门音效";
    case STR_SYN_SFX_SEL_T:   return "选择快门音效";
    case STR_SYN_SFX_SEL_G:   return "选择内置或内存卡 /SHUTTER_SFX/ 目录中的 WAV 音效";
    case STR_SYN_SFX_SCAN_T:  return "刷新SD卡音效列表";
    case STR_SYN_SFX_SCAN_G:  return "重新扫描卡1/卡2 /SHUTTER_SFX/ 下的 PCM WAV 文件";
    case STR_SYN_SFX_SCAN_DONE: {
        int in_popup = g_scan_popup_opening;
        if (!in_popup && VU2_POPUP_OPEN_FLAG_OFF != 0u && g_last_mlt &&
            a7r3_pm_readable(g_last_mlt, VU2_POPUP_OPEN_FLAG_OFF + 4u) &&
            *((const uint8_t *)g_last_mlt + VU2_POPUP_OPEN_FLAG_OFF) == 1u) {
            in_popup = 1;
        }
        if (in_popup) {
            if (g_scan_popup_msg[0] == '\0')
                format_scan_strings(a7r3_shutter_sfx_sd_count());
            return g_scan_popup_msg;
        }
        format_scan_strings(a7r3_shutter_sfx_sd_count());
        return g_scan_row_msg;
    }
    case STR_SYN_SFX_SCAN_OK: return "确定";
    case STR_SYN_MASK_T:            return "实时取景画幅遮罩";
    case STR_SYN_MASK_G:            return "在实时取景画面叠加 4:3、1:1 或 2.35:1 构图遮罩";
    case STR_SYN_MASK_43:           return "4:3";
    case STR_SYN_MASK_11:           return "1:1";
    case STR_SYN_MASK_235:          return "2.35:1";
    case STR_SYN_MASK_STYLE_T:      return "遮罩显示样式";
    case STR_SYN_MASK_STYLE_G:      return "设置画幅遮罩的显示风格：半透明黑边、纯黑遮罩或仅显示框线";
    case STR_SYN_MASK_STYLE_SEMI:   return "半透明";
    case STR_SYN_MASK_STYLE_SOLID:  return "纯黑";
    case STR_SYN_MASK_STYLE_LINE:   return "仅框线";
    case STR_SYN_ON:                return "打开";
    case STR_SYN_OFF:               return "关闭";
    case STR_SYN_RESET_T:     return "恢复全部默认设置";
    case STR_SYN_RESET_G:     return "将拓展菜单所有增强开关与音效选项恢复为默认关闭";
    case STR_SYN_VOL_LOW:     return "低";
    case STR_SYN_VOL_MID:     return "中";
    case STR_SYN_VOL_HIGH:    return "高";
    default:                  return NULL;
    }
}

/* ---- Diagnostic breadcrumbs (persisted via Backup_write) & runtime toggles ----
 * opt mask bits: 1=text hook, 2=mgr hooks, 4=extend menu root, 8=place tab widgets,
 *                16=popup hook. Default all on (0x1f). */
static volatile unsigned g_tab7_opt_mask = 0x1fu;

void a7r3_native_tab7_set_opts(unsigned mask)
{
    g_tab7_opt_mask = mask;
}

#define A7R4_BC_ID 0x01070bffUL

static void tab7_bc(unsigned long code)
{
    unsigned long word = code;
    (void)a7r3_backup_write_blob(A7R4_BC_ID, &word, 4UL);
}

__attribute__((noinline))
static int tab7_popup_open_hook(void *popup, void *open_info, void *node)
{
    if (!(g_tab7_opt_mask & 16u))
        return g_real_popup_open(popup, open_info, node);
    tab7_bc(0x300000UL);
    a7r3_log_hex("SDK_TAB7_POPUP_HIT=",
                 (unsigned long)(node == &g_p2_nodes[2] ? 2u : (node == &g_p2_nodes[0] ? 1u : 0u)));
    if (node == &g_p2_nodes[2]) {
        int cnt = a7r3_shutter_sfx_rescan_sd_sync();
        int rc;
        format_scan_strings(cnt);
        g_scan_popup_opening = 1;
        a7r3_dsb();
        rc = g_real_popup_open(popup, open_info, node);
        g_scan_popup_opening = 0;
        a7r3_dsb();
        return rc;
    }
    if (node == &g_p2_nodes[0] && a7r3_shutter_sfx_sd_count() == 0) {
        int cnt = a7r3_shutter_sfx_rescan_sd_sync();
        format_scan_strings(cnt);
    }
    if (node == &g_p3_nodes[5]) {
        int cnt = a7r4_lut_rescan_sd_sync();
        int rc;
        format_lut_scan_strings(cnt);
        g_lut_popup_opening = 1;
        a7r3_dsb();
        rc = g_real_popup_open(popup, open_info, node);
        g_lut_popup_opening = 0;
        a7r3_dsb();
        return rc;
    }
    return g_real_popup_open(popup, open_info, node);
}

__attribute__((noinline))
static void tab7_text_setstr_hook(void *sprite, unsigned res_id)
{
    if ((g_tab7_opt_mask & 1u) &&
        res_id >= STR_SYN_BASE && res_id <= 0x7f0101ffu && g_real_text_setstr_cstr) {
        const char *utf8 = lookup_synthetic_utf8(res_id);
        if (utf8) {
            static uint8_t txt_logged[64];
            unsigned tb = res_id & 0x1ffu;
            if (!(txt_logged[tb >> 3] & (uint8_t)(1u << (tb & 7u)))) {
                txt_logged[tb >> 3] |= (uint8_t)(1u << (tb & 7u));
                a7r3_log_hex("SDK_LUT_TXT=", (unsigned long)res_id);
            }
            if ((g_text_hits & 7u) == 0u)
                tab7_bc(0x200000UL | (unsigned long)(res_id & 0xfffu));
            g_text_hits++;
            g_real_text_setstr_cstr(sprite, utf8);
            return;
        }
    }
    g_real_text_setstr_id(sprite, res_id);
}

/* =========================================================================
 * Hook 2: PAS_MenuListTab layout update -> place reserved 7th tab widget
 * ========================================================================= */

static volatile unsigned g_mlt_calls;
static volatile int g_mlt_dbg_last_cnt = -999;
static struct cmn_setting_node *g_mlt_root;
static void *g_mlt_root_children7[7];
static void **g_mlt_root_orig_children;   /* native 6-entry children array (for restore on quit) */

static void tab7_link_tree(struct cmn_setting_node *p, int depth)
{
    unsigned i;
    int rank = 0;

    if (!p)
        return;
    p->depth = depth;
    if (p->count > 0 && p->selected <= 0)
        p->selected = 1;
    if (p->count <= 0 || !p->children)
        return;
    if (!a7r3_pm_readable(p->children, (unsigned)p->count * 4u))
        return;
    for (i = 0u; i < (unsigned)p->count; i++) {
        struct cmn_setting_node *c = (struct cmn_setting_node *)p->children[i];
        if (!c || !a7r3_pm_readable(c, sizeof(struct cmn_setting_node)))
            continue;
        c->parent = p;
        c->physical = (int)(i + 1u);
        if (c->state != 0u) {
            rank++;
            c->selectable = rank;
        }
        tab7_link_tree(c, depth + 1);
    }
}

/* Real menu tab root used by PAS_MenuListTab: *(self+0x186ac) is a
 * CmnViewSettingNode whose selectable children are the 6 menu tabs. */
static void tab7_mlt_ensure_root(void *self)
{
    unsigned long u;
    struct cmn_setting_node *n;
    unsigned i;

    if (!self || !a7r3_pm_readable((const uint8_t *)self + 0x186acu, 4u))
        return;
    u = *(const volatile unsigned long *)((const uint8_t *)self + 0x186acu);
    if (!u || !a7r3_pm_readable((const void *)(uintptr_t)u, sizeof(struct cmn_setting_node)))
        return;
    n = (struct cmn_setting_node *)(uintptr_t)u;
    if (n != g_mlt_root) {
        a7r3_log_hex("SDK_TAB7_MLTROOT=", u);
        a7r3_log_hex("SDK_TAB7_MLTROOT_CNT=", (unsigned long)(unsigned)n->count);
        a7r3_log_hex("SDK_TAB7_MLTROOT_DEP=", (unsigned long)(unsigned)n->depth);
        a7r3_log_hex("SDK_TAB7_MLTROOT_PAR=", (unsigned long)(uintptr_t)n->parent);
        a7r3_log_hex("SDK_TAB7_MLTROOT_VP=", (unsigned long)n->vptr);
        a7r3_log_hex("SDK_TAB7_MLTROOT_CH=", (unsigned long)(uintptr_t)n->children);
        a7r3_log_hex("SDK_TAB7_MLTROOT_ST=", (unsigned long)(unsigned)n->state);
    }
    if (g_mlt_root == NULL) {
        /* Already extended by a previous addon instance (same boot, no restore)?
         * Adopt the existing 7-child tree instead of bailing out. */
        if (n->count == 7 && n->children && a7r3_pm_readable(n->children, 7u * 4u)) {
            void *seventh = n->children[6];
            for (i = 0u; i < 6u; i++)
                g_mlt_root_children7[i] = n->children[i];
            g_mlt_root_children7[6] = seventh;
            g_mlt_root = n;
            g_mlt_root_orig_children = NULL;
            a7r3_dsb();
            n->children = g_mlt_root_children7;
            a7r3_dsb();
            a7r3_log_hex("SDK_TAB7_MLTROOT_ADOPT=", (unsigned long)(uintptr_t)seventh);
            return;
        }
        if (n->count != 6 || !n->children || !a7r3_pm_readable(n->children, 6u * 4u))
            return;
        g_mlt_root_orig_children = n->children;
        for (i = 0u; i < 6u; i++)
            g_mlt_root_children7[i] = n->children[i];
        g_mlt_root_children7[6] = &g_tab7_node;
        g_mlt_root = n;
        g_tab7_node.parent = n;
        g_tab7_node.physical = 7;
        g_tab7_node.selectable = 7;
        g_tab7_node.state = 1u;
        tab7_link_tree(&g_tab7_node, (n->depth >= 0 && n->depth < 16) ? (n->depth + 1) : 1);
        a7r3_dsb();
        n->children = g_mlt_root_children7;
        a7r3_dsb();
        n->count = 7;
        a7r3_dsb();
        a7r3_log_hex("SDK_TAB7_MLTROOT_EXT=", 7UL);
    } else if (n == g_mlt_root && n->count == 6) {
        a7r3_dsb();
        if (g_mlt_root_orig_children)
            n->children = g_mlt_root_children7;
        a7r3_dsb();
        n->count = 7;
        a7r3_dsb();
        a7r3_log_hex("SDK_TAB7_MLTROOT_REARM=", 7UL);
    }
}

static int tab7_widget_ok(void *w)
{
    unsigned long vp;

    if (!w || !a7r3_pm_readable(w, 4u))
        return 0;
    vp = *(const volatile unsigned long *)w;
    if (!vp || (vp & 1u) || !a7r3_pm_readable((const void *)(uintptr_t)vp, 0x108u))
        return 0;
    return 1;
}

static void tab7_mlt_unpatch_root(void)
{
    struct cmn_setting_node *n = g_mlt_root;

    if (n && a7r3_pm_readable(n, (unsigned)sizeof(*n))) {
        if (g_mlt_root_orig_children && n->children == g_mlt_root_children7) {
            a7r3_dsb();
            n->children = g_mlt_root_orig_children;
            a7r3_dsb();
        }
        a7r3_dsb();
        n->count = 6;
        a7r3_dsb();
    }
    g_mlt_root = NULL;
    g_mlt_root_orig_children = NULL;
    if (g_root_node && g_orig_root_children && a7r3_pm_readable(g_root_node, (unsigned)sizeof(*g_root_node))) {
        if (g_root_node->children == g_root_children7) {
            a7r3_dsb();
            g_root_node->children = g_orig_root_children;
            a7r3_dsb();
        }
        if (g_root_node->selected >= 6)
            g_root_node->selected = 0;
        a7r3_dsb();
        g_root_node->count = g_orig_root_count;
        a7r3_dsb();
    }
}

__attribute__((noinline))
static int tab7_mlt_update_hook(void *self)
{
    int rc;
    unsigned seq = g_mlt_calls & 0x3ffu;

    tab7_bc(0x010000UL | (unsigned long)seq);
    if (self && (g_tab7_opt_mask & 4u)) {
        tab7_mlt_ensure_root(self);
        tab7_bc(0x020000UL | (unsigned long)seq);
    } else if (!(g_tab7_opt_mask & 4u)) {
        tab7_mlt_unpatch_root();
    }
    rc = g_real_mlt_update(self);
    tab7_bc(0x030000UL | (unsigned long)seq);
    if (self)
        g_last_mlt = self;
    if (self && g_mlt_place_wgt) {
        int tab_cnt = *(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF);
        g_mlt_calls++;
        if (g_mlt_calls <= 6u || tab_cnt != g_mlt_dbg_last_cnt) {
            g_mlt_dbg_last_cnt = tab_cnt;
            a7r3_log_hex("SDK_TAB7_MLT_CALL=", (unsigned long)g_mlt_calls);
            a7r3_log_hex("SDK_TAB7_MLT_TCNT=", (unsigned long)(unsigned)tab_cnt);
            a7r3_log_hex("SDK_TAB7_MLT_RCNT=", g_mlt_root ? (unsigned long)(unsigned)g_mlt_root->count : 0UL);
            a7r3_log_hex("SDK_TAB7_MLT_SELF=", (unsigned long)(uintptr_t)self);
            a7r3_log_hex("SDK_TAB7_MLT_F1E8=", (unsigned long)(unsigned)*(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF + 4));
            a7r3_log_hex("SDK_TAB7_MLT_F1EC=", (unsigned long)(unsigned)*(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF + 8));
            a7r3_log_hex("SDK_TAB7_MLT_F1F0=", (unsigned long)(unsigned)*(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF + 12));
            a7r3_log_hex("SDK_TAB7_MLT_F1F4=", (unsigned long)(unsigned)*(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF + 16));
            a7r3_log_hex("SDK_TAB7_MLT_F1F8=", (unsigned long)(unsigned)*(const int *)((const uint8_t *)self + VU2_MLT_TAB_COUNT_OFF + 20));
        }
        if ((g_tab7_opt_mask & 4u) && g_root_node && g_root_node->count == g_orig_root_count) {
            g_root_node->children = g_root_children7;
            a7r3_dsb();
            g_root_node->count = 7;
            a7r3_dsb();
            a7r3_log_str("SDK_TAB7_REARM\n");
        }
        if (g_mlt_get_row_cnt) {
            int cur_cat = *(const int *)((const uint8_t *)self + VU2_MLT_CUR_CAT_OFF);
            int cur_page = *(const int *)((const uint8_t *)self + VU2_MLT_CUR_PAGE_OFF);
            int row_cnt = g_mlt_get_row_cnt(self, cur_cat, cur_page);
            a7r3_menu_touch_notify_mlt(self, cur_cat, cur_page, row_cnt);
        }
        if (tab_cnt >= 7) {
            static const int16_t rect_tab6[4] = { 533, 0, 91, 66 };
            int16_t rect_bar6[4] = { 533, 0, 91, 66 };
            tab7_bc(0x040000UL | (unsigned long)seq);
            if (g_tab7_opt_mask & 8u) {
            void *w_icon = (void *)((uint8_t *)self + VU2_MLT_TAB6_ICON_OFF);
            void *w_bar  = (void *)((uint8_t *)self + VU2_MLT_TAB6_BAR_OFF);
            void *w_bg   = (void *)((uint8_t *)self + VU2_MLT_TAB_BG_OFF);

            {
                int ok_icon = tab7_widget_ok(w_icon);
                int ok_bar  = tab7_widget_ok(w_bar);
                int ok_bg   = tab7_widget_ok(w_bg);
                if (g_mlt_hits == 0u) {
                    a7r3_log_hex("SDK_TAB7_PLACE_ICON=", (unsigned long)(uintptr_t)w_icon);
                    a7r3_log_hex("SDK_TAB7_PLACE_ICON_VP=", (unsigned long)*(const volatile unsigned long *)w_icon);
                    a7r3_log_hex("SDK_TAB7_PLACE_BAR_VP=", (unsigned long)*(const volatile unsigned long *)w_bar);
                    a7r3_log_hex("SDK_TAB7_PLACE_BG_VP=", (unsigned long)*(const volatile unsigned long *)w_bg);
                    a7r3_log_hex("SDK_TAB7_PLACE_OK=",
                                 ((unsigned long)(ok_icon ? 1u : 0u)) |
                                 ((unsigned long)(ok_bar ? 2u : 0u)) |
                                 ((unsigned long)(ok_bg ? 4u : 0u)));
                    a7r3_log_hex("SDK_TAB7_PLACE_FGSZ=",
                                 ((unsigned long)g_tab7_fg_w << 16) | g_tab7_fg_h);
                }
                if (ok_icon) {
                    if (g_icon_set_scaling)
                        g_icon_set_scaling(w_icon, 1);
                    if (g_icon_set_filter)
                        g_icon_set_filter(w_icon, 1);
                    g_mlt_place_wgt(self, w_icon, rect_tab6, 1);
                }
            }

            if (g_tab7_fg_w > 0u && g_tab7_fg_w <= 160u &&
                g_tab7_fg_h > 0u && g_tab7_fg_h <= 100u) {
                rect_bar6[0] = (int16_t)(533 + ((91 - (int)g_tab7_fg_w) / 2));
                rect_bar6[1] = (int16_t)((66 - (int)g_tab7_fg_h) / 2);
                rect_bar6[2] = (int16_t)g_tab7_fg_w;
                rect_bar6[3] = (int16_t)g_tab7_fg_h;
            }
            if (tab7_widget_ok(w_bar)) {
                if (g_icon_set_scaling)
                    g_icon_set_scaling(w_bar, 0);
                g_mlt_place_wgt(self, w_bar, rect_bar6, 1);
            }

            if (tab7_widget_ok(w_bg)) {
                const unsigned long *vt = (const unsigned long *)(uintptr_t)(*(const volatile unsigned long *)w_bg);
                gen_icon_set_img_fn set_img = (gen_icon_set_img_fn)vt[GEN_ICON_SET_IMG_VT_IDX];
                if (set_img)
                    set_img(w_bg, SONY_TAB_BG_6TAB, 0);
            }
            } /* end opt bit 8 (place widgets) */
            g_mlt_hits++;
            tab7_bc(0x050000UL | (unsigned long)seq);
        }
    }
    return rc;
}

/* =========================================================================
 * Hook 3: CmnViewProcessDataMgr vtable -> pure-RAM get/set/disable/exec
 * ========================================================================= */

static int is_ext_proc(int proc_id)
{
    return proc_id >= PROC_ID_EXT_BASE && proc_id <= PROC_ID_EXT_MAX;
}

__attribute__((noinline))
static int mgr_get_value_hook(void *mgr, int proc_id, int *out_val)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_get_value(mgr, proc_id, out_val);
    if (is_ext_proc(proc_id)) {
        tab7_bc(0x100000UL | (unsigned long)(unsigned)proc_id);
        g_mgr_hits++;
        if (!out_val)
            return 0;
        switch (proc_id) {
        case PROC_ID_EXT_EV_SHIELD:
            *out_val = a7r3_input_get_ev_dial_shield() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_DUAL_HUD:
            *out_val = a7r3_dual_hud_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_PB_FOCUS:
            *out_val = a7r3_pb_focus_get_mode();
            return 1;
        case PROC_ID_EXT_MENU_TOUCH:
            *out_val = a7r3_menu_touch_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_SFX_ENABLE:
            *out_val = a7r3_shutter_sfx_get_mode();
            return 1;
        case PROC_ID_EXT_SFX_VOL:
            *out_val = a7r3_shutter_sfx_get_volume();
            return 1;
        case PROC_ID_EXT_SFX_SELECT:
            *out_val = a7r3_shutter_sfx_get_selected();
            return 1;
        case PROC_ID_EXT_SFX_RESCAN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_FRAME_MASK:
            *out_val = a7r3_frame_mask_get_ratio();
            return 1;
        case PROC_ID_EXT_FRAME_MASK_STYLE:
            *out_val = a7r3_frame_mask_get_style();
            return 1;
        case PROC_ID_EXT_LUT_SELECT:
            *out_val = a7r4_lut_get_selected();
            return 1;
        case PROC_ID_EXT_LUT_STRENGTH:
            *out_val = a7r4_lut_get_strength();
            return 1;
        case PROC_ID_EXT_LUT_CONTRAST:
            *out_val = a7r4_lut_get_contrast();
            return 1;
        case PROC_ID_EXT_LUT_SAT:
            *out_val = a7r4_lut_get_sat();
            return 1;
        case PROC_ID_EXT_LUT_FADE:
            *out_val = a7r4_lut_get_fade();
            return 1;
        case PROC_ID_EXT_LUT_HIGHLIGHTS:
            *out_val = a7r4_lut_get_highlights();
            return 1;
        case PROC_ID_EXT_LUT_SHADOWS:
            *out_val = a7r4_lut_get_shadows();
            return 1;
        case PROC_ID_EXT_LUT_PACK:
            *out_val = a7r4_lut_pack_selected();
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            *out_val = 0;
            return 1;
        case PROC_ID_EXT_LUT_MODE:
            *out_val = a7r4_lut_get_mode();
            return 1;
        case PROC_ID_EXT_LUT_ENABLE:
            *out_val = a7r4_lut_get_enabled() ? 0 : 1;
            return 1;
        case PROC_ID_EXT_FB_COUNT:
            *out_val = a7r4_fbr_get_count();
            return 1;
        case PROC_ID_EXT_FB_STEP:
            *out_val = a7r4_fbr_get_step();
            return 1;
        case PROC_ID_EXT_FB_DIR:
            *out_val = a7r4_fbr_get_dir();
            return 1;
        case PROC_ID_EXT_FB_START:
        case PROC_ID_EXT_FB_STOP:
            *out_val = 0;
            return 1;
        default:
            *out_val = 0;
            return 1;
        }
    }
    return g_real_get_value(mgr, proc_id, out_val);
}

__attribute__((noinline))
static int mgr_set_value_hook(void *mgr, int proc_id, int val)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_set_value(mgr, proc_id, val);
    if (is_ext_proc(proc_id)) {
        tab7_bc(0x110000UL | (unsigned long)(unsigned)proc_id);
        g_mgr_hits++;
        a7r3_log_hex("SDK_TAB7_SET=", ((unsigned long)(unsigned)proc_id << 16) | ((unsigned)val & 0xffffu));
        switch (proc_id) {
        case PROC_ID_EXT_EV_SHIELD:
            a7r3_input_set_ev_dial_shield(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_DUAL_HUD:
            a7r3_dual_hud_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_PB_FOCUS:
            a7r3_pb_focus_set_mode(val);
            return 1;
        case PROC_ID_EXT_MENU_TOUCH:
            a7r3_menu_touch_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_SFX_ENABLE:
            a7r3_shutter_sfx_set_mode(val);
            return 1;
        case PROC_ID_EXT_SFX_VOL:
            a7r3_shutter_sfx_set_volume(val);
            return 1;
        case PROC_ID_EXT_SFX_SELECT:
            if (val >= a7r3_shutter_sfx_count()) {
                int cnt = a7r3_shutter_sfx_rescan_sd_sync();
                format_scan_strings(cnt);
                a7r3_shutter_sfx_select(0);
            } else {
                a7r3_shutter_sfx_select(val);
            }
            return 1;
        case PROC_ID_EXT_SFX_RESCAN:
            return 1;
        case PROC_ID_EXT_FRAME_MASK:
            a7r3_frame_mask_set_ratio(val);
            return 1;
        case PROC_ID_EXT_FRAME_MASK_STYLE:
            a7r3_frame_mask_set_style(val);
            return 1;
        case PROC_ID_EXT_LUT_SELECT:
            if (val >= a7r4_lut_count()) {
                (void)a7r4_lut_rescan_sd_sync();
                a7r4_lut_select(0);
            } else {
                a7r4_lut_select(val);
            }
            return 1;
        case PROC_ID_EXT_LUT_PACK:
            (void)a7r4_lut_pack_select(val);
            return 1;
        case PROC_ID_EXT_LUT_STRENGTH:
            a7r4_lut_set_strength(val);
            return 1;
        case PROC_ID_EXT_LUT_CONTRAST:
            a7r4_lut_set_contrast(val);
            return 1;
        case PROC_ID_EXT_LUT_SAT:
            a7r4_lut_set_sat(val);
            return 1;
        case PROC_ID_EXT_LUT_FADE:
            a7r4_lut_set_fade(val);
            return 1;
        case PROC_ID_EXT_LUT_HIGHLIGHTS:
            a7r4_lut_set_highlights(val);
            return 1;
        case PROC_ID_EXT_LUT_SHADOWS:
            a7r4_lut_set_shadows(val);
            return 1;
        case PROC_ID_EXT_LUT_MODE:
            a7r4_lut_set_mode(val);
            return 1;
        case PROC_ID_EXT_LUT_ENABLE:
            a7r4_lut_set_enabled(val == 0 ? 1 : 0);
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            return 1;
        case PROC_ID_EXT_FB_COUNT:
            a7r4_fbr_set_count(val);
            return 1;
        case PROC_ID_EXT_FB_STEP:
            a7r4_fbr_set_step(val);
            return 1;
        case PROC_ID_EXT_FB_DIR:
            a7r4_fbr_set_dir(val);
            return 1;
        case PROC_ID_EXT_FB_START:
            if (val == 0)
                a7r4_fbr_start();
            return 1;
        case PROC_ID_EXT_FB_STOP:
            if (val == 0)
                a7r4_fbr_stop();
            return 1;
        default:
            return 1;
        }
    }
    return g_real_set_value(mgr, proc_id, val);
}

__attribute__((noinline))
static int mgr_is_grayout_hook(void *mgr, int proc_id)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_is_grayout(mgr, proc_id);
    if (proc_id == PROC_ID_EXT_DUAL_HUD && !a7r3_dual_hud_has_payload())
        return 1;
    if (proc_id >= PROC_ID_EXT_LUT_SELECT && proc_id <= PROC_ID_EXT_LUT_MODE &&
        proc_id != PROC_ID_EXT_LUT_RESCAN && !a7r4_lut_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_FB_START && a7r4_fbr_is_running())
        return 1;
    if (proc_id == PROC_ID_EXT_FB_STOP && !a7r4_fbr_is_running())
        return 1;
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_grayout(mgr, proc_id);
}

__attribute__((noinline))
static int mgr_is_grayout_val_hook(void *mgr, int proc_id, int val)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_is_grayout_val(mgr, proc_id, val);
    if (proc_id == PROC_ID_EXT_DUAL_HUD && !a7r3_dual_hud_has_payload())
        return 1;
    if (proc_id >= PROC_ID_EXT_LUT_SELECT && proc_id <= PROC_ID_EXT_LUT_MODE &&
        proc_id != PROC_ID_EXT_LUT_RESCAN && !a7r4_lut_is_ready())
        return 1;
    if (proc_id == PROC_ID_EXT_FB_START && a7r4_fbr_is_running())
        return 1;
    if (proc_id == PROC_ID_EXT_FB_STOP && !a7r4_fbr_is_running())
        return 1;
    if (proc_id == PROC_ID_EXT_FB_COUNT || proc_id == PROC_ID_EXT_FB_STEP ||
        proc_id == PROC_ID_EXT_FB_DIR) {
        /* 运行中锁住参数选项 */
        return a7r4_fbr_is_running() ? 1 : 0;
    }
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_grayout_val(mgr, proc_id, val);
}

__attribute__((noinline))
static int mgr_is_disable_hook(void *mgr, int proc_id)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_is_disable(mgr, proc_id);
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_disable(mgr, proc_id);
}

__attribute__((noinline))
static int mgr_is_disable_val_hook(void *mgr, int proc_id, int val)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_is_disable_val(mgr, proc_id, val);
    if (proc_id == PROC_ID_EXT_SFX_SELECT) {
        int cnt = a7r3_shutter_sfx_count();
        int vis = (cnt < 2) ? 2 : cnt;
        return (val >= 0 && val < vis) ? 0 : 1;
    }
    if (proc_id == PROC_ID_EXT_LUT_SELECT) {
        int vis = a7r4_lut_count();
        return (val >= 0 && val < vis) ? 0 : 1;
    }
    if (proc_id == PROC_ID_EXT_LUT_PACK) {
        int vis = a7r4_lut_pack_count();
        return (val >= 0 && val < vis) ? 0 : 1;
    }
    if (is_ext_proc(proc_id))
        return 0;
    return g_real_is_disable_val(mgr, proc_id, val);
}

__attribute__((noinline))
static int mgr_exec_hook(void *mgr, int proc_id)
{
    if (!(g_tab7_opt_mask & 2u))
        return g_real_exec(mgr, proc_id);
    if (is_ext_proc(proc_id)) {
        tab7_bc(0x120000UL | (unsigned long)(unsigned)proc_id);
        g_mgr_hits++;
        a7r3_log_hex("SDK_TAB7_EXEC=", (unsigned long)(unsigned)proc_id);
        switch (proc_id) {
        case PROC_ID_EXT_SFX_PREVIEW:
            a7r3_shutter_sfx_preview();
            return 1;
        case PROC_ID_EXT_SFX_RESCAN:
            a7r3_shutter_sfx_rescan_sd();
            return 1;
        case PROC_ID_EXT_LUT_RESCAN:
            (void)a7r4_lut_rescan_sd_sync();
            return 1;
        case PROC_ID_EXT_FB_START:
            a7r4_fbr_start();
            return 1;
        case PROC_ID_EXT_FB_STOP:
            a7r4_fbr_stop();
            return 1;
        case PROC_ID_EXT_RESET_ALL:
            a7r3_input_set_ev_dial_shield(0);
            a7r3_dual_hud_set_enabled(0);
            a7r3_pb_focus_set_mode(0);
            a7r3_menu_touch_set_enabled(0);
            a7r3_frame_mask_set_ratio(0);
            a7r3_frame_mask_set_style(0);
            a7r3_shutter_sfx_reset();
            a7r4_lut_reset();
            a7r4_fbr_reset();
            return 1;
        default:
            return 1;
        }
    }
    return g_real_exec(mgr, proc_id);
}

/* =========================================================================
 * Public Install / Remove / Diagnostics
 * ========================================================================= */


/* =========================================================================
 * A7R4 runtime discovery for .bss-resident globals
 *   On A7R3 both the CmnViewSettingNode root (0xa51c60) and the
 *   CmnViewProcessDataMgr singleton slot (0xa48b10, guard byte at -4)
 *   live in .bss and are created at runtime. We locate them by scanning the
 *   read-write PT_LOAD of viewUnified2.so (vaddr 0x9d2000..0xc2fdc8).
 *   NOTE: the loader splits this PT_LOAD into a file-backed mapping
 *   (..0xba8000 page rounded) and a zero-filled .bss mapping (0xba8000..),
 *   so scanning must walk page-aligned readable runs instead of assuming the
 *   whole segment is one contiguous readable range.
 * ========================================================================= */
#define A7R4_VU2_RW_OFF     0x9d86fcu
#define A7R4_VU2_RW_SIZE    0x25e220u
#define A7R4_VU2_DRRO_OFF   0x9da1b0u
#define A7R4_VU2_DRRO_SIZE  0x8e480u
#define A7R4_VU2_BSS_OFF    0xbae308u

static unsigned long g_a7r4_mgr_inst;
static struct cmn_setting_node *g_a7r4_root;
static unsigned g_a7r4_probe_tries;

struct a7r4_mgr_scan {
    unsigned long vu2_base, want, want_p8, want_m8;
    unsigned long inst;
    unsigned hits, hits_p8, hits_m8;
    int verbose;
};

static void a7r4_mgr_scan_block(struct a7r4_mgr_scan *s, unsigned long lo, unsigned long hi)
{
    unsigned long p;
    for (p = lo; p + 4UL <= hi; p += 4UL) {
        unsigned long w = *(const volatile unsigned long *)(uintptr_t)p;
        if (w == s->want_p8) s->hits_p8++;
        if (w == s->want_m8) s->hits_m8++;
        if (w != s->want)
            continue;
        s->hits++;
        {
            unsigned char gb = 0;
            if (a7r3_pm_readable((const void *)(uintptr_t)(p - 4UL), 4u))
                gb = *(const volatile unsigned char *)(uintptr_t)(p - 4UL);
            if (s->verbose) {
                a7r3_log_hex("SDK_TAB7_MGR_CAND=", p - s->vu2_base);
                a7r3_log_hex("SDK_TAB7_MGR_CANDG=", (unsigned long)gb);
            }
            if (!s->inst && (gb & 1u) != 0u &&
                a7r3_pm_writable((const void *)(uintptr_t)p, 4u))
                s->inst = p;
        }
    }
}

__attribute__((noinline))
static int a7r4_find_mgr_inst(unsigned long vu2_base, unsigned long *out_inst)
{
    unsigned long lo = vu2_base + A7R4_VU2_RW_OFF;
    unsigned long hi = lo + A7R4_VU2_RW_SIZE;
    unsigned long a, run = 0UL, run_end = 0UL;
    unsigned chunks = 0u, okchunks = 0u;
    struct a7r4_mgr_scan s;
    s.vu2_base = vu2_base;
    s.want = vu2_base + VU2_PROC_MGR_VPTR;
    s.want_p8 = s.want + 8UL;
    s.want_m8 = s.want - 8UL;
    s.inst = *out_inst;
    s.hits = s.hits_p8 = s.hits_m8 = 0u;
    s.verbose = (g_a7r4_probe_tries < 2u);

    a = lo;
    while (a < hi) {
        unsigned long psz = (hi - a < 0x1000UL) ? (hi - a) : 0x1000UL;
        int rok = a7r3_pm_readable((const void *)(uintptr_t)a, (unsigned)psz);
        chunks++;
        if (rok) {
            if (!run)
                run = a;
            run_end = a + psz;
            okchunks++;
        }
        if ((!rok || a + 0x1000UL >= hi) && run) {
            a7r4_mgr_scan_block(&s, run, run_end);
            run = 0UL;
        }
        a += 0x1000UL;
    }
    *out_inst = s.inst;
    if (s.verbose) {
        a7r3_log_hex("SDK_TAB7_MGR_CHUNKS=", chunks);
        a7r3_log_hex("SDK_TAB7_MGR_CHUNKS_OK=", okchunks);
    }
    if (s.verbose || s.hits) {
        a7r3_log_hex("SDK_TAB7_MGR_HITS=", s.hits);
        a7r3_log_hex("SDK_TAB7_MGR_HITS_P8=", s.hits_p8);
        a7r3_log_hex("SDK_TAB7_MGR_HITS_M8=", s.hits_m8);
    }
    return s.inst ? 0 : -1;
}

struct a7r4_cand {
    unsigned long p;
    unsigned long ch;
    unsigned long vp;
    unsigned c[6];
    unsigned tot, mn;
};

struct a7r4_root_scan {
    unsigned long vu2_base;
    unsigned long mod_base;
    unsigned long id;
    struct cmn_setting_node *root;
    struct cmn_setting_node *walkroot;
    struct a7r4_cand cands[64];
    unsigned ncand;
    unsigned loose, c6, r8;
    unsigned wk_logged;
    int verbose;
};

static int a7r4_vptr_like(unsigned long vp);

/* Walk up the CmnViewSettingNode.parent chain from a real child node until
 * parent == NULL -> that is the menu tree root. */
static void a7r4_scan_walk_root(struct a7r4_root_scan *s, const struct cmn_setting_node *start)
{
    const struct cmn_setting_node *cur = start;
    unsigned steps = 0u;
    int logit = s->verbose && s->wk_logged < 2u;
    while (cur && steps < 24u) {
        struct cmn_setting_node t;
        if (!a7r3_pm_readable(cur, (unsigned)sizeof(t)))
            break;
        t = *cur;
        if (logit) {
            a7r3_log_hex("SDK_TAB7_WK_ADDR=", (unsigned long)(uintptr_t)cur);
            a7r3_log_hex("SDK_TAB7_WK_CNT=", (unsigned long)t.count);
            a7r3_log_hex("SDK_TAB7_WK_DEP=", (unsigned long)t.depth);
            a7r3_log_hex("SDK_TAB7_WK_VP=", (unsigned long)t.vptr);
            a7r3_log_hex("SDK_TAB7_WK_CH=", (unsigned long)(uintptr_t)t.children);
            a7r3_log_hex("SDK_TAB7_WK_PAR=", (unsigned long)(uintptr_t)t.parent);
        }
        if (!t.parent)
            break;
        cur = (const struct cmn_setting_node *)t.parent;
        steps++;
    }
    if (logit) {
        s->wk_logged++;
        a7r3_log_hex("SDK_TAB7_WK_STEPS=", steps);
    }
    if (cur && a7r3_pm_readable(cur, (unsigned)sizeof(*cur))) {
        const struct cmn_setting_node *r = cur;
        if (r->count == 6 && r->children && a7r3_pm_readable(r->children, 6u * 4u) &&
            a7r3_pm_writable(r, (unsigned)sizeof(*r)) &&
            a7r4_vptr_like((unsigned long)r->vptr)) {
            if (!s->walkroot) {
                s->walkroot = (struct cmn_setting_node *)(uintptr_t)r;
                a7r3_log_hex("SDK_TAB7_WROOT=", (unsigned long)(uintptr_t)r);
                a7r3_log_hex("SDK_TAB7_WROOT_CNT=", (unsigned long)r->count);
                a7r3_log_hex("SDK_TAB7_WROOT_DEP=", (unsigned long)r->depth);
                a7r3_log_hex("SDK_TAB7_WROOT_PAR=", (unsigned long)(uintptr_t)r->parent);
            }
        }
    }
}

/* A7R4: node vtables may live in other modules (e.g. CautionConfig.so),
 * so only verify that the vptr looks like an Itanium C++ vptr:
 * readable, -8 offset-to-top == 0, -4 RTTI ptr readable. */
static int a7r4_vptr_like(unsigned long vp)
{
    unsigned long off, ti;
    if (!vp || (vp & 3u) != 0u)
        return 0;
    if (!a7r3_pm_readable((const void *)(uintptr_t)(vp - 8UL), 12u))
        return 0;
    off = *(const volatile unsigned long *)(uintptr_t)(vp - 8UL);
    ti  = *(const volatile unsigned long *)(uintptr_t)(vp - 4UL);
    if (off != 0UL)
        return 0;
    if (!ti || (ti & 3u) != 0u || !a7r3_pm_readable((const void *)(uintptr_t)ti, 4u))
        return 0;
    return 1;
}

static void a7r4_root_scan_block(struct a7r4_root_scan *s, unsigned long lo, unsigned long hi)
{
    unsigned long p;
    for (p = lo; p + sizeof(struct cmn_setting_node) <= hi; p += 4UL) {
        struct cmn_setting_node n;
        unsigned i, rsn = 0u;
        n = *(const struct cmn_setting_node *)(uintptr_t)p;
        if (n.count != 6u) {
            if (n.count >= 2 && n.count <= 12 && n.parent == NULL && n.depth == 0 &&
                n.children != NULL && a7r4_vptr_like((unsigned long)n.vptr)) {
                s->r8++;
                if (s->verbose && s->r8 <= 8u) {
                    a7r3_log_hex("SDK_TAB7_R8_MOD=", s->id);
                    a7r3_log_hex("SDK_TAB7_R8_OFF=", p);
                    a7r3_log_hex("SDK_TAB7_R8_CNT=", (unsigned long)n.count);
                    a7r3_log_hex("SDK_TAB7_R8_VP=", (unsigned long)n.vptr);
                    a7r3_log_hex("SDK_TAB7_R8_CH=", (unsigned long)(uintptr_t)n.children);
                    a7r3_log_hex("SDK_TAB7_R8_PAR=", (unsigned long)(uintptr_t)n.parent);
                }
            }
            continue;
        }
        if (!a7r4_vptr_like((unsigned long)n.vptr)) {
            if (s->verbose && s->c6 < 4u) {
                s->c6++;
                a7r3_log_hex("SDK_TAB7_C6_MOD=", s->id);
                a7r3_log_hex("SDK_TAB7_C6_OFF=", p - s->mod_base);
                a7r3_log_hex("SDK_TAB7_C6_VP=", (unsigned long)n.vptr);
            }
            continue;
        }
        /* count==6 + plausible vptr */
        if (n.parent != NULL) rsn = 1u;
        else if (n.depth != 0) rsn = 2u;
        else if (!n.children) rsn = 3u;
        else if (!a7r3_pm_readable(n.children, 6u * 4u)) rsn = 4u;
        else if (!a7r3_pm_writable((const void *)(uintptr_t)p, (unsigned)sizeof(n))) rsn = 5u;
        if (rsn == 0u) {
            /* A7R4 real menu root: its 6 children are tab-layer nodes (depth==1). */
            unsigned tabs = 0u, totc = 0u;
            for (i = 0u; i < 6u; i++) {
                const struct cmn_setting_node *c =
                    ((const struct cmn_setting_node * const *)(const void *)n.children)[i];
                if (c && a7r3_pm_readable(c, (unsigned)sizeof(*c)) &&
                    a7r4_vptr_like((unsigned long)c->vptr) && c->depth == 1) {
                    tabs++;
                    totc += (c->count > 0) ? (unsigned)c->count : 0u;
                }
            }
            if (s->verbose && tabs >= 4u) {
                a7r3_log_hex("SDK_TAB7_TR_MOD=", s->id);
                a7r3_log_hex("SDK_TAB7_TR_OFF=", p - s->mod_base);
                a7r3_log_hex("SDK_TAB7_TR_TABS=", tabs);
                a7r3_log_hex("SDK_TAB7_TR_TOT=", totc);
            }
            if (tabs == 6u && !s->root) {
                s->root = (struct cmn_setting_node *)(uintptr_t)p;
                a7r3_log_hex("SDK_TAB7_TROOT=", p);
                a7r3_log_hex("SDK_TAB7_TROOT_TOT=", totc);
                continue;
            }
            /* first pass: children readable + vptr + parent backlink */
            for (i = 0u; i < 6u; i++) {
                const struct cmn_setting_node *c =
                    ((const struct cmn_setting_node * const *)(const void *)n.children)[i];
                if (!c || !a7r3_pm_readable(c, (unsigned)sizeof(*c))) { rsn = 6u; break; }
                if ((unsigned long)c->vptr != 0UL && !a7r4_vptr_like((unsigned long)c->vptr)) { rsn = 7u; break; }
                if (c->parent != (const struct cmn_setting_node *)(uintptr_t)p) { rsn = 8u; break; }
            }
        }
        if (rsn != 0u) {
            s->loose++;
            if (s->verbose && s->loose <= 8u) {
                a7r3_log_hex("SDK_TAB7_LOOSE_MOD=", s->id);
                a7r3_log_hex("SDK_TAB7_LOOSE_OFF=", p - s->mod_base);
                a7r3_log_hex("SDK_TAB7_LOOSE_WHY=", rsn);
                a7r3_log_hex("SDK_TAB7_LOOSE_VP=", (unsigned long)n.vptr);
                a7r3_log_hex("SDK_TAB7_LOOSE_CH=", (unsigned long)(uintptr_t)n.children);
                a7r3_log_hex("SDK_TAB7_LOOSE_PROPS=", (unsigned long)(uintptr_t)n.properties);
            }
            if (s->verbose && rsn == 8u && s->loose <= 3u && n.children &&
                a7r3_pm_readable(n.children, 6u * 4u)) {
                unsigned k;
                for (k = 0u; k < 6u; k++) {
                    const struct cmn_setting_node *c =
                        ((const struct cmn_setting_node * const *)(const void *)n.children)[k];
                    struct cmn_setting_node cn;
                    if (!c || !a7r3_pm_readable(c, (unsigned)sizeof(cn))) {
                        a7r3_log_hex("SDK_TAB7_L8_CP=", (unsigned long)(uintptr_t)c);
                        continue;
                    }
                    cn = *c;
                    a7r3_log_hex("SDK_TAB7_L8_CP=", (unsigned long)(uintptr_t)c);
                    a7r3_log_hex("SDK_TAB7_L8_CPAR=", (unsigned long)(uintptr_t)cn.parent);
                    a7r3_log_hex("SDK_TAB7_L8_CCNT=", (unsigned long)cn.count);
                    a7r3_log_hex("SDK_TAB7_L8_CDEP=", (unsigned long)cn.depth);
                    a7r3_log_hex("SDK_TAB7_L8_CVP=", (unsigned long)cn.vptr);
                    a7r3_log_hex("SDK_TAB7_L8_CCH=", (unsigned long)(uintptr_t)cn.children);
                }
            }
            if (!s->walkroot && n.children && a7r3_pm_readable(n.children, 6u * 4u)) {
                const struct cmn_setting_node *c0 =
                    ((const struct cmn_setting_node * const *)(const void *)n.children)[0];
                if (c0)
                    a7r4_scan_walk_root(s, c0);
            }
            continue;
        }
        {
            struct a7r4_cand cd;
            unsigned tot = 0u, mn = 0xffffffffu;
            cd.p = p;
            cd.ch = (unsigned long)(uintptr_t)n.children;
            cd.vp = (unsigned long)n.vptr;
            for (i = 0u; i < 6u; i++) {
                const struct cmn_setting_node *c =
                    ((const struct cmn_setting_node * const *)(const void *)n.children)[i];
                unsigned cc = (c->count > 0) ? (unsigned)c->count : 0u;
                cd.c[i] = cc;
                tot += cc;
                if (cc < mn) mn = cc;
            }
            cd.tot = tot;
            cd.mn = (mn == 0xffffffffu) ? 0u : mn;
            if (s->ncand < 64u)
                s->cands[s->ncand++] = cd;
            if (s->verbose && s->ncand <= 16u) {
                a7r3_log_hex("SDK_TAB7_CAND_OFF=", p);
                a7r3_log_hex("SDK_TAB7_CAND_TOT=", tot);
                a7r3_log_hex("SDK_TAB7_CAND_MIN=", cd.mn);
                for (i = 0u; i < 6u; i++) {
                    a7r3_log_hex("SDK_TAB7_CAND_CI=", ((unsigned long)i << 28) | (cd.c[i] & 0x0fffffffu));
                }
            }
        }
    }
}

static void a7r4_find_menu_root(struct a7r4_root_scan *s, unsigned long base,
                                unsigned long off, unsigned long size, unsigned long id)
{
    unsigned long lo = base + off;
    unsigned long hi = lo + size;
    unsigned long a, run = 0UL, run_end = 0UL;
    unsigned chunks = 0u, okchunks = 0u;
    s->mod_base = base;
    s->id = id;
    a = lo;
    while (a < hi) {
        unsigned long psz = (hi - a < 0x1000UL) ? (hi - a) : 0x1000UL;
        int rok = a7r3_pm_readable((const void *)(uintptr_t)a, (unsigned)psz);
        chunks++;
        if (rok) {
            if (!run)
                run = a;
            run_end = a + psz;
            okchunks++;
        }
        if ((!rok || a + 0x1000UL >= hi) && run) {
            a7r4_root_scan_block(s, run, run_end);
            run = 0UL;
        }
        a += 0x1000UL;
    }
    if (s->verbose) {
        a7r3_log_hex("SDK_TAB7_ROOTR_MOD=", id);
        a7r3_log_hex("SDK_TAB7_ROOTR_CHUNKS=", chunks);
        a7r3_log_hex("SDK_TAB7_ROOTR_OK=", okchunks);
    }
}

int a7r3_native_tab7_probe(void)
{
    unsigned long vu2;
    if (g_a7r4_mgr_inst && g_a7r4_root)
        return 1;
    vu2 = a7r3_mod_base("/viewUnified2.so");
    if (!vu2)
        return 0;
    if (g_a7r4_probe_tries == 0u) {
        int wi;
        a7r3_log_hex("SDK_TAB7_MAPS_LEN=", (unsigned long)a7r3_maps_last_len());
        a7r3_log_hex("SDK_TAB7_MAPS_TRUNC=", (unsigned long)a7r3_maps_was_truncated());
        a7r3_log_hex("SDK_TAB7_VU2_BASE=", vu2);
        for (wi = 0; wi < 8; wi++) {
            unsigned long w = 0;
            const void *pa = (const void *)(vu2 + A7R4_VU2_BSS_OFF + (unsigned long)wi * 4UL);
            if (a7r3_pm_readable(pa, 4u))
                w = *(const volatile unsigned long *)pa;
            a7r3_log_hex("SDK_TAB7_BSSI=", (unsigned long)wi);
            a7r3_log_hex("SDK_TAB7_BSSW=", w);
        }
    }
    if (!g_a7r4_mgr_inst) {
        unsigned long inst = 0UL;
        if (a7r4_find_mgr_inst(vu2, &inst) == 0 && inst) {
            g_a7r4_mgr_inst = inst;
            a7r3_log_hex("SDK_TAB7_MGR_OFF=", inst - vu2);
            a7r3_log_hex("SDK_TAB7_MGR_GUARD=", (unsigned long)*(volatile unsigned char *)(uintptr_t)(inst - 4UL));
        }
    }
    if (!g_a7r4_root) {
        static const struct {
            const char *needle;
            unsigned long off, size;
        } mods[] = {
            { "/viewUnified2.so", 0x009d86fcUL, 0x0025e220UL },
            { "/CautionConfig.so", 0x00dd5000UL, 0x0022ed14UL },
            { "/viewUnified4.so", 0x002df000UL, 0x000325acUL },
            { "/viewUnified3.so", 0x000d14b8UL, 0x0000e08cUL },
            { "/viewUnified7.so", 0x0006f068UL, 0x000210c4UL },
            { "/viewUnified6.so", 0x000894bcUL, 0x0000f7b4UL },
            { "/viewUnified8.so", 0x00046000UL, 0x00004b3cUL },
        };
        static struct a7r4_root_scan s;
        unsigned mi;
        s.vu2_base = vu2;
        s.root = NULL;
        s.walkroot = NULL;
        s.ncand = 0u;
        s.loose = s.c6 = s.r8 = 0u;
        s.wk_logged = 0u;
        s.mod_base = vu2;
        s.id = 0u;
        s.verbose = (g_a7r4_probe_tries < 2u);
        for (mi = 0; mi < (unsigned)(sizeof(mods) / sizeof(mods[0])) && !s.root; mi++) {
            unsigned long mb = (mi == 0u) ? vu2 : a7r3_mod_base(mods[mi].needle);
            if (!mb)
                continue;
            a7r4_find_menu_root(&s, mb, mods[mi].off, mods[mi].size, (unsigned long)mi);
        }
        if (!s.root && s.walkroot)
            s.root = s.walkroot;
        a7r3_log_hex("SDK_TAB7_ROOT_LOOSE=", s.loose);
        a7r3_log_hex("SDK_TAB7_ROOT_R8=", s.r8);
        a7r3_log_hex("SDK_TAB7_ROOT_NCAND=", s.ncand);
        if (s.root) {
            g_a7r4_root = s.root;
            a7r3_log_hex("SDK_TAB7_ROOT_OFF=", (unsigned long)((const unsigned char *)s.root - (const unsigned char *)(uintptr_t)vu2));
            a7r3_log_hex("SDK_TAB7_ROOT_ABS=", (unsigned long)(uintptr_t)s.root);
            a7r3_log_hex("SDK_TAB7_ROOT_CNT=", (unsigned long)g_a7r4_root->count);
            a7r3_log_hex("SDK_TAB7_ROOT_VP=", (unsigned long)g_a7r4_root->vptr);
            a7r3_log_hex("SDK_TAB7_ROOT_CH=", (unsigned long)(uintptr_t)g_a7r4_root->children);
            a7r3_log_hex("SDK_TAB7_ROOT_DEP=", (unsigned long)g_a7r4_root->depth);
            a7r3_log_hex("SDK_TAB7_ROOT_PAR=", (unsigned long)(uintptr_t)g_a7r4_root->parent);
            a7r3_log_hex("SDK_TAB7_ROOT_SRC=", 2UL);
        } else if (s.ncand > 0u) {
            unsigned bi = 0u, i;
            for (i = 1u; i < s.ncand; i++) {
                if (s.cands[i].tot > s.cands[bi].tot ||
                    (s.cands[i].tot == s.cands[bi].tot && s.cands[i].mn > s.cands[bi].mn))
                    bi = i;
            }
            {
                unsigned long off;
                for (i = 0u; i < s.ncand && i < 16u; i++) {
                    if (i == bi) continue;
                    a7r3_log_hex("SDK_TAB7_CANDX=", s.cands[i].p);
                    a7r3_log_hex("SDK_TAB7_CANDX_TOT=", s.cands[i].tot);
                }
                off = s.cands[bi].p;
                g_a7r4_root = (struct cmn_setting_node *)(uintptr_t)off;
                a7r3_log_hex("SDK_TAB7_ROOT_SRC=", 1UL);
                a7r3_log_hex("SDK_TAB7_ROOT_BEST=", off);
                a7r3_log_hex("SDK_TAB7_ROOT_TOT=", s.cands[bi].tot);
                a7r3_log_hex("SDK_TAB7_ROOT_MIN=", s.cands[bi].mn);
                a7r3_log_hex("SDK_TAB7_ROOT_OFF=", off - vu2);
                a7r3_log_hex("SDK_TAB7_ROOT_CNT=", (unsigned long)g_a7r4_root->count);
                a7r3_log_hex("SDK_TAB7_ROOT_VP=", (unsigned long)g_a7r4_root->vptr);
                a7r3_log_hex("SDK_TAB7_ROOT_CH=", (unsigned long)(uintptr_t)g_a7r4_root->children);
            }
        }
    }
    g_a7r4_probe_tries++;
    return (g_a7r4_mgr_inst && g_a7r4_root) ? 1 : 0;
}

int a7r3_native_tab7_install(void)
{
    unsigned long vu2_base, obj_base;
    struct cmn_setting_node *root;
    volatile unsigned char *mgr_guard;
    volatile unsigned long *mgr_inst;
    volatile unsigned long *mlt_slot;
    volatile unsigned long *text_slot;
    const unsigned long *orig_mgr_vt;
    unsigned i;

    if (g_tab7_installed)
        return 0;

    {
        unsigned long prev = 0UL, rb = 0UL;
        int rrc = a7r3_backup_read_word(A7R4_BC_ID, &prev);
        a7r3_log_hex("SDK_BC_READ_RC=", (unsigned long)(long)rrc);
        a7r3_log_hex("SDK_BC_PREV=", prev);
        tab7_bc(0x00D1A6UL);
        a7r3_backup_read_word(A7R4_BC_ID, &rb);
        a7r3_log_hex("SDK_BC_RB=", rb);
    }

    vu2_base = a7r3_mod_base("/viewUnified2.so");
    obj_base = a7r3_mod_base("/libObj.so");
    if (!vu2_base || !obj_base) {
        a7r3_log_str("SDK_TAB7_NO_MOD\n");
        return -1;
    }
    g_vu2_base = vu2_base;
    g_obj_base = obj_base;
    g_icon_set_scaling = (gen_icon_set_bool_fn)(obj_base + LIBOBJ_ICON_SET_SCALING);
    g_icon_set_filter  = (gen_icon_set_bool_fn)(obj_base + LIBOBJ_ICON_SET_FILTER);

    {
        res_get_img_size_fn get_sz = (res_get_img_size_fn)(obj_base + LIBOBJ_RES_GET_IMG_SIZE);
        uint16_t bg_w = 0u, bg_h = 0u, ref_w = 0u, ref_h = 0u;
        g_tab7_fg_w = 0u;
        g_tab7_fg_h = 0u;
        get_sz(SONY_TAB7_BG_NORM, &bg_w, &bg_h);
        get_sz(SONY_TAB7_FG_ICON, &g_tab7_fg_w, &g_tab7_fg_h);
        get_sz(0x020cc117u, &ref_w, &ref_h);
        a7r3_log_hex("SDK_TAB7_BG_SZ=", ((unsigned long)bg_w << 16) | bg_h);
        a7r3_log_hex("SDK_TAB7_FG_SZ=", ((unsigned long)g_tab7_fg_w << 16) | g_tab7_fg_h);
        a7r3_log_hex("SDK_TAB7_REF_SZ=", ((unsigned long)ref_w << 16) | ref_h);
    }

    /* 1. Locate & verify CmnViewSettingNode menu root (runtime .bss object) */
    if (!a7r3_native_tab7_probe() || !g_a7r4_root) {
        a7r3_log_str("SDK_TAB7_NOT_READY\n");
        return -2;
    }
    root = g_a7r4_root;
    if (!a7r3_pm_writable(root, sizeof(*root)) ||
        root->count != 6 || !root->children ||
        !a7r3_pm_readable(root->children, 6u * sizeof(void *))) {
        a7r3_log_str("SDK_TAB7_BAD_ROOT\n");
        return -2;
    }

    /* 2. Hook TextSprite::SetString(res_id) GOT in libObj.so */
    text_slot = (volatile unsigned long *)(obj_base + LIBOBJ_TEXT_SETSTR_ID_GOT);
    if (!a7r3_pm_writable((const void *)text_slot, 4u)) {
        a7r3_log_str("SDK_TAB7_BAD_TEXT_GOT\n");
        return -3;
    }
    g_orig_text_setstr_got = *text_slot;
    g_real_text_setstr_id = (text_setstr_id_fn)(obj_base + LIBOBJ_TEXT_SETSTR_ID_REAL);
    g_real_text_setstr_cstr = (text_setstr_cstr_fn)(obj_base + LIBOBJ_TEXT_SETSTR_CSTR_REAL);
    a7r3_dsb();
    *text_slot = (unsigned long)(uintptr_t)&tab7_text_setstr_hook;
    a7r3_dsb();
    g_text_setstr_got = text_slot;
    a7r3_log_hex("SDK_TAB7_TEXT_HOOK=", 1UL);

    /* 3. Hook CmnViewProcessDataMgr singleton vptr (runtime .bss slot) */
    mgr_inst  = (volatile unsigned long *)(uintptr_t)g_a7r4_mgr_inst;
    mgr_guard = (volatile unsigned char *)(uintptr_t)(g_a7r4_mgr_inst - 4UL);
    if (!mgr_inst ||
        !a7r3_pm_readable((const void *)mgr_guard, 8u) ||
        (*mgr_guard & 1u) == 0u ||
        !a7r3_pm_writable((const void *)mgr_inst, 4u) ||
        *mgr_inst != (vu2_base + VU2_PROC_MGR_VPTR)) {
        a7r3_log_hex("SDK_TAB7_MGR_ERR=", (mgr_inst && a7r3_pm_readable((const void *)mgr_inst, 4u)) ? *mgr_inst : 0UL);
        a7r3_native_tab7_remove();
        return -4;
    }
    orig_mgr_vt = (const unsigned long *)(vu2_base + VU2_PROC_MGR_VPTR - 8UL);
    if (!a7r3_pm_readable(orig_mgr_vt, PROC_MGR_VT_COPY_WORDS * 4u)) {
        a7r3_native_tab7_remove();
        return -4;
    }
    for (i = 0u; i < PROC_MGR_VT_COPY_WORDS; i++)
        g_mgr_vt_raw[i] = orig_mgr_vt[i];

    g_real_get_value      = (mgr_get_value_fn)orig_mgr_vt[2u + 3u];
    g_real_is_grayout     = (mgr_query_fn)    orig_mgr_vt[2u + 9u];
    g_real_is_grayout_val = (mgr_query_val_fn)orig_mgr_vt[2u + 11u];
    g_real_is_disable     = (mgr_query_fn)    orig_mgr_vt[2u + 13u];
    g_real_is_disable_val = (mgr_query_val_fn)orig_mgr_vt[2u + 14u];
    g_real_set_value      = (mgr_set_value_fn)orig_mgr_vt[2u + 17u];
    g_real_exec           = (mgr_exec_fn)     orig_mgr_vt[2u + 21u];

    g_mgr_vt_raw[2u + 3u]  = (unsigned long)(uintptr_t)&mgr_get_value_hook;
    g_mgr_vt_raw[2u + 9u]  = (unsigned long)(uintptr_t)&mgr_is_grayout_hook;
    g_mgr_vt_raw[2u + 11u] = (unsigned long)(uintptr_t)&mgr_is_grayout_val_hook;
    g_mgr_vt_raw[2u + 13u] = (unsigned long)(uintptr_t)&mgr_is_disable_hook;
    g_mgr_vt_raw[2u + 14u] = (unsigned long)(uintptr_t)&mgr_is_disable_val_hook;
    g_mgr_vt_raw[2u + 17u] = (unsigned long)(uintptr_t)&mgr_set_value_hook;
    g_mgr_vt_raw[2u + 21u] = (unsigned long)(uintptr_t)&mgr_exec_hook;

    g_orig_mgr_vptr = *mgr_inst;
    g_mgr_vptr_slot = mgr_inst;
    a7r3_dsb();
    *mgr_inst = (unsigned long)(uintptr_t)&g_mgr_vt_raw[2];
    a7r3_dsb();
    a7r3_log_hex("SDK_TAB7_MGR_HOOK=", 1UL);

    /* 4. Hook PAS_MenuListTab layout updater vtable slot */
    mlt_slot = (volatile unsigned long *)(vu2_base + VU2_MLT_UPDATE_SLOT);
    if (!a7r3_pm_writable((const void *)mlt_slot, 4u) ||
        *mlt_slot != (vu2_base + VU2_MLT_UPDATE_REAL)) {
        a7r3_log_hex("SDK_TAB7_MLT_MISMATCH=", a7r3_pm_readable((const void *)mlt_slot, 4u) ? *mlt_slot : 0UL);
        a7r3_native_tab7_remove();
        return -5;
    }
    g_orig_mlt_update = *mlt_slot;
    g_real_mlt_update = (mlt_update_fn)(vu2_base + VU2_MLT_UPDATE_REAL);
    g_mlt_place_wgt = (mlt_place_wgt_fn)(vu2_base + VU2_MLT_PLACE_WGT_REAL);
    g_mlt_get_row_cnt = (mlt_get_row_cnt_fn)(vu2_base + VU2_MLT_GET_ROW_CNT_REAL);
    a7r3_dsb();
    *mlt_slot = (unsigned long)(uintptr_t)&tab7_mlt_update_hook;
    a7r3_dsb();
    g_mlt_update_slot = mlt_slot;
    a7r3_log_hex("SDK_TAB7_MLT_HOOK=", 1UL);

    /* 4b. Hook PAS_MenuListPopup::openMenuPopup GOT in viewUnified2.so */
    {
        volatile unsigned long *pop_slot =
            (volatile unsigned long *)(vu2_base + VU2_POPUP_OPEN_GOT);
        unsigned long cur_pop = 0UL;
        if (!a7r3_pm_writable((const void *)pop_slot, 4u)) {
            a7r3_log_hex("SDK_TAB7_POPUP_MISMATCH=", 0UL);
            a7r3_native_tab7_remove();
            return -6;
        }
        cur_pop = *pop_slot;
        /* R_ARM_JUMP_SLOT may still point to .plt[0] before first popup open on cold boot. */
        if (cur_pop != (vu2_base + VU2_POPUP_OPEN_REAL) &&
            cur_pop != (vu2_base + VU2_POPUP_OPEN_PLT0)) {
            a7r3_log_hex("SDK_TAB7_POPUP_MISMATCH=", cur_pop);
            a7r3_native_tab7_remove();
            return -6;
        }
        g_orig_popup_open_got = cur_pop;
        g_real_popup_open = (popup_open_fn)(uintptr_t)(vu2_base + VU2_POPUP_OPEN_REAL);
        a7r3_dsb();
        *pop_slot = (unsigned long)(uintptr_t)&tab7_popup_open_hook;
        a7r3_dsb();
        g_popup_open_got = pop_slot;
        a7r3_log_hex("SDK_TAB7_POPUP_HOOK=", 1UL);
    }

    /* 5. Build native sub-tree & extend menu root from 6 to 7 tabs */
    build_native_tree_nodes(root->vptr);
    for (i = 0u; i < 6u; i++)
        g_root_children7[i] = root->children[i];
    g_root_children7[6] = &g_tab7_node;

    g_orig_root_children = root->children;
    g_orig_root_count = root->count;
    g_root_node = root;

    a7r3_dsb();
    root->children = g_root_children7;
    a7r3_dsb();
    root->count = 7;
    a7r3_dsb();

    {
        unsigned ci;
        for (ci = 0u; ci < 6u; ci++) {
            const struct cmn_setting_node *ch = (const struct cmn_setting_node *)(uintptr_t)root->children[ci];
            if (ch && a7r3_pm_readable(ch, sizeof(*ch))) {
                a7r3_log_hex("SDK_TAB7_ROOTCH_ADDR=", (unsigned long)(uintptr_t)ch);
                a7r3_log_hex("SDK_TAB7_ROOTCH_CNT=", (unsigned long)ch->count);
                a7r3_log_hex("SDK_TAB7_ROOTCH_DEP=", (unsigned long)ch->depth);
                a7r3_log_hex("SDK_TAB7_ROOTCH_PAR=", (unsigned long)(uintptr_t)ch->parent);
                a7r3_log_hex("SDK_TAB7_ROOTCH_VP=", (unsigned long)ch->vptr);
            } else {
                a7r3_log_hex("SDK_TAB7_ROOTCH_ADDR=", (unsigned long)(uintptr_t)ch);
            }
        }
    }
    g_tab7_installed = 1;
    a7r3_log_hex("SDK_TAB7_INSTALLED=", 1UL);
    tab7_bc(0x00C0DE01UL);
    return 0;
}

void a7r3_native_tab7_remove(void)
{
    tab7_bc(0x00400000UL);
    /* Restore the real MLT top node (*(self+0x186ac)) first so a fresh
     * addon instance can re-patch it after hot reload. */
    if (g_mlt_root) {
        g_mlt_root->count = 6;
        a7r3_dsb();
        if (g_mlt_root_orig_children) {
            g_mlt_root->children = g_mlt_root_orig_children;
            g_mlt_root_orig_children = NULL;
        }
        g_mlt_root = NULL;
        a7r3_dsb();
    }

    if (g_root_node && g_orig_root_children) {
        if (g_root_node->selected >= 6)
            g_root_node->selected = 0;
        g_root_node->count = g_orig_root_count;
        a7r3_dsb();
        g_root_node->children = g_orig_root_children;
        a7r3_dsb();
        g_root_node = NULL;
        g_orig_root_children = NULL;
    }

    if (g_popup_open_got) {
        *g_popup_open_got = g_orig_popup_open_got;
        g_popup_open_got = NULL;
    }
    g_last_mlt = NULL;
    g_scan_popup_opening = 0;

    if (g_mlt_update_slot) {
        *g_mlt_update_slot = g_orig_mlt_update;
        g_mlt_update_slot = NULL;
    }
    if (g_mgr_vptr_slot) {
        *g_mgr_vptr_slot = g_orig_mgr_vptr;
        g_mgr_vptr_slot = NULL;
    }
    if (g_text_setstr_got) {
        *g_text_setstr_got = g_orig_text_setstr_got;
        g_text_setstr_got = NULL;
    }

    a7r3_dsb();
    a7r3_nanosleep_ms(30u);

    if (g_tab7_installed) {
        a7r3_log_hex("SDK_TAB7_RESTORED=", 1UL);
        g_tab7_installed = 0;
    }
    tab7_bc(0x004000FFUL);
}

int a7r3_native_tab7_take_stats(unsigned *out_mlt_hits, unsigned *out_mgr_hits,
                                unsigned *out_text_hits)
{
    unsigned m = g_mlt_hits;
    unsigned g = g_mgr_hits;
    unsigned t = g_text_hits;
    if (m == g_last_mlt_hits && g == g_last_mgr_hits && t == g_last_text_hits)
        return 0;
    g_last_mlt_hits = m;
    g_last_mgr_hits = g;
    g_last_text_hits = t;
    if (out_mlt_hits)
        *out_mlt_hits = m;
    if (out_mgr_hits)
        *out_mgr_hits = g;
    if (out_text_hits)
        *out_text_hits = t;
    return 1;
}
