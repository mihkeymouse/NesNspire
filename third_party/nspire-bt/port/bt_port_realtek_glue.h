/* nspire-bt: force-included (-include) when BTstack's unmodified
 * chipset/realtek/btstack_chipset_realtek.c is compiled (the calculator,
 * the host tests, the PC). BTstack asks for "<folder>/rtl8761bu_fw" and
 * "<folder>/rtl8761bu_config"; files sent to a TI-Nspire end in .tns.
 *
 * Its file access and its heap go through the port (port/bt_port_fw.c):
 *  - fopen/fseek/ftell/fread/fclose: from the copies the calculator port
 *    read into RAM before the power-on (no file I/O while the upload runs;
 *    a 0-byte file counts as missing), or else from the file system
 *    (".bin.tns", ".tns", ".bin" or the plain name), as the PC does;
 *  - malloc/free: counted (what an upload cut short leaves is freed by the
 *    port before the next power-on and at the stop); the buffer it mallocs
 *    for a whole file it then reads is the RAM copy itself (no second copy);
 *  - printf: the port's log.
 * Its file reading needs HAVE_POSIX_FILE_IO (stdio is enough), whatever the
 * project's config says. */
#ifndef BT_PORT_REALTEK_GLUE_H
#define BT_PORT_REALTEK_GLUE_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef HAVE_POSIX_FILE_IO
#define HAVE_POSIX_FILE_IO
#endif

FILE *bt_port_fw_fopen(const char *name, const char *mode);
int bt_port_fw_fclose(FILE *f);
int bt_port_fw_fseek(FILE *f, long off, int whence);
long bt_port_fw_ftell(FILE *f);
size_t bt_port_fw_fread(void *buf, size_t size, size_t n, FILE *f);
void *bt_port_fw_malloc(size_t n);
void bt_port_fw_free(void *p);
int bt_port_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* BTstack's own static patch buffer (its definition follows in the chipset
 * file: this is a tentative definition of the same object), so that the
 * port can free and clear what an upload cut short left behind (BTstack
 * asserts it is NULL at the next upload). */
static uint8_t *patch_buffer;
uint8_t **bt_port_rtk_patch_buffer(void);
uint8_t **bt_port_rtk_patch_buffer(void)
{
    return &patch_buffer;
}

#define fopen  bt_port_fw_fopen
#define fclose bt_port_fw_fclose
#define fseek  bt_port_fw_fseek
#define ftell  bt_port_fw_ftell
#define fread  bt_port_fw_fread
#define malloc bt_port_fw_malloc
#define free   bt_port_fw_free
#define printf bt_port_printf

#endif
