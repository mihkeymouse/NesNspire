/* nspire-bt: which dongles need the Realtek chipset, by their USB ids (the
 * calculator port and the host port alike: see bt_port_internal.h). */
#include "bt_port_internal.h"

#include "btstack_chipset_realtek.h"

/* Dongles with a Realtek chip under another vendor's id: the id the Realtek
 * chipset's table knows (BTstack looks the firmware up by product id:
 * 0bda:8771 is its RTL8761BU entry, rtl8761bu_fw + rtl8761bu_config). */
static const struct { uint16_t vid, pid, rtk; } rtk_oem[] = {
    { 0x2357, 0x0604, 0x8771 },     /* TP-Link UB500 (RTL8761BU) */
    { 0x0b05, 0x190e, 0x8771 },     /* ASUS USB-BT500 */
    { 0x2550, 0x8761, 0x8771 },     /* RTL8761BU, generic OEM */
    { 0x7392, 0xc611, 0x8771 },     /* Edimax BT-8500 */
    { 0x0bda, 0x8771, 0x8771 },
};

uint16_t btp_realtek_pid_for(uint16_t vid, uint16_t pid)
{
    unsigned i;
    uint16_t n, v, p;
    for (i = 0; i < sizeof rtk_oem / sizeof rtk_oem[0]; i++)
        if (rtk_oem[i].vid == vid && rtk_oem[i].pid == pid)
            return rtk_oem[i].rtk;
    if (vid != 0x0bda)
        return 0;
    n = btstack_chipset_realtek_get_num_usb_controllers();
    for (i = 0; i < n; i++) {
        btstack_chipset_realtek_get_vendor_product_id((uint16_t) i, &v, &p);
        if (p == pid)
            return pid;
    }
    return 0;
}

const char *btp_realtek_files(uint16_t rtk_pid, const char **config)
{
    if (rtk_pid != 0x8771)
        return NULL;
    if (config)
        *config = "rtl8761bu_config";
    return "rtl8761bu_fw";          /* BTstack's RTL8761BU entry */
}
