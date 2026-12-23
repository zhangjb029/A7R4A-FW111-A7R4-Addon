#ifndef A7R4_PBCTX_H
#define A7R4_PBCTX_H

/* Lightweight playback context tracker for A7R4:
 * hooks ViewSinglePb lifecycle slots (open/close/exit/dtor) to know whether
 * the camera is in single-photo playback. Feeds gesture module via the
 * a7r3_pb_focus_in_*() query API. */
int  a7r4_pbctx_install(void);
void a7r4_pbctx_remove(void);
int  a7r4_pbctx_ready(void);
int  a7r4_pbctx_in_pb(void);
void a7r4_pbctx_get_counts(unsigned *open_h, unsigned *close_h, unsigned *ev_h, unsigned *act_h);
void a7r4_pbctx_set_enlarge(int on);

#endif
