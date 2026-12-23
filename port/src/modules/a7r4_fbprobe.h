#ifndef A7R4_FBPROBE_H
#define A7R4_FBPROBE_H

/* Temporary bring-up probe for locating the A7R4 display framebuffer. */
void a7r4_fbprobe_install(void);
void a7r4_fbprobe_tick(void);
void a7r4_fbprobe_remove(void);

#endif