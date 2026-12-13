/* nspire-bt: what the port's files share (not for the profiles). */
#ifndef BT_PORT_INTERNAL_H
#define BT_PORT_INTERNAL_H

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

/* bt_port_log.c */
void btp_log_setup(uint32_t (*now_ms)(void), void (*line_hook)(const char *));
/* the firmware files' opens on the file system so far (a bring-up makes none: r19-bt) */
unsigned btp_fw_file_opens(void);
/* 1: the files' copies stay after an upload (freed by btp_fw_unload only) */
void btp_fw_keep(int on);
void btp_log_step_hook(void (*fn)(const char *line));
void btp_log_reset(void);
void btp_log_line(const char *text);
void btp_log_v(const char *fmt, va_list ap);

/* bt_port_tlv.c: the key store in RAM, its file */
void btp_tlv_init(void);
int  btp_tlv_load(const char *path);    /* entries read, 0 none/no file, < 0 bad file (ignored) */
int  btp_tlv_save(const char *path);    /* 0, < 0 */
int  btp_tlv_dirty(void);
extern int (*btp_tlv_cut_hook)(int step);   /* (tests) a reset at a step of the save */
extern int (*btp_tlv_rename)(const char *from, const char *to);   /* (tests) rename() */
extern void (*btp_tlv_on_dirty)(void);  /* called when the store becomes dirty (the idle word) */
unsigned btp_tlv_entries(void);
unsigned btp_tlv_bytes(void);
const void *btp_tlv_impl(void);         /* const btstack_tlv_t * */
void *btp_tlv_context(void);

/* bt_port_fw.c: the Realtek chipset's files (fopen of a name without .tns) */
struct btp_fw_note {
    char path[160];                     /* the last file asked for, as found or as tried */
    long size;                          /* -1: not found */
};
void btp_fw_reset(void);
const struct btp_fw_note *btp_fw_last(int config); /* 0 firmware, 1 config */
unsigned btp_fw_opens(void);
/* The calculator port: both files into RAM before the power-on (the names
 * BTstack asks for, in dir; missing or empty ones stay missing, with no
 * file I/O later either); bytes held. Freed by the chipset when it is done
 * with them, or by btp_fw_unload(). */
void btp_fw_load_begin(const char *dir, const char *fw, const char *config);
int btp_fw_load_step(uint32_t max);     /* one step (opens a file, or reads <= max bytes of it): 1 done */
uint32_t btp_fw_max_step(void);         /* the most bytes one step read */
void btp_fw_unload(void);
uint32_t btp_fw_ram(void);              /* the copies' bytes still held */
uint32_t btp_fw_drop_leftover(void);    /* an upload cut short: its patch buffer freed (bytes) */
unsigned btp_fw_heap_blocks(void);      /* the chipset's own allocations still held */
uint32_t btp_fw_heap_bytes(void);       /* ... their bytes */

/* Bluetooth's heap (bt_port_info: now, peak, the last allocation that
 * failed): every malloc of the port's and the transport's is noted. */
enum { BTP_MEM_SLOTS = 1, BTP_MEM_RINGS, BTP_MEM_FIRMWARE, BTP_MEM_PATCH };
void btp_mem_note(void);                /* a block was taken: the peak looked at */
void btp_mem_failed(uint8_t what, uint32_t bytes);
/* (the tests' malloc, which can fail on purpose) */
#ifdef NUSB_OS_TEST
#include <stddef.h>
void *nusb_test_malloc(size_t n);
#define BTP_MALLOC(n) nusb_test_malloc(n)
#else
#define BTP_MALLOC(n) malloc(n)
#endif

/* bt_port_chip.c: dongles with a Realtek chip under another vendor's USB id
 * (TP-Link UB500 2357:0604 ...): the product id BTstack's Realtek table
 * knows them by (0x8771: RTL8761BU), or 0 (no Realtek firmware needed or
 * known). The calculator port and the host port alike. */
uint16_t btp_realtek_pid_for(uint16_t vid, uint16_t pid);
/* The files BTstack's Realtek chipset asks for by that product id (in its
 * folder, without extension): the firmware's name, *config the config's;
 * NULL for an id this table does not know (BTstack then reads them itself). */
const char *btp_realtek_files(uint16_t rtk_pid, const char **config);

#endif
