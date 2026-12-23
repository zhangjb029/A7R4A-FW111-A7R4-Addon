#ifndef A7R4_LUT_H
#define A7R4_LUT_H

#define A7R4_LUT_MAX_LOOKS 64
#define A7R4_LUT_MAX_TOTAL (1 + A7R4_LUT_MAX_LOOKS)
#define A7R4_LUT_MAX_PACKS 16

#define A7R4_LUT_MODE_CLASSIC    0
#define A7R4_LUT_MODE_RELATIVE   1
#define A7R4_LUT_MODE_PP_OVERLAY 2
#define A7R4_LUT_MODE_PP_LOG     3
#define A7R4_LUT_MODE_COUNT      4

int  a7r4_lut_install(void);
void a7r4_lut_remove(void);
/* v17 菜单开关：on=加载 fl4.ko 内核模块并启用 LUT 引擎；off=关闭 LUT 效果（内核模块不卸载） */
void a7r4_lut_set_enabled(int on);
int  a7r4_lut_get_enabled(void);
void a7r4_lut_reset(void);

int  a7r4_lut_is_ready(void);
int  a7r4_lut_get_abi(void);          /* 0=none, 1=legacy v1, 2=ping-pong v2 */
int  a7r4_lut_get_caps(void);
int  a7r4_lut_get_mode(void);
void a7r4_lut_set_mode(int mode);
int  a7r4_lut_get_pp_active(void);
/* Debug: write FD_STAT once so the kernel module printk's its detailed status. */
void a7r4_lut_debug_status_dump(void);
int  a7r4_lut_get_live_status(int *out_prof, int *out_active);
int  a7r4_lut_get_selected_target(void);
int  a7r4_lut_count(void);
const char *a7r4_lut_get_name(int idx);

int  a7r4_lut_get_selected(void);
void a7r4_lut_select(int idx);

int  a7r4_lut_get_strength(void);     /* 0..19 -> 10%..200% */
void a7r4_lut_set_strength(int idx);

int  a7r4_lut_get_contrast(void);     /* 0..6 -> -6,-4,-2,0,+2,+4,+6 */
void a7r4_lut_set_contrast(int idx);

int  a7r4_lut_get_sat(void);          /* 0..6 -> -6,-4,-2,0,+2,+4,+6 */
void a7r4_lut_set_sat(int idx);

int  a7r4_lut_get_fade(void);         /* 0..9 -> 0..9 */
void a7r4_lut_set_fade(int idx);

int  a7r4_lut_get_highlights(void);   /* 0..6 -> -6,-4,-2,0,+2,+4,+6 */
void a7r4_lut_set_highlights(int idx);

int  a7r4_lut_get_shadows(void);      /* 0..6 -> -6,-4,-2,0,+2,+4,+6 */
void a7r4_lut_set_shadows(int idx);

int  a7r4_lut_pack_count(void);
const char *a7r4_lut_pack_name(int idx);
int  a7r4_lut_pack_selected(void);
int  a7r4_lut_pack_select(int idx);

/* Synchronously scan SD /LUT & /ZVC (plus /tmp_bt/a7r4_looks.* fallback).
 * Returns number of loaded looks (>= 0), or -1 if a7r4_fl4.ko is not loaded. */
int  a7r4_lut_rescan_sd_sync(void);

#endif /* A7R4_LUT_H */
