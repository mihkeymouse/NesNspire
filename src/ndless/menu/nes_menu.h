/* NesNspire's in-game menu: the one from the owner's gpSP port (r19), adapted to a NES emulator.
 *
 *     SETTINGS            SAVES  GAMES            QUIT
 *
 * One screen: a word in each corner and the selector between them; under it the picked word's things; a band
 * with one line at the bottom. The menu key in a game opens it on SAVES with RESUME picked.
 * src/ndless/menu/README.txt says what every key does and how to wire it in. The module touches no hardware:
 * the screen, the keys and the clock come through menu_port.h, the save states through the host's functions. */
#ifndef NES_MENU_H
#define NES_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What a key or a controller's button can do (Settings > Keys): the NES's buttons, then the hotkeys. */
enum {
  NES_ACT_UP, NES_ACT_DOWN, NES_ACT_LEFT, NES_ACT_RIGHT, NES_ACT_A, NES_ACT_B, NES_ACT_START, NES_ACT_SELECT,
  NES_ACT_TURBO_A, NES_ACT_TURBO_B,   /* A or B pressed and let go 15 times a second while held */
  NES_ACT_MENU, NES_ACT_FAST_FORWARD, NES_ACT_SAVE_STATE, NES_ACT_LOAD_STATE, NES_ACT_PALETTE, NES_ACT_FPS,
  NES_ACT_QUIT,
  NES_ACTIONS
};
#define NES_ACT_BUTTONS (NES_ACT_TURBO_B + 1)   /* the NES's own: a second controller plays these too */
#define NES_KEY_SLOTS 2                         /* keys an action can have, and buttons */

typedef struct {
  uint8_t volume;        /* 0..20 */
  uint8_t screen_size;   /* 0 original, 1 fit, 2 stretch */
  uint8_t frameskip;     /* 0 auto, 1 off, 2..4 = skip 1..3 */
  uint8_t fps_counter;   /* 0 off, 1 on */
  uint8_t palette;       /* 0 default, 1 NTSC */
  uint8_t hide_edges;    /* 0 shown, 1 hidden */
  uint8_t bluetooth;     /* 0 off, 1 on (the Bluetooth page's switch) */
  uint8_t full_colour;   /* 0 the fast screen where the calculator has one, 1 a 16-bit picture always */
  uint8_t bluetooth_set; /* 1: the player set the switch; 0: a file from before Bluetooth came on by default (it
                            is then on, as gpSP has it) */
  uint8_t ff_hold;       /* fast forward's key: 0 toggles it (a press on, a press off), 1 while it is held */
  uint8_t reserved[6];
  /* (from here on: a file of a build without them leaves them at their defaults) */
  uint8_t keys[NES_ACTIONS][NES_KEY_SLOTS];   /* the calculator's keys (nes_platform.h's numbers, 1-128), 0 none */
  uint8_t pad[NES_ACTIONS][NES_KEY_SLOTS];    /* a controller's buttons: 1 + the button's bit (nes_devices.h's
                                                 DEVICES_PAD_*, by its place on the controller), 0 none */
} nes_settings;

/* Every key and button as NesNspire comes. */
void nes_keys_defaults(nes_settings *s);
/* A calculator key's name as the keypad prints it ("ctrl", "8", "A"), NULL for a number that is no key. */
const char *nes_key_name(int key);
/* A controller button's (1 + its bit) name: by its place, as the pad library has it ("Bottom", "L1", "Start"). */
const char *nes_pad_name(int button);

/* Bluetooth, for Settings > Bluetooth (gpSP's page: its nspire_bluetooth.h, said again here so that the menu needs
 * nothing of the device layer): what is paired and what a search heard, and what the page can ask. */
enum { NES_BT_FOUND, NES_BT_PAIRING, NES_BT_PAIRED, NES_BT_CONNECTING, NES_BT_CONNECTED };
typedef struct nes_bt_device {
  char name[48];          /* "" until its name is heard (the address shows) */
  char address[18];       /* "5C:F3:70:9A:21:0B" */
  char what[12];          /* "Controller", "Headphones", "Phone"..., "" when nothing says */
  uint8_t state;          /* NES_BT_*: FOUND is not paired */
  uint8_t usable;         /* a controller or headphones (the others are listed after them) */
  uint8_t weak;           /* its signal is weak (said beside it) */
  int8_t rssi;            /* dBm, 0 not known: the stronger first */
  uint8_t reconnecting;   /* the last headphones are being reconnected in the background */
} nes_bt_device;
typedef struct nes_bt_ops {
  int (*present)(void);                           /* 1: a dongle is in */
  int (*on)(void);
  void (*set_on)(int on);
  int (*searching)(void);
  void (*search)(int start);                      /* 1 the player's, 2 the page's own again, 3 as it opens; 0 stop */
  int (*devices)(nes_bt_device *out, int max);    /* everything paired or heard, any order */
  int (*pair)(const char *address);
  int (*connect)(const char *address, int on);    /* a paired one: connect (1) or disconnect (0) */
  int (*forget)(const char *address);
  const char *(*status)(void);                    /* what it is doing now ("Pairing Pro Controller..."), or NULL */
  int (*stop)(const char *address);               /* a pairing or a connect under way */
  const char *(*why_not)(const char *address);    /* why this one can't be connected here, or NULL */
  int (*switching)(void);                         /* 1 asked on and still starting, 2 asked off and stopping */
} nes_bt_ops;
/* A controller that is in, for Settings > Controller. */
typedef struct nes_pad_line {
  char name[48];          /* "Xbox 360 Controller", "DualSense Wireless Controller" */
  uint8_t player;         /* 1 or 2; 0: a third, which plays nothing */
  uint8_t bluetooth;      /* 1 through Bluetooth, 0 USB */
} nes_pad_line;

void nes_settings_defaults(nes_settings *s);          /* volume 14, stretch, auto, off, default, shown */
/* settings kept inside the program file (the selfstore scheme, its own marker "NESNSETS"); 0 = ok */
int  nes_settings_load(const char *program_path, nes_settings *s);
int  nes_settings_save(const char *program_path, const nes_settings *s);

#define NES_THUMB_W 96
#define NES_THUMB_H 64
typedef struct { int used; uint32_t time; /* seconds since 1970, 0 unknown */ const uint16_t *thumb; /* NES_THUMB_W x NES_THUMB_H RGB565, valid until the next slot_info call */ } nes_slot_info;
typedef struct {
  const char *title;                 /* the game's name */
  const char *version;               /* for ABOUT */
  const uint16_t *picture;           /* the paused game: 256 x 240 RGB565 */
  nes_settings *settings;            /* edited in place */
  int slots;                         /* how many state slots exist (up to 9) */
  int  (*slot_info)(int slot, nes_slot_info *out);                 /* 0 ok */
  int  (*slot_save)(int slot, const uint16_t *thumb);              /* thumb: NES_THUMB_W x NES_THUMB_H made by the menu from picture; 0 ok */
  int  (*slot_load)(int slot);                                     /* 0 ok */
  int  (*slot_delete)(int slot);                                   /* 0 ok */
  void (*settings_changed)(const nes_settings *s);                 /* called on every change, to apply it live */
  const nes_bt_ops *bluetooth;                                     /* optional: Settings gets a Bluetooth tile and its page; NULL: neither */
  const char *(*keys_status)(void);                                /* optional: the KEYS tile's help line ("Controller 1: Xbox 360 pad") */
  const char *(*sound_status)(void);                               /* optional: the Volume tile's help line ("USB audio connected: 48000 Hz"); NULL or returning NULL: "Needs a USB sound adapter" */
  int fast_screen;                                                 /* 1: the calculator has the fast screen: Settings gets a Screen mode tile */
  /* optional, a Disk System game's: Settings gets a Disk tile first (the side in the drive; enter puts the next in) */
  int disk_sides;                                                  /* the disk's sides; 0: not a disk game, no tile */
  int  (*disk_side)(void);                                         /* the side in the drive, from 0; -1: none */
  void (*disk_insert)(int side);                                   /* puts that side in; -1 takes the disk out */
  /* optional: Settings > Controller lists the controllers in (USB or Bluetooth); NULL: the page says none */
  int  (*controllers)(nes_pad_line *out, int max);
} nes_menu_host;
enum { NES_MENU_RESUME, NES_MENU_LOADED, NES_MENU_GAMES, NES_MENU_RESET, NES_MENU_QUIT };
int nes_menu_run(const nes_menu_host *host);
/* in the game, over the picture: a short message for about 2 s ("SAVED", "SLOT 3 LOADED") and the fps readout,
 * drawn by the frontend calling these with its own 320x240 RGB565 frame */
void nes_osd_toast(uint16_t *frame320x240, const char *text);
void nes_osd_fps(uint16_t *frame320x240, int fps);

/* ---- Beside the above (nothing above depends on them) ---- */

/* ABOUT's credits: up to NES_ABOUT_CREDITS lines the host passes, each "NAME\tWHAT" (a tab between the two
 * columns; without one the line goes in the second column, under the one before). The pointers are kept, not
 * copied. Without a call ABOUT shows its own lines (NesNspire, the version, InfoNES). */
#define NES_ABOUT_CREDITS 5
void nes_menu_credits(const char *const *lines, int count);

/* The toast's clock, for a frontend that doesn't want to keep one: nes_osd_message keeps the text (63
 * characters) and when it was said; nes_osd_toast(frame, NULL) then draws it while it is up (2 s, and 70 ms a
 * character past the 14th: its reading time) and nothing afterwards. nes_osd_active: whether it is still up (a
 * picture that doesn't fill the screen has to clear the corner once when this goes back to 0).
 * nes_osd_toast(frame, text) with a text draws that text now, whatever was said. */
void nes_osd_message(const char *text);
int  nes_osd_active(void);
/* What they draw on: a black plate NES_OSD_H rows high in a corner, as wide as its words (the fps at the top
 * left, the message at the bottom left). */
#define NES_OSD_H 13

/* The paused picture as a save's picture (what the menu gives slot_save): rows 13-225 of the 256 x 240 frame, the
 * part a 4:3 television shows at 3:2, scaled to NES_THUMB_W x NES_THUMB_H. For a frontend that saves a state
 * outside the menu and wants the same picture. */
void nes_menu_thumb(uint16_t *thumb, const uint16_t *picture256x240);

#ifdef __cplusplus
}
#endif

#endif
