#ifndef A7R4_KMOD_H
#define A7R4_KMOD_H

/* Loads the card-side kernel module for the custom LUT (a7r4_fl4.ko) once per boot
 * from A7R4EXT\FL4.KO on any mounted card. Runs in im.elf (root). */
int a7r4_kmod_ensure_fl4(void);

/* Debug: copy 'a7r4_fl4' kernel ring-buffer lines into the addon log / clear it. */
void a7r4_kmod_dump_klog(void);
void a7r4_kmod_klog_clear(void);

#endif /* A7R4_KMOD_H */