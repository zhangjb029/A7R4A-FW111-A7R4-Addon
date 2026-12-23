#ifndef A7R4_FB_H_INC
#define A7R4_FB_H_INC

#include <stdint.h>

/* A7R4 (FW 1.20) 640x480 RGBA4444 display framebuffers, discovered at runtime
 * from /proc/udm/dmm_units:
 *   - two 0x96000-byte units (type 0004092e) act as linear double buffers
 *     (flipA / flipB, top-down row-major), like A7R3's flipA/flipB;
 *   - the GPU render target is searched inside the 32MB graphics arena
 *     (unit 0x202e7000) for a Morton-tiled / linear replica of the flip buffer.
 */
#define A7R4_FB_W      640u
#define A7R4_FB_H      480u
#define A7R4_FB_PIXELS (A7R4_FB_W * A7R4_FB_H)
#define A7R4_FB_BYTES  (A7R4_FB_PIXELS * 2u)

#define A7R4_RGBA4444(r4, g4, b4, a4) \
    ((uint16_t)((((unsigned)(r4) & 0xfu) << 12) | \
                (((unsigned)(g4) & 0xfu) << 8)  | \
                (((unsigned)(b4) & 0xfu) << 4)  | \
                ((unsigned)(a4) & 0xfu)))

/* Open /dev/mem, discover and map the display surfaces. Returns 0 on success. */
int  a7r4_fb_init(void);
void a7r4_fb_close(void);
int  a7r4_fb_ready(void);

/* Atomic libObj.so ioctl GOT hook: restamp the reticle after every native
 * GPU present (ioctl 0xc0048211 / 0xc0048212) while it is allowed. */
int  a7r4_fb_install_ioctl_hook(void);
void a7r4_fb_remove_ioctl_hook(void);

/* Lightweight pixel-exact transparent AF reticle overlay for playback mode.
 * style 0 = corner brackets + center dot, style 1 = plain full frame, no dot. */
void a7r4_fb_pb_box_show(int cx, int cy, int half_w, int half_h, int style);
void a7r4_fb_pb_box_hide(void);
void a7r4_fb_pb_box_native_draw(void);
void a7r4_fb_pb_box_suppress(void);
int  a7r4_fb_pb_box_is_suppressed(void);
int  a7r4_fb_pb_box_is_active(void);

#endif /* A7R4_FB_H_INC */