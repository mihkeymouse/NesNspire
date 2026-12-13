/* Ndless's keys as the test platform's key numbers (nes_platform.h's PK_). */
#ifndef FAKE_KEYS_H
#define FAKE_KEYS_H
#include "../../../src/ndless/nes_platform.h"
typedef int t_key;
#define KEY_NSPIRE_UP PK_UP
#define KEY_NSPIRE_DOWN PK_DOWN
#define KEY_NSPIRE_LEFT PK_LEFT
#define KEY_NSPIRE_RIGHT PK_RIGHT
#define KEY_NSPIRE_2 PK_2
#define KEY_NSPIRE_4 PK_4
#define KEY_NSPIRE_6 PK_6
#define KEY_NSPIRE_8 PK_8
#define KEY_NSPIRE_ENTER PK_ENTER
#define KEY_NSPIRE_ESC PK_ESC
#define KEY_NSPIRE_HOME PK_HOME
#define KEY_NSPIRE_MENU PK_MENU
#ifdef __cplusplus
extern "C"
#endif
int isKeyPressed(t_key key);
#endif
