/* nspire-bt: BTstack's hci_transport_t (H2, USB) over nspire_usb_hci.c.
 *
 * open() binds to the dongle attached now (fails while none is ready);
 * from then on a new attach is a different dongle: the transport stays
 * bound to the old one (can_send says no, nothing is delivered) until
 * BTstack closes and opens it again (bt_port.c powers BTstack off at a
 * detach and on at the next attach). Commands go synchronously as class
 * requests (usbd_do_request, interrupts on), ACL packets through the bulk
 * OUT ring; HCI_EVENT_TRANSPORT_PACKET_SENT for each follows on the run
 * loop, then the received packets, oldest first, from a data source. */
#ifndef HCI_TRANSPORT_NSPIRE_USB_H
#define HCI_TRANSPORT_NSPIRE_USB_H

#include <stdint.h>
#include "hci_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

const hci_transport_t *hci_transport_nspire_usb_instance(void);

/* The generation open() bound to (0: closed). */
uint32_t hci_transport_nspire_usb_bound(void);
/* (r19-lat) the packet being handed to BTstack now (inside a run loop pass), NULL outside one */
const uint8_t *hci_transport_nspire_usb_rx_now(unsigned *len, uint8_t *type);
/* Closed: no HCI command goes out (can_send says no, send fails): the
 * stop, a given-up dongle. */
void hci_transport_nspire_usb_gate(int closed);
/* Commands this poll may still send (~0u: no limit): the port sets it at
 * each poll; a command held back by it is made up for at the next pass. */
void hci_transport_nspire_usb_budget(unsigned n);
/* Failed command requests in a row (0 after a good one); *last: the last
 * failure's nusb_hci_send_cmd() result (-3 failed, -4 timed out). A failed
 * command is answered to hci.c with a Command Status (hardware failure),
 * which gives its command credit back. */
uint32_t hci_transport_nspire_usb_fail_run(int *last);
/* Received packets delivered so far, and dropped for being longer than
 * BTstack's incoming buffer. */
uint32_t hci_transport_nspire_usb_delivered(void);
uint32_t hci_transport_nspire_usb_oversized(void);
/* Bulk packets recovered when their connection event arrived, and discarded
 * on expiry, disconnect, transport close or when the early queue was full. */
void hci_transport_nspire_usb_early_counts(uint32_t *recovered, uint32_t *discarded);

#ifdef __cplusplus
}
#endif

#endif
