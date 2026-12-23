/*
 * a7r4_stubs.c — temporary no-op stubs for modules not yet ported to A7R4
 * (pb_focus). native_tab7.c links against their APIs; state is stored in RAM only.
 */
#include "a7r3_pb_focus.h"

static int g_stub_pb_mode;

void a7r3_pb_focus_set_mode(int mode) { g_stub_pb_mode = mode; }
int  a7r3_pb_focus_get_mode(void) { return g_stub_pb_mode; }

