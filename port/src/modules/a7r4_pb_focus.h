#ifndef A7R4_PB_FOCUS_H
#define A7R4_PB_FOCUS_H

/* A7R4 (FW 1.20) playback AF focus point overlay — hooks & notifications
 * provided for a7r4_pbctx.c (which owns play_single GOT and ViewSinglePb). */
void *a7r4_pb_focus_inject_exif(void *exif_buf);
void  a7r4_pb_focus_on_play_single(void);
/* kind: 1 = open, 2 = ev/act, 3 = exit/dtor, 4 = close */
void  a7r4_pb_focus_on_vspb(int kind, void *self);

#endif