/* BTstack configuration for gpSP's Bluetooth on the TI-Nspire CX / CX II
 * (Ndless), through a USB Bluetooth dongle, and for the PC harness (pc/)
 * that runs the same profile code against the same dongle through libusb.
 *
 * The one configuration of the repository: gpSP's library, bt_demo.tns,
 * the port's and the profiles' tests, the PC harness. -DNSPIRE_BT_LOG_INFO
 * (the demo, the tests) adds BTstack's log_info lines to the port's log;
 * gpSP goes without (their strings cost ~20 KB of the program).
 *
 * What is in: Classic BR/EDR and LE (central). Secure Simple Pairing,
 * "just works" (no input, no output: a calculator has no PIN pad worth
 * using for this), a fixed legacy PIN for pads that still ask for one
 * (nbt_core.c). HID host for up to 2 pads (Classic HID, or HID over GATT
 * for BLE pads: Xbox Series, newer 8BitDo), A2DP source (AVDTP, one SBC
 * endpoint) for 1 headphone, AVRCP controller + target on that headphone
 * link (absolute volume). SDP server (our A2DP/AVRCP records) and client
 * (the pads' HID descriptors, the probe of an unknown device).
 *
 * Sized for 2 pads + 1 headphone at once, plus one link while a new device
 * is paired (MAX_NR_HCI_CONNECTIONS 4, Classic and LE together). Every pool
 * is static (no HAVE_MALLOC): the calculator's heap is the program's and
 * gpSP's, and a fixed footprint is easier to account for (docs/profiles.md
 * "Size").
 *
 * LE (owner, 2026-11-17: "the emulator should be able to see any Bluetooth
 * device"): on. The LE scan runs alongside the inquiry so BLE devices are
 * listed too, and BLE pads connect through the HIDS client (HOGP) into the
 * same generic report-descriptor decoder as Classic HID pads. Cost (ARM,
 * measured with nspire-gcc -Os, docs/profiles.md "Size"): the Security
 * Manager, ATT/GATT client, HIDS client and LE device DB. Secure
 * Connections use the controller's P-256 (HCI LE Generate DHKey, every
 * BT 4.2+ dongle has it) and its AES (HCI LE Encrypt): no micro-ecc and no
 * software AES in the binary. -DNSPIRE_BT_NO_LE builds Classic only.
 */
#ifndef BTSTACK_CONFIG_H
#define BTSTACK_CONFIG_H

/* ---- platform ---------------------------------------------------------- */
/* Time comes from the run loop's ms clock the port injects (bt_port.h on
 * the calculator; the posix run loop on the PC). */
#ifdef NSPIRE_BT_PC
#define HAVE_POSIX_FILE_IO          /* Realtek firmware from files (chipset/realtek) */
#define HAVE_POSIX_TIME
#define HAVE_ASSERT
#elif !defined(NSPIRE_BT_PORT_TIME)
#define HAVE_EMBEDDED_TIME_MS       /* hal_time_ms() from the port's ms clock;
                                       -DNSPIRE_BT_PORT_TIME if the port's run
                                       loop brings its own time instead */
#endif

/* ---- features ------------------------------------------------------------ */
#define ENABLE_CLASSIC
#define ENABLE_LOG_ERROR
#ifndef NSPIRE_BT_PC
/* BTstack's asserts on, into the port (the PC: HAVE_ASSERT): an assert
 * gives the dongle up, BTstack is never called again in that run, and it
 * returns to the innermost guard (bt_port.h, bt_port_guard_push) or, with
 * none, to the host's fatal hook. Not BTstack's own btstack_assert_failed,
 * which is declared noreturn: this one may return. */
#define ENABLE_BTSTACK_ASSERT
void bt_port_assert_failed(const char *file, unsigned line);
#define btstack_assert(condition) do { if (!(condition)) bt_port_assert_failed(BTSTACK_FILE__, __LINE__); } while (0)
#endif
#ifdef NSPIRE_BT_PC
#define ENABLE_LOG_INFO
#define ENABLE_PRINTF_HEXDUMP
#elif defined(NSPIRE_BT_LOG_INFO)
#define ENABLE_LOG_INFO
#endif
#ifndef NSPIRE_BT_NO_LE
#define ENABLE_BLE
#define ENABLE_LE_CENTRAL
/* -DNSPIRE_BT_LE_SCAN_ONLY: LE devices are listed by a search, none is
 * connected (no Security Manager, ATT, GATT client, HIDS: BLE pads need the
 * full build); NBT_LE_CONNECT says whether they are */
#ifndef NSPIRE_BT_LE_SCAN_ONLY
#define NBT_LE_CONNECT
#define ENABLE_LE_SECURE_CONNECTIONS
/* (2026-12-05) ECDH in software (micro-ecc, as Linux does it in its kernel), not by the controller: no LE Secure
 * Connections pairing ever finished with the TP-Link's RTL8761B doing P-256 (LE Read Local P-256 Public Key, LE
 * Generate DHKey): the Xbox Wireless Controller stopped after the DHKey every time and its SMP timeout ended the
 * link 30 s later (Dec 4 0e95c67 and 5fd1fbc, Dec 5 3a201f3), the 8BitDo's Secure Connections attempt ended
 * 2.4 s in (it paired by legacy pairing on its next try). micro-ecc's P-256 on the ARM926 (uECC_asm_fast,
 * gpSP's speed model): 6.9 M cycles a key pair or a shared secret, ~18 ms on a CX II, once a start and once a
 * pairing. */
#define ENABLE_MICRO_ECC_P256
#endif
#endif

/* ---- buffers --------------------------------------------------------------
 * One outgoing ACL payload buffer: the largest L2CAP PDU we send is an A2DP
 * media packet. 1021 is the RTL8761B's (and most dongles') ACL data length;
 * with the L2CAP header a media packet carries up to ~1005 bytes of SBC:
 * 12 frames at bitpool 35 joint stereo (83 bytes each). Incoming: the
 * largest PDU is an SDP response chunk with the pad's HID descriptor, and
 * the DS4/DualSense 79-byte input reports. */
#define HCI_ACL_PAYLOAD_SIZE (1021 + 4)
/* (hid_host.c's in-place report events reuse the 8 bytes of ACL + L2CAP
 * header in front of the payload; BTstack's own default pre-buffer (6 with
 * the GATT client's long reads) is honoured by the calculator port's
 * transport.) */

/* ---- pools (static) -------------------------------------------------------- */
#define MAX_NR_HCI_CONNECTIONS            4  /* 2 pads + 1 headphone + 1 pairing */
/* L2CAP: each pad 2 (HID control + interrupt), the headphone 3 (AVDTP
 * signaling + media, AVRCP control), SDP client 1 (a pad's descriptor),
 * SDP server 1 (the headphone asking for our records), 1 spare. */
#define MAX_NR_L2CAP_CHANNELS            10
/* HID control + interrupt, AVDTP, AVRCP, SDP server, 1 spare. */
#define MAX_NR_L2CAP_SERVICES             6
#define MAX_NR_HID_HOST_CONNECTIONS       3  /* 2 pads + one that is refused or leaving */
#define MAX_NR_AVDTP_CONNECTIONS          1
#define MAX_NR_AVDTP_STREAM_ENDPOINTS     1  /* SBC only */
#ifndef NSPIRE_BT_NO_AVRCP
#define MAX_NR_AVRCP_CONNECTIONS          2  /* controller + target role on the headphone */
#else
#define MAX_NR_AVRCP_CONNECTIONS          0  /* -DNSPIRE_BT_NO_AVRCP: the volume in the samples only */
#endif
#define MAX_NR_AVRCP_BROWSING_CONNECTIONS 0
#define MAX_NR_SERVICE_RECORD_ITEMS       3  /* A2DP source, AVRCP target, AVRCP controller */
#define MAX_NR_BTSTACK_LINK_KEY_DB_MEMORY_ENTRIES 0  /* link keys live in the TLV store */
#define MAX_NR_RFCOMM_MULTIPLEXERS        0
#define MAX_NR_RFCOMM_SERVICES            0
#define MAX_NR_RFCOMM_CHANNELS            0
#define MAX_NR_BNEP_SERVICES              0
#define MAX_NR_BNEP_CHANNELS              0
#define MAX_NR_HFP_CONNECTIONS            0
#define MAX_NR_GOEP_SERVER_SERVICES       0
#define MAX_NR_GOEP_SERVER_CONNECTIONS    0
#ifdef NBT_LE_CONNECT
#define MAX_NR_GATT_CLIENTS               2  /* one per BLE pad */
#define MAX_NR_HIDS_HOSTS                 2
#define MAX_NR_SM_LOOKUP_ENTRIES          3
#define MAX_NR_WHITELIST_ENTRIES          4  /* bonded BLE pads we wait for */
#define MAX_NR_LE_DEVICE_DB_ENTRIES       0  /* LE bonds live in the TLV store */
#define NVM_NUM_DEVICE_DB_ENTRIES         4  /* le_device_db_tlv: BLE pads kept */
#else
#define MAX_NR_GATT_CLIENTS               0
#define MAX_NR_HIDS_HOSTS                 0
#define MAX_NR_SM_LOOKUP_ENTRIES          0
#define MAX_NR_WHITELIST_ENTRIES          0
#define MAX_NR_LE_DEVICE_DB_ENTRIES       0
#define NVM_NUM_DEVICE_DB_ENTRIES         0
#endif
#define MAX_NR_BATTERY_SERVICE_CLIENTS    0

/* Link keys in the TLV store (btstack_link_key_db_tlv): paired devices kept
 * across runs. 8 is plenty for a calculator (2 pads, a few headphones); the
 * manager's own records (name, kind, last headphones) use the same count. */
#define NVM_NUM_LINK_KEYS                 8

#endif
