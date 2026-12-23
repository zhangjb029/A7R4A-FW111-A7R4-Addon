#include "a7r4_focus_bracket.h"
#include "a7r3_sys.h"
#include "a7r3_input.h"

/* v11: 快门仍走 OSAL 输入队列 0x7a0020 的远程 S1/S2（已验证可拍）；
 * 对焦步进不再走远程键（0x1a000026 在 MF 下崩、0x1a000030/31 收下无动作），
 * 改为直接调 viewUnified2 的
 *   CmnViewModelWrpCameraWPHFocusDrive::setFocusWaterHousing(signed char, int)
 *   （静态方法，va 0x4ebc20 / Thumb 入口 0x4ebc21）
 * 它自己构造 ParamList{ 0x162=(char)arg0, 0x161=(int)arg1 } 并调用
 * CmnViewModelIfWrapper::requestModelExecute(0xb, 0x19, list) 发给模型层。
 * 需要的 _Znwj / ParamList 构造 / ParamList::add 都是 viewUnified2 自己的 PLT 桩，
 * ParamInt 构造是本地 Thumb 函数 0x17e6a8，直接用 基址+偏移 调用。
 */
#define FBR_KEY_S1          0x1a00000eu
#define FBR_KEY_S2          0x1a00000fu

/* v14: 放宽时序，降低后台线程与相机主线程打架（偶发重启）的概率 */
#define FBR_ARM_MS          5000u   /* 点“开始”后留 5 秒给用户按 MENU 回到拍摄界面 */
#define FBR_S1_HOLD_MS      120u
#define FBR_S2_HOLD_MS      200u
#define FBR_AFTER_SHOT_MS   2000u   /* 拍完等写卡/存图完成再发下一个事件 */
#define FBR_SETTLE_MS       600u    /* 对焦驱动后多等一会再按快门 */

/* viewUnified2 内部地址（A7R4 FW 1.20）*/
#define VU2_STUB_NEW        0x175940UL  /* _Znwj (ARM PLT 桩, 偶地址) */
#define VU2_STUB_PL_CTOR    0x17aa54UL  /* ParamList::ParamList(unsigned) (ARM) */
#define VU2_STUB_PL_ADD     0x179f64UL  /* ParamList::add(unsigned long, ParamBase*) (ARM) */
#define VU2_FN_PARAMINT_CTR 0x17f3a1UL  /* 本地 Thumb 函数 0x17e6a8 | 1 */
#define VU2_FN_REQ_EXEC     0x42e1e9UL  /* CmnViewModelIfWrapper::requestModelExecute (Thumb) */

static volatile int g_fbr_count = A7R4_FBR_COUNT_DEFAULT;
static volatile int g_fbr_step  = A7R4_FBR_STEP_SMALL;
static volatile int g_fbr_dir   = A7R4_FBR_DIR_NEAR_FAR;
static volatile int g_fbr_running;
static volatile int g_fbr_done;

/* engine state */
enum {
    ST_IDLE = 0,
    ST_ARM,        /* waiting before first shot */
    ST_S1_DOWN,    /* S1 pressed */
    ST_S2_DOWN,    /* S2 pressed */
    ST_RELEASE,    /* released, waiting for exposure/write */
    ST_WPH_WAIT,   /* v15: 等主线程（输入钩子）执行 WPH 模型调用 */
    ST_FOCUS_SETTLE
};
static int st = ST_IDLE;
static unsigned st_t0;
static int held_s1, held_s2;

/* v15: worker 线程与相机主线程（输入事件线程）之间的 WPH 调用交接 */
static volatile int g_wph_req;   /* worker -> main: 请求执行 */
static volatile int g_wph_done;  /* main -> worker: 执行完成 */
static volatile int g_wph_a0, g_wph_a1, g_wph_rc;

static void fbr_ev(unsigned key, unsigned press, unsigned ex)
{
    int rc = a7r3_input_send_ev(key, press, ex);
    if (rc != 0)
        a7r3_log_hex("A7R4_FBR_EVFAIL=", ((unsigned long)(key & 0xffffu) << 16) | (press & 0xffu));
}

/* v11: 直接调 viewUnified2 的静态方法 setFocusWaterHousing(arg0, arg1)。
 * 复刻它内部的 ParamList 构造：new(0x14)/(ctor) ×3 + add(0x162)/(0x161) + requestModelExecute。 */
static int fbr_wph_call(int arg0, int arg1)
{
    unsigned long b = a7r3_mod_base("/viewUnified2.so");
    void *(*pnew)(unsigned);
    void (*pl_ctor)(void *, unsigned);
    void (*pl_add)(void *, unsigned long, void *);
    void (*pint_ctor)(void *, int);
    void (*req_exec)(int, unsigned long, void *);
    void *pl, *p1, *p2;

    if (!b)
        return -1;
    pnew      = (void *(*)(unsigned))(b + VU2_STUB_NEW);
    pl_ctor   = (void (*)(void *, unsigned))(b + VU2_STUB_PL_CTOR);
    pl_add    = (void (*)(void *, unsigned long, void *))(b + VU2_STUB_PL_ADD);
    pint_ctor = (void (*)(void *, int))(b + VU2_FN_PARAMINT_CTR);
    req_exec  = (void (*)(int, unsigned long, void *))(b + VU2_FN_REQ_EXEC);

    pl = pnew(0x14u);
    if (!pl)
        return -2;
    pl_ctor(pl, 0u);
    p1 = pnew(0x14u);
    if (!p1)
        return -3;
    pint_ctor(p1, arg0);
    pl_add(pl, 0x162UL, p1);
    p2 = pnew(0x14u);
    if (!p2)
        return -4;
    pint_ctor(p2, arg1);
    pl_add(pl, 0x161UL, p2);
    req_exec(0xb, 0x19UL, pl);
    return 0;
}

/* v15: 由相机输入主线程（a7r3_input.c 的 osal_rcv 钩子里，收到 QID_INPUT_MAIN 消息时）
 * 代跑 WPH 模型调用，避免在 addon 后台线程里直接调相机模型接口引发偶发重启。 */
void a7r4_fbr_main_tick(void)
{
    int a0, a1, rc;
    if (!g_wph_req)
        return;
    a0 = g_wph_a0;
    a1 = g_wph_a1;
    g_wph_req = 0;
    a7r3_dsb();
    rc = fbr_wph_call(a0, a1);
    g_wph_rc = rc;
    a7r3_dsb();
    g_wph_done = 1;
}

int a7r4_fbr_get_count(void)
{
    int v = g_fbr_count;
    if (v < A7R4_FBR_COUNT_MIN)
        v = A7R4_FBR_COUNT_MIN;
    if (v > A7R4_FBR_COUNT_MAX)
        v = A7R4_FBR_COUNT_MAX;
    return v;
}

void a7r4_fbr_set_count(int n)
{
    if (n < A7R4_FBR_COUNT_MIN)
        n = A7R4_FBR_COUNT_MIN;
    if (n > A7R4_FBR_COUNT_MAX)
        n = A7R4_FBR_COUNT_MAX;
    if (g_fbr_running)
        return;
    g_fbr_count = n;
    a7r3_log_hex("A7R4_FBR_SET=1:", (unsigned long)n);
}

int a7r4_fbr_get_step(void)
{
    int v = g_fbr_step;
    if (v < 0 || v >= A7R4_FBR_STEP_COUNT)
        v = A7R4_FBR_STEP_SMALL;
    return v;
}

void a7r4_fbr_set_step(int s)
{
    if (s < 0 || s >= A7R4_FBR_STEP_COUNT)
        s = A7R4_FBR_STEP_SMALL;
    if (g_fbr_running)
        return;
    g_fbr_step = s;
    a7r3_log_hex("A7R4_FBR_SET=2:", (unsigned long)s);
}

int a7r4_fbr_get_dir(void)
{
    int v = g_fbr_dir;
    if (v < 0 || v >= A7R4_FBR_DIR_COUNT)
        v = A7R4_FBR_DIR_NEAR_FAR;
    return v;
}

void a7r4_fbr_set_dir(int d)
{
    if (d < 0 || d >= A7R4_FBR_DIR_COUNT)
        d = A7R4_FBR_DIR_NEAR_FAR;
    if (g_fbr_running)
        return;
    g_fbr_dir = d;
    a7r3_log_hex("A7R4_FBR_SET=3:", (unsigned long)d);
}

int a7r4_fbr_is_running(void)
{
    return g_fbr_running ? 1 : 0;
}

int a7r4_fbr_shots_done(void)
{
    int v = g_fbr_done;
    return (v < 0) ? 0 : v;
}

/* v12: 实测 v11 的 7 档（大）一次把 0.5m 推到 4m 太猛、1 档（小）又太小，
 * 收缩档位：小=2 / 中=3 / 大=5。 */
static int fbr_abs_step(int s)
{
    switch (s) {
    case A7R4_FBR_STEP_MEDIUM: return 3;
    case A7R4_FBR_STEP_LARGE:  return 5;
    case A7R4_FBR_STEP_SMALL:
    default:                   return 2;
    }
}

void a7r4_fbr_start(void)
{
    if (g_fbr_running)
        return;
    g_fbr_done = 0;
    g_fbr_running = 1;
    g_wph_req = 0;
    g_wph_done = 0;
    held_s1 = held_s2 = 0;
    st = ST_ARM;
    st_t0 = a7r3_now_ms();
    a7r3_log_str("A7R4_FBR_START\n");
    a7r3_log_hex("A7R4_FBR_CFG=",
                 ((unsigned long)a7r4_fbr_get_count() << 16) |
                 ((unsigned long)a7r4_fbr_get_step() << 8) |
                 (unsigned long)a7r4_fbr_get_dir());
    a7r3_log_hex("A7R4_FBR_ARM_MS=", (unsigned long)FBR_ARM_MS);
}

void a7r4_fbr_stop(void)
{
    if (!g_fbr_running)
        return;
    if (held_s2) { fbr_ev(FBR_KEY_S2, 0u, 0u); held_s2 = 0; }
    if (held_s1) { fbr_ev(FBR_KEY_S1, 0u, 0u); held_s1 = 0; }
    g_wph_req = 0;
    st = ST_IDLE;
    g_fbr_running = 0;
    a7r3_log_hex("A7R4_FBR_STOP=", (unsigned long)g_fbr_done);
}

void a7r4_fbr_reset(void)
{
    if (g_fbr_running)
        return;
    g_fbr_count = A7R4_FBR_COUNT_DEFAULT;
    g_fbr_step  = A7R4_FBR_STEP_SMALL;
    g_fbr_dir   = A7R4_FBR_DIR_NEAR_FAR;
    g_fbr_done  = 0;
}

/* Called from the addon worker loop every ~15ms. */
void a7r4_fbr_tick(void)
{
    unsigned now;
    if (!g_fbr_running)
        return;
    now = a7r3_now_ms();
    switch (st) {
    case ST_ARM:
        if ((unsigned)(now - st_t0) >= FBR_ARM_MS) {
            st = ST_S1_DOWN;
            st_t0 = now;
            fbr_ev(FBR_KEY_S1, 1u, 0u);
            held_s1 = 1;
            a7r3_log_hex("A7R4_FBR_S1=", (unsigned long)(g_fbr_done + 1));
        }
        break;
    case ST_S1_DOWN:
        if ((unsigned)(now - st_t0) >= FBR_S1_HOLD_MS) {
            fbr_ev(FBR_KEY_S2, 1u, 0u);
            held_s2 = 1;
            st_t0 = now;
            st = ST_S2_DOWN;
        }
        break;
    case ST_S2_DOWN:
        if ((unsigned)(now - st_t0) >= FBR_S2_HOLD_MS) {
            fbr_ev(FBR_KEY_S2, 0u, 0u);
            held_s2 = 0;
            fbr_ev(FBR_KEY_S1, 0u, 0u);
            held_s1 = 0;
            st_t0 = now;
            st = ST_RELEASE;
        }
        break;
    case ST_RELEASE:
        if ((unsigned)(now - st_t0) >= FBR_AFTER_SHOT_MS) {
            int total = a7r4_fbr_get_count();
            g_fbr_done++;
            a7r3_log_hex("A7R4_FBR_SHOT_DONE=", (unsigned long)g_fbr_done);
            if (g_fbr_done >= total) {
                st = ST_IDLE;
                g_fbr_running = 0;
                a7r3_log_hex("A7R4_FBR_FINISH=", (unsigned long)g_fbr_done);
            } else {
                /* v11: 直接调 setFocusWaterHousing(量值, 0=近/1=远)。
                 * 量值先按 步进次数(1/3/7) 传正值。 */
                int s = fbr_abs_step(a7r4_fbr_get_step());
                int far = (a7r4_fbr_get_dir() != A7R4_FBR_DIR_FAR_NEAR);
                g_wph_a0 = s;
                g_wph_a1 = far ? 1 : 0;
                g_wph_rc = -99;
                g_wph_done = 0;
                a7r3_dsb();
                g_wph_req = 1;
                st_t0 = now;
                st = ST_WPH_WAIT;
            }
        }
        break;
    case ST_WPH_WAIT: {
        unsigned waited = (unsigned)(now - st_t0);
        if (g_wph_done) {
            a7r3_log_hex("A7R4_FBR_WPH_CALL=",
                         ((unsigned long)(g_wph_rc & 0xff) << 24) |
                         ((unsigned long)g_wph_a1 << 16) |
                         ((unsigned long)g_wph_a0 & 0xffffu));
            st_t0 = now;
            st = ST_FOCUS_SETTLE;
        } else if (waited >= 1200u) {
            /* 输入钩子没机会跑（例如长时间无输入消息）：退回后台线程直接调，功能不中断 */
            int rc;
            if (g_wph_req) {
                g_wph_req = 0;
                a7r3_dsb();
                rc = fbr_wph_call(g_wph_a0, g_wph_a1);
                a7r3_log_hex("A7R4_FBR_WPH_FALLBACK=",
                             ((unsigned long)(rc & 0xff) << 24) |
                             ((unsigned long)g_wph_a1 << 16) |
                             ((unsigned long)g_wph_a0 & 0xffffu));
            }
            st_t0 = now;
            st = ST_FOCUS_SETTLE;
        }
        break;
    }
    case ST_FOCUS_SETTLE:
        if ((unsigned)(now - st_t0) >= FBR_SETTLE_MS) {
            st = ST_S1_DOWN;
            st_t0 = now;
            fbr_ev(FBR_KEY_S1, 1u, 0u);
            held_s1 = 1;
            a7r3_log_hex("A7R4_FBR_S1=", (unsigned long)(g_fbr_done + 1));
        }
        break;
    default:
        st = ST_IDLE;
        g_fbr_running = 0;
        break;
    }
}

const char *a7r4_fbr_step_name(int s)
{
    switch (s) {
    case A7R4_FBR_STEP_MEDIUM: return "中";
    case A7R4_FBR_STEP_LARGE:  return "大";
    case A7R4_FBR_STEP_SMALL:
    default:                   return "小";
    }
}

const char *a7r4_fbr_dir_name(int d)
{
    return (d == A7R4_FBR_DIR_FAR_NEAR) ? "远→近" : "近→远";
}