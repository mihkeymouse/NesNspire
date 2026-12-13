/* What the menu needs of the machine: implemented by the frontend (and by tests/menu/menu_test.c on the PC).
 * The menu itself touches no hardware. src/ndless/menu/README.txt says how each of these is meant. */
#ifndef MENU_PORT_H
#define MENU_PORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint16_t *menu_port_screen(void);          /* the 320x240 RGB565 landscape frame to draw into */
void      menu_port_present(void);         /* show it */
void      menu_port_poll(void);            /* sample the keys */
int       menu_port_down(int key);         /* held at the last poll */
int       menu_port_pressed(int key);      /* went down at the last poll */
uint32_t  menu_port_ticks(void);           /* 32768 a second, wraps */
void      menu_port_wait_until(uint32_t tick);
uint32_t  menu_port_time(void);            /* seconds since 1970 */
enum { MK_UP, MK_DOWN, MK_LEFT, MK_RIGHT, MK_ENTER, MK_ESC, MK_MENU, MK_S, MK_D, MK_DEL, MK_SHIFT, MK_TAB, MK_COUNT };
/* Settings > Keys, waiting for the key to set: a calculator key that went down at the last poll (nes_platform.h's
 * numbers, 1-128; the lowest when several did), 0 none; a controller's button that did (1 + nes_devices.h's bit),
 * 0 none; the first controller's name, NULL while none is in. */
int         menu_port_key_new(void);
int         menu_port_pad_new(void);
const char *menu_port_pad_name(void);

#ifdef __cplusplus
}
#endif

#endif
