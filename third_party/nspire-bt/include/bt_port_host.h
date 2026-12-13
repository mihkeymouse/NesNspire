/* nspire-bt: bt_port.h on the PC (port/bt_port_host.c), for the PC harness
 * (BTstack's libusb transport and the real dongle) and the profiles' tests
 * (a scripted controller): the same calls as the calculator port, on a
 * transport and a run loop the host brings. What is shared with the
 * calculator port: the log (bt_port_log.c), the key store in RAM and its
 * file (bt_port_tlv.c), the Realtek firmware files (bt_port_fw.c) and the
 * dongles that need them by USB id (bt_port_chip.c: 2357:0604 is BTstack's
 * RTL8761BU, 0bda:8771). What is not: the OS's USB (no attach, no detach:
 * the dongle is there from bt_port_start() on, or never), the OS's time
 * (bt_port_poll() asks for none). */
#ifndef BT_PORT_HOST_H
#define BT_PORT_HOST_H

#include <stdint.h>
#include "bt_port.h"

#ifdef __cplusplus
extern "C" {
#endif

struct bt_port_host {
    const void *transport;          /* const hci_transport_t * (required) */
    const void *transport_config;   /* its hci_init config (may be NULL) */
    /* const btstack_run_loop_t *: NULL = BTstack's embedded run loop (its
     * time from bt_port_config_t.now_ms through hal_time_ms) */
    const void *run_loop;
    /* One non-blocking pass of that run loop (NULL: the embedded one's). */
    void (*run_once)(void);
    /* The dongle's USB ids: the chipset (Realtek: firmware from data_dir),
     * as the calculator port chooses it. 0:0 no chipset. */
    uint16_t vid, pid;
    /* Optional (r19-lat): bt_port_rx_acl() and bt_port_rx_now() on this
     * transport (NULL: none, those return NULL). */
    const uint8_t *(*rx_acl)(unsigned i, unsigned *len);
    const uint8_t *(*rx_now)(unsigned *len, uint8_t *type);
};

/* Before bt_port_start(). The struct is copied. The dongle is in. */
void bt_port_host_set(const struct bt_port_host *h);
/* The dongle pulled out (0: BTstack powered off at the next poll, the
 * state NO_DONGLE, as the calculator port does at a detach) or back (1:
 * powered on again if Bluetooth is wanted). For tests. */
void bt_port_host_dongle(int in);
/* What the profiles last told bt_port_expect_in() (for tests). */
int bt_port_host_expect_in(void);
/* (tests) 1: bt_port_stop_within() as the calculator port's: no HCI command
 * (no power-off), hci_close() at once. */
void bt_port_host_close_at_stop(int on);
/* (tests) the calculator port's watchdog restart: BTstack off, then on again. */
void bt_port_host_watchdog_restart(void);
/* (tests) one HCI command's request took last_ms (failed: it failed), as
 * the calculator port's bt_port_info() reports it. */
void bt_port_host_cmd_timing(uint32_t last_ms, int failed);

#ifdef __cplusplus
}
#endif

#endif
