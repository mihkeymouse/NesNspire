/* Bluetooth for NesNspire's menu: gpSP's page operations (nspire_bt_page.c, struct nspire_bt_ops of
 * nspire_bluetooth.h) handed to the NES menu as its own nes_bt_ops (menu/nes_menu.h), so the menu needs none of
 * the device layer's headers; and the two names gpSP's own page file (nspire_devices.c, not taken: it is gpSP's
 * menu) gave the glue: the installed operations and a toast's words. The page itself is menu/nes_menu.c's
 * bluetooth_page. */
#include "common.h"
#include "nspire_bluetooth.h"
#include "nspire_bt_glue.h"
#include "nes_devices.h"
#include "menu/nes_menu.h"
#include <stdio.h>
#include <string.h>

const struct nspire_bt_ops *nspire_bt;

/* (gpSP nspire_devices.c:45, its words) */
void nspire_bt_toast_text(char *out, unsigned size, int kind, int player, int connected)
{
  const char *how = connected ? "connected" : "disconnected";
  if (kind == BT_CONTROLLER && player > 0)
    snprintf(out, size, "Controller %d %s%s", player, how, connected ? " (Bluetooth)" : "");
  else if (kind == BT_CONTROLLER)
    snprintf(out, size, "Controller %s%s", how, connected ? " (Bluetooth)" : "");
  else if (kind == BT_HEADPHONES)
    snprintf(out, size, "Headphones %s", how);
  else
    snprintf(out, size, "Bluetooth device %s", how);
}

#define BT_MAX 40

/* everything paired or heard, as the menu's lines want it: the word for what a device says it is, and whether
 * its signal is worth a word (the lowest two of its four steps, not on a connected one: gpSP's bt_weak) */
static int op_devices(nes_bt_device *out, int max)
{
  static const char *const words[] = { "", "Controller", "Headphones", "Speaker", "Phone", "Computer", "TV",
                                       "Keyboard", "Mouse" };
  static struct bt_device d[BT_MAX];
  int n, i;

  if (!nspire_bt || !out || max <= 0)
    return 0;
  n = nspire_bt->devices(d, max < BT_MAX ? max : BT_MAX);
  if (n > max)
    n = max;
  if (n > BT_MAX)
    n = BT_MAX;
  for (i = 0; i < n; i++)
  {
    nes_bt_device *o = &out[i];
    memset(o, 0, sizeof(*o));
    snprintf(o->name, sizeof(o->name), "%s", d[i].name);
    snprintf(o->address, sizeof(o->address), "%s", d[i].address);
    snprintf(o->what, sizeof(o->what), "%s", d[i].what < sizeof(words) / sizeof(words[0]) ? words[d[i].what] : "");
    o->state = d[i].state == BT_FOUND ? NES_BT_FOUND : d[i].state == BT_PAIRING ? NES_BT_PAIRING :
               d[i].state == BT_PAIRED ? NES_BT_PAIRED : d[i].state == BT_CONNECTING ? NES_BT_CONNECTING :
               NES_BT_CONNECTED;
    o->usable = d[i].kind != BT_OTHER;
    o->weak = d[i].signal >= 0 && d[i].signal <= 1 && d[i].state != BT_CONNECTED;
    o->rssi = d[i].rssi;
    o->reconnecting = d[i].auto_reconnect;
  }
  return n;
}

const struct nes_bt_ops *devices_bluetooth(void)
{
  static nes_bt_ops ops;

  if (!nspire_bt)
    return NULL;   /* (no timer, so no USB: the menu has no Bluetooth tile) */
  ops.present = nspire_bt->present;
  ops.on = nspire_bt->on;
  ops.set_on = nspire_bt->set_on;
  ops.searching = nspire_bt->searching;
  ops.search = nspire_bt->search;
  ops.devices = op_devices;
  ops.pair = nspire_bt->pair;
  ops.connect = nspire_bt->connect;
  ops.forget = nspire_bt->forget;
  ops.status = nspire_bt->status;
  ops.stop = nspire_bt->stop;
  ops.why_not = nspire_bt->why_not;
  ops.switching = nspire_bt->switching;
  return &ops;
}

/* The setting, from the frontend: before the start it only says whether Bluetooth starts with the other USB
 * drivers; after, a change is the page's switch. */
void devices_bluetooth_set(int on)
{
  on = on != 0;
  if (!nspire_bt)
    nspire_bt_enabled = (unsigned)on;
  else if ((nspire_bt->on() != 0) != on)
    nspire_bt->set_on(on);
}
