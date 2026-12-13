/* Shim header for programs that only need to know whether a USB pad is in
 * use (gpSP's link code declares this weak, so it links without usbpad). */
#ifndef NSPIRE_USBPAD_SHIM_H
#define NSPIRE_USBPAD_SHIM_H

#ifdef __cplusplus
extern "C" {
#endif

/* 1 while any pad is attached with its interrupt pipe open (backend truth,
 * not waiting for the next usbpad_poll), else 0. Cheap; main task. */
int nspire_usbpad_active(void);

#ifdef __cplusplus
}
#endif

#endif
