/* Between dev_host.c and devices_nspire.c (NesNspire's own two files of the device layer). */
#ifndef DEV_HOST_H
#define DEV_HOST_H

#include "../nes_devices.h"

extern const struct devices_host *dev_host;
/* The frontend's callbacks and the folder of the layer's files (made if it can be). */
void dev_host_start(const struct devices_host *host);
/* A line onto the game's message line (dev_log.c's nspire_osd_message ends here). */
void dev_osd_show(const char *text);
/* dev_exit_wraps.c: every driver registered with the OS stopped, bounded, on abort()'s way out. */
void devices_abort(void);

#endif
