/*
 * a7r4_pbctx.c — A7R4 (FW 1.20) playback context tracker.
 *
 * Strategy:
 *  - Hook libObj's GOT slot for play_single (same idea as A7R3 pb_focus):
 *    whenever a still image is displayed in playback, mark in_pb = 1.
 *  - Hook ViewSinglePb lifecycle vtable slots (open/close/exit/dtor) for
 *    diagnostics.  On A7R4 open() is immediately followed by close() on the
 *    same instance at playback entry, so close does NOT clear the state
 *    immediately: it only records a pending-clear timestamp, and the state
 *    is cleared lazily in resolve() if no open/play_single happened in the
 *    meantime (600 ms grace window).
 *  - Feeds the a7r3_pb_focus_in_*() query API consumed by gesture.c.
 */
#include "a7r4_pbctx.h"
#include "a7r3_pb_focus.h"
#include "a7r4_pb_focus.h"
#include "a7r3_sys.h"

#define VU2_VSPB_SLOT_DTOR1     0x009f1808UL
#define VU2_VSPB_SLOT_DTOR2     0x009f180cUL
#define VU2_VSPB_SLOT_OPEN      0x009f18c4UL
#define VU2_VSPB_SLOT_CLOSE     0x009f18c8UL
#define VU2_VSPB_SLOT_EXIT      0x009f18d8UL
#define VU2_VSPB_SLOT_EV        0x009f1908UL
#define VU2_VSPB_SLOT_ACT       0x009f1914UL
#define VU2_VSPB_DTOR1_REAL     0x00185929UL
#define VU2_VSPB_DTOR2_REAL     0x00185981UL
#define VU2_VSPB_OPEN_REAL      0x001914edUL
#define VU2_VSPB_CLOSE_REAL     0x0019158fUL
#define VU2_VSPB_EXIT_REAL      0x00191c59UL
#define VU2_VSPB_EV_REAL        0x00192ee9UL
#define VU2_VSPB_ACT_REAL       0x00195651UL

#define LIBOBJ_PLAY_SINGLE_GOT  0x013b22ccUL
#define MPR_PLAY_SINGLE_REAL    0x008a3ee9UL

#define PB_CLEAR_GRACE_MS       600u

typedef void *(*vspb_dtor_fn)(void *self);
typedef int (*vspb_open_close_fn)(void *self, unsigned a1, unsigned a2, unsigned a3);
typedef int (*vspb_exit_fn)(void *self);
typedef int (*vspb_ev_fn)(void *self, unsigned a1, unsigned a2, unsigned a3);
typedef int (*play_single_fn)(void *self, unsigned long media,
                              unsigned e0, unsigned e1, unsigned e2, unsigned e3,
                              unsigned long opt, void *ctrl, void *exif_buf,
                              unsigned flag, void *raw_info);

struct ctx_slot {
    volatile unsigned long *slot;
    unsigned long orig;
    unsigned long real;
};
static struct ctx_slot g_sl_d1, g_sl_d2, g_sl_open, g_sl_close, g_sl_exit, g_sl_ev, g_sl_act;
static vspb_ev_fn g_real_ev, g_real_act;
static volatile unsigned g_ev_hits, g_act_hits, g_open_hits, g_close_hits;
static vspb_dtor_fn g_real_d1, g_real_d2;
static vspb_open_close_fn g_real_open, g_real_close;
static vspb_exit_fn g_real_exit;
static volatile int g_in_pb;
static volatile int g_ctx_installed;
static void *g_active_self;
static volatile int g_enl;

/* play_single hook */
static volatile unsigned long g_play_slot_addr;
static unsigned long g_orig_play_val;
static play_single_fn g_real_ps;
static volatile unsigned g_ps_hits;

/* pending clear state */
static volatile unsigned g_ev_seq;
static volatile unsigned g_pending;
static volatile unsigned g_pending_seq;
static volatile unsigned g_pending_ms;

/* one-time log flags */
static volatile unsigned g_logged_self;
static volatile unsigned g_logged_exit;
static volatile unsigned g_logged_dtor;

static int hook_one(struct ctx_slot *s, unsigned long base, unsigned long slot_off,
                    unsigned long real_off, void *fn)
{
    volatile unsigned long *slot = (volatile unsigned long *)(base + slot_off);
    if (!a7r3_pm_writable((const void *)slot, 4u))
        return -1;
    if (*slot != base + real_off)
        return -2;
    s->slot = slot;
    s->orig = *slot;
    s->real = *slot;
    a7r3_dsb();
    *slot = (unsigned long)(uintptr_t)fn;
    a7r3_dsb();
    return 0;
}

static void unhook_one(struct ctx_slot *s)
{
    if (s->slot && s->orig && a7r3_pm_writable((const void *)s->slot, 4u)) {
        *s->slot = s->orig;
        a7r3_dsb();
    }
    s->slot = NULL;
    s->orig = 0UL;
}

__attribute__((noinline))
static int ctx_ev_hook(void *self, unsigned a1, unsigned a2, unsigned a3)
{
    if (g_ev_hits == 0u) {
        g_ev_hits = 1u;
        a7r3_log_hex("A7R4_PB_EV_HIT=", (unsigned long)a1);
        a7r3_log_hex("A7R4_PB_EV_A2=", (unsigned long)a2);
    }
    {
        int rc = g_real_ev(self, a1, a2, a3);
        a7r4_pb_focus_on_vspb(2, self);
        return rc;
    }
}

__attribute__((noinline))
static int ctx_act_hook(void *self, unsigned a1, unsigned a2, unsigned a3)
{
    if (g_act_hits == 0u) {
        g_act_hits = 1u;
        a7r3_log_hex("A7R4_PB_ACT_HIT=", (unsigned long)a1);
        a7r3_log_hex("A7R4_PB_ACT_A2=", (unsigned long)a2);
    }
    {
        int rc = g_real_act(self, a1, a2, a3);
        a7r4_pb_focus_on_vspb(2, self);
        return rc;
    }
}

__attribute__((noinline))
static int ctx_play_single_hook(void *self, unsigned long media,
                                unsigned e0, unsigned e1, unsigned e2, unsigned e3,
                                unsigned long opt, void *ctrl, void *exif_buf,
                                unsigned flag, void *raw_info)
{
    if (g_ps_hits == 0u) {
        a7r3_log_hex("A7R4_PB_PS_HIT=", 1UL);
        a7r3_log_hex("A7R4_PB_PS_MEDIA=", (unsigned long)media);
    }
    g_ps_hits++;
    g_in_pb = 1;
    g_enl = 0;
    g_pending = 0;
    g_ev_seq++;
    a7r3_dsb();
    exif_buf = a7r4_pb_focus_inject_exif(exif_buf);
    a7r4_pb_focus_on_play_single();
    return g_real_ps(self, media, e0, e1, e2, e3, opt, ctrl, exif_buf, flag, raw_info);
}

__attribute__((noinline))
static int ctx_open_hook(void *self, unsigned a1, unsigned a2, unsigned a3)
{
    int rc;
    g_open_hits++;
    rc = g_real_open(self, a1, a2, a3);
    g_active_self = self;
    g_pending = 0;
    g_ev_seq++;
    if (!g_in_pb) {
        g_in_pb = 1;
        a7r3_dsb();
        a7r3_log_hex("A7R4_PB_STATE=", 1UL);
    }
    if ((g_logged_self & 1u) == 0u) {
        g_logged_self |= 1u;
        a7r3_log_hex("A7R4_PB_OPEN_SELF=", (unsigned long)(uintptr_t)self);
    }
    a7r4_pb_focus_on_vspb(1, self);
    return rc;
}

__attribute__((noinline))
static int ctx_close_hook(void *self, unsigned a1, unsigned a2, unsigned a3)
{
    g_close_hits++;
    if ((g_logged_self & 2u) == 0u) {
        g_logged_self |= 2u;
        a7r3_log_hex("A7R4_PB_CLOSE_SELF=", (unsigned long)(uintptr_t)self);
    }
    g_pending = 1u;
    g_pending_seq = g_ev_seq;
    g_pending_ms = a7r3_now_ms();
    a7r3_dsb();
    a7r4_pb_focus_on_vspb(4, self);
    return g_real_close(self, a1, a2, a3);
}

__attribute__((noinline))
static int ctx_exit_hook(void *self)
{
    if (g_logged_exit == 0u) {
        g_logged_exit = 1u;
        a7r3_log_hex("A7R4_PB_EXIT_HIT=", 1UL);
    }
    g_pending = 1u;
    g_pending_seq = g_ev_seq;
    g_pending_ms = a7r3_now_ms();
    a7r3_dsb();
    a7r4_pb_focus_on_vspb(3, self);
    return g_real_exit(self);
}

__attribute__((noinline))
static void *ctx_dtor1_hook(void *self)
{
    if (g_logged_dtor == 0u) {
        g_logged_dtor = 1u;
        a7r3_log_hex("A7R4_PB_DTOR_HIT=", 1UL);
    }
    g_pending = 1u;
    g_pending_seq = g_ev_seq;
    g_pending_ms = a7r3_now_ms();
    a7r3_dsb();
    a7r4_pb_focus_on_vspb(3, self);
    return g_real_d1(self);
}

__attribute__((noinline))
static void *ctx_dtor2_hook(void *self)
{
    g_pending = 1u;
    g_pending_seq = g_ev_seq;
    g_pending_ms = a7r3_now_ms();
    a7r3_dsb();
    a7r4_pb_focus_on_vspb(3, self);
    return g_real_d2(self);
}

static int resolve_in_pb(void)
{
    if (!g_in_pb)
        return 0;
    if (g_pending) {
        unsigned now = a7r3_now_ms();
        if (g_pending_seq == g_ev_seq &&
            (unsigned)(now - g_pending_ms) >= PB_CLEAR_GRACE_MS) {
            g_in_pb = 0;
            g_enl = 0;
            g_pending = 0u;
            a7r3_dsb();
            a7r3_log_hex("A7R4_PB_STATE=", 0UL);
        }
    }
    return g_in_pb;
}

int a7r4_pbctx_install(void)
{
    unsigned long vu2, obj, mpr;
    if (g_ctx_installed)
        return 0;
    vu2 = a7r3_mod_base("/viewUnified2.so");
    if (!vu2)
        return -1;
    if (hook_one(&g_sl_d1, vu2, VU2_VSPB_SLOT_DTOR1, VU2_VSPB_DTOR1_REAL, (void *)&ctx_dtor1_hook) != 0 ||
        hook_one(&g_sl_d2, vu2, VU2_VSPB_SLOT_DTOR2, VU2_VSPB_DTOR2_REAL, (void *)&ctx_dtor2_hook) != 0 ||
        hook_one(&g_sl_open, vu2, VU2_VSPB_SLOT_OPEN, VU2_VSPB_OPEN_REAL, (void *)&ctx_open_hook) != 0 ||
        hook_one(&g_sl_close, vu2, VU2_VSPB_SLOT_CLOSE, VU2_VSPB_CLOSE_REAL, (void *)&ctx_close_hook) != 0 ||
        hook_one(&g_sl_exit, vu2, VU2_VSPB_SLOT_EXIT, VU2_VSPB_EXIT_REAL, (void *)&ctx_exit_hook) != 0 ||
        hook_one(&g_sl_ev, vu2, VU2_VSPB_SLOT_EV, VU2_VSPB_EV_REAL, (void *)&ctx_ev_hook) != 0 ||
        hook_one(&g_sl_act, vu2, VU2_VSPB_SLOT_ACT, VU2_VSPB_ACT_REAL, (void *)&ctx_act_hook) != 0) {
        unhook_one(&g_sl_d1); unhook_one(&g_sl_d2); unhook_one(&g_sl_open);
        unhook_one(&g_sl_close); unhook_one(&g_sl_exit);
        unhook_one(&g_sl_ev); unhook_one(&g_sl_act);
        a7r3_log_str("A7R4_PBCTX_BAD_SLOT\n");
        return -2;
    }
    g_real_d1 = (vspb_dtor_fn)(uintptr_t)g_sl_d1.real;
    g_real_d2 = (vspb_dtor_fn)(uintptr_t)g_sl_d2.real;
    g_real_open = (vspb_open_close_fn)(uintptr_t)g_sl_open.real;
    g_real_close = (vspb_open_close_fn)(uintptr_t)g_sl_close.real;
    g_real_exit = (vspb_exit_fn)(uintptr_t)g_sl_exit.real;
    g_real_ev = (vspb_ev_fn)(uintptr_t)g_sl_ev.real;
    g_real_act = (vspb_ev_fn)(uintptr_t)g_sl_act.real;

    /* optional: hook libObj's play_single GOT slot (the real playback entry) */
    obj = a7r3_mod_base("/libObj.so");
    mpr = a7r3_mod_base("/libmpr.so");
    if (obj && mpr) {
        volatile unsigned long *ps = (volatile unsigned long *)(obj + LIBOBJ_PLAY_SINGLE_GOT);
        if (a7r3_pm_writable((const void *)ps, 4u) &&
            *ps == mpr + MPR_PLAY_SINGLE_REAL) {
            g_orig_play_val = *ps;
            g_real_ps = (play_single_fn)(uintptr_t)*ps;
            g_play_slot_addr = (unsigned long)(uintptr_t)ps;
            a7r3_dsb();
            *ps = (unsigned long)(uintptr_t)&ctx_play_single_hook;
            a7r3_dsb();
            a7r3_log_hex("A7R4_PB_PLAY_HOOK=", 1UL);
        } else {
            a7r3_log_hex("A7R4_PB_PLAY_HOOK=", 0UL);
            a7r3_log_hex("A7R4_PB_PLAY_GOT=", (unsigned long)(uintptr_t)(ps ? *ps : 0UL));
        }
    }

    g_in_pb = 0;
    g_enl = 0;
    g_pending = 0u;
    g_active_self = NULL;
    g_ctx_installed = 1;
    a7r3_log_hex("A7R4_PBCTX_INSTALLED=", 1UL);
    return 0;
}

void a7r4_pbctx_remove(void)
{
    if (!g_ctx_installed)
        return;
    g_in_pb = 0;
    if (g_play_slot_addr) {
        volatile unsigned long *ps = (volatile unsigned long *)g_play_slot_addr;
        if (a7r3_pm_writable((const void *)ps, 4u) && g_orig_play_val) {
            *ps = g_orig_play_val;
            a7r3_dsb();
        }
        g_play_slot_addr = 0UL;
    }
    unhook_one(&g_sl_d1); unhook_one(&g_sl_d2); unhook_one(&g_sl_open);
    unhook_one(&g_sl_close); unhook_one(&g_sl_exit);
    unhook_one(&g_sl_ev); unhook_one(&g_sl_act);
    g_ctx_installed = 0;
    a7r3_log_hex("A7R4_PBCTX_RESTORED=", 1UL);
}

int a7r4_pbctx_ready(void)
{
    return g_ctx_installed;
}

int a7r4_pbctx_in_pb(void)
{
    return resolve_in_pb() ? 1 : 0;
}

void a7r4_pbctx_get_counts(unsigned *open_h, unsigned *close_h, unsigned *ev_h, unsigned *act_h)
{
    if (open_h) *open_h = g_open_hits;
    if (close_h) *close_h = g_close_hits;
    if (ev_h) *ev_h = g_ev_hits;
    if (act_h) *act_h = g_act_hits;
}

/* ---- context queries (a7r3_pb_focus.h API used by gesture.c) ---- */
int a7r3_pb_focus_in_playback(void)
{
    return resolve_in_pb() ? 1 : 0;
}

int a7r3_pb_focus_in_enlarge(void)
{
    return (resolve_in_pb() && g_enl) ? 1 : 0;
}

void a7r4_pbctx_set_enlarge(int on)
{
    g_enl = on ? 1 : 0;
}

int a7r3_pb_focus_in_group_cover(void)
{
    return 0;
}

int a7r3_pb_focus_in_group_inside(void)
{
    return 0;
}
