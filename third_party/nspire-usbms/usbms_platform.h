/* What usbms.c needs from the platform: the calculator's is usbms_nspire.c,
 * the PC tests' is tests/fake_drive.c. */
#ifndef NSPIRE_USBMS_PLATFORM_H
#define NSPIRE_USBMS_PLATFORM_H

#include "msc.h"
#include <stddef.h>

int  usbms_platform_start(void);   /* 0 = driver registered */
void usbms_platform_stop(void);    /* release the device, retire the driver */
/* Bumps every time a drive is attached; 0 while none is attached. */
uint32_t usbms_platform_attached(void);

/* 2026-11-17: what the OS offered this driver and what it made of it, for
 * the program's log. offers: every call of its match; storage_offers:
 * those that were a mass storage interface (08/06/50) of a device that is
 * not TI's; matches: those it said yes to; why: what the latest offer
 * failed on (USBMS_WHY_*: NONE = nothing); attaches / attach_fails and the
 * step the latest attach reached (USBMS_STEP_*); ids, iface: the latest
 * storage offer's vid << 16 | pid and interface number. Any task. */
enum { USBMS_WHY_NONE = 0, USBMS_WHY_SELF, USBMS_WHY_ARGS, USBMS_WHY_DEVICE_LEVEL, USBMS_WHY_DEVICE,
       USBMS_WHY_DESCRIPTORS, USBMS_WHY_TI, USBMS_WHY_NOT_STORAGE, USBMS_WHY_STOPPING, USBMS_WHY_HAS_DRIVE,
       USBMS_WHY_NO_MEMORY };
enum { USBMS_STEP_NONE = 0, USBMS_STEP_OFFER, USBMS_STEP_ENDPOINTS, USBMS_STEP_MEMORY, USBMS_STEP_PIPES,
       USBMS_STEP_DONE };
typedef struct {
  uint32_t offers, storage_offers, matches, attaches, attach_fails, detaches, ids;
  uint8_t iface, why, step;
  /* 2026-11-18: pools usbms_platform_stop kept (memory the OS may still write:
   * never freed) and their bytes; at USBMS_KEPT_MAX (8) a start refuses */
  uint8_t kept;
  uint32_t kept_bytes;
} usbms_platform_diag_t;
void usbms_platform_diag(usbms_platform_diag_t *out);
#define USBMS_HAS_DIAG 1
/* Any endpoint, OS callback or transfer still owns USB resources. Includes
 * detach/failed setup cleanup and retained resources after a failed stop;
 * callers must not restart bus power or take over the host controller. */
int usbms_platform_owns_usb(void);
const msc_transport_t *usbms_platform_transport(void);

/* 2026-11-18: the transport's memory (64 KB a drive on the calculator), the
 * program's task only. take: the attached drive's, now (0, or -1 when there
 * is not enough memory; 0 with no drive). give_back: all of it no transfer
 * is in (the attached drive's too while it is idle: taken again at its next
 * transfer); memory the OS may still write into stays, for good. held: the
 * bytes the platform holds now, kept memory included. */
int usbms_platform_mem_take(void);
void usbms_platform_mem_give_back(void);
size_t usbms_platform_mem_held(void);

#endif
