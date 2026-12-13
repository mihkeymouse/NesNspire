NesNspire's in-game menu
=======================

The menu of the owner's gpSP port (r19, the "plain" look), adapted to a NES emulator: white page, IBM Plex Mono
at 11 px in two weights, capitals only, the picked thing a black block with white type.

    SETTINGS            SAVES  GAMES            QUIT

It is NOT wired into the frontend yet. Nothing outside this directory and tests/menu/ was changed; the ROM picker
is untouched. This file says what the integrator has to add.


The files
---------

  nes_menu.h           the module's whole interface (C and C++)
  menu_port.h          what the frontend has to implement: screen, keys, clock
  nes_menu.c           the menu's logic: what every key does, the questions, the settings' table
  nes_menu_screens.c/h the screens (gpSP's nspire_ui_screens.c, the ones kept)
  nspire_ui.c/h        the kit (gpSP's nspire_ui.c: type, blocks, band, pictures), trimmed
  nspire_ui_font.h     IBM Plex Mono Regular and Medium, 11 px
  nes_settings.c       nes_settings_defaults / _load / _save (gpSP's selfstore, marker "NESNSETS")
  nes_selfstore.h      the store's two functions
  nes_osd.c            the fps readout and the message drawn over the game
  fonts/IBMPlexMono-OFL.txt   the type's licence (SIL OFL 1.1): it has to ship with the sources

All of it is C99 (it also compiles as gnu99 with nspire-gcc). The frontend, C++, includes nes_menu.h and
menu_port.h only; both have extern "C".


The Makefile
------------

The Makefile already has a %.o: %.c rule (nspire-gcc, CFLAGS -O3 -marm -Isrc -Wall). Add the five objects:

  OBJS := \
  	src/ndless/InfoNES_System_Ndless.o \
  	... \
  	src/ndless/menu/nes_menu.o \
  	src/ndless/menu/nes_menu_screens.o \
  	src/ndless/menu/nspire_ui.o \
  	src/ndless/menu/nes_settings.o \
  	src/ndless/menu/nes_osd.o

No -I is needed (the module's files include each other by name; the frontend includes
"menu/nes_menu.h" and "menu/menu_port.h"). No -D is needed: NES_MENU_HOST is the PC test's only (a text cut
short becomes a line on stderr, and the test can read the words drawn).

With the Makefile's own flags the five files compile without a warning (nspire-gcc, GCC 14.2). With gcc on the PC
at -O1 the kit's wrap() gets -Wformat-truncation warnings (its lines are cut on purpose): tests/menu/run.sh
builds with -Wno-format-truncation, add it if a compiler complains.

The size, measured (arm-none-eabi-size, nspire-gcc -marm -march=armv5te -mtune=arm926ej-s):

                 text    data     bss
  -O2          42,774      48  44,632     (38,837 text after --gc-sections with -ffunction-sections
                                           -fdata-sections; 14.6 K of it is the type and other tables)
  -O3 (the Makefile's flags)
               53,178      48  44,644

The Makefile links with -Wl,--gc-sections but compiles without -ffunction-sections, so the 4 K of kit that the
menu doesn't call stays in unless that flag is added for these files. The menu isn't speed critical: -O2 or -Os
for src/ndless/menu/ would save 10 K over -O3.


Memory
------

Static (bss): 44.6 K. The picture scaler's tables 15.8 K, the scaled picture's buffer 12.3 K, the paused game's
tile 12.3 K, the rest small (text lines, the states' table).

Heap: while the menu is open only, slots x 12,288 bytes for the states' pictures (nine slots: 110,592 bytes),
given back before nes_menu_run returns. If there is no memory the menu works and the states' tiles show no
pictures. nes_settings_save takes 4,112 bytes for the time of the call.

Stack: about 1.8 K at the deepest under nes_menu_run (nes_menu_run 248 bytes, a question's screen 152, the kit's
wrap 1,160, the type's layout under it about 100: from -fstack-usage; no recursion, no alloca), plus whatever the
host's slot_save / slot_load / slot_delete need: they are called from inside it.

One menu at a time: nes_menu_run is not re-entrant, and its state is static.


What the frontend has to implement (menu_port.h)
------------------------------------------------

  menu_port_screen()      the 320x240 RGB565 frame the menu draws into (the frontend's screen_buf). The menu
                          draws the whole frame each time; it need not be aligned.
  menu_port_present()     show it (lcd_blit(screen_buf, SCR_320x240_565)).
  menu_port_poll()        sample the keys once. The menu calls it once a frame; menu_port_down and
                          menu_port_pressed then answer for that sample: down = held at it, pressed = held at
                          it and not at the one before.
  menu_port_ticks()       a clock of 32,768 ticks a second that wraps (only differences are used).
  menu_port_wait_until(t) wait until the clock reaches t (at most a few frames away); idle the CPU here.
  menu_port_time()        seconds since 1970, the same clock as the times slot_info gives: the menu shows the
                          difference ("6 MIN AGO"). 0 from both is fine: no time is shown.

The keys:

  MK_UP MK_DOWN MK_LEFT MK_RIGHT   the touchpad's arrows, and 8 2 4 6 (as in the game)
  MK_ENTER   enter (ctrl too if wanted: gpSP has "the keys on A and B are enter and esc too", and ctrl is the
             NES's A; there is no MK_CTRL, so it is the port's choice)
  MK_ESC     esc
  MK_SHIFT   shift, the NES's B: the menu takes it as esc
  MK_MENU    menu
  MK_S MK_D  the letters S and D
  MK_DEL     del
  MK_TAB     tab (KEYS: a second key)

Settings > Keys also needs, after the same menu_port_poll:

  menu_port_key_new()     the key that went down at that sample, by nes_platform.h's numbers (1 to 128), or 0
  menu_port_pad_new()     a controller's button that went down, 1 + its bit (usbpad.h's), or 0
  menu_port_pad_name()    the first player's controller's name, or NULL with none in (no controller view)

A key that is down when nes_menu_run is called (the menu key that opened it, a button held in the game) does
nothing until it has been let go, and nes_menu_run returns only once every MK_ key is up (it gives up after
1.5 s), so the enter that picked RESUME isn't the game's Start. Home and On are the frontend's: the menu doesn't
see them.


The calls to make
-----------------

At the start, once:

    nes_settings s;
    nes_settings_load(argv[0], &s);        /* -1: none stored yet or damaged; s is the defaults then */
    static const char *const credits[] = { "Port\t...", "InfoNES\tJay Kumogata", "Thanks\tThe Ndless team" };
    nes_menu_credits(credits, 3);          /* ABOUT's lines, "NAME\tWHAT", at most NES_ABOUT_CREDITS (5) */

The settings are kept in the program file itself (gpSP's scheme): 4,096 bytes and a 16-byte footer after the
program's own bytes, added by the first nes_settings_save, written in place afterwards, with a sum, so a write
cut short reads as "no settings". The path is the .tns as started (argv[0] after enable_relative_paths). Save
when the menu returns if settings_changed was called, not on every change.

When the menu key is pressed in a game (pause the sound first):

    nes_menu_host h;
    h.title = the game's name;  h.version = "v1.2";
    h.picture = the paused frame, 256 x 240 RGB565 (WorkFrame converted; not screen_buf, which is scaled);
    h.settings = &s;  h.slots = 9;
    h.slot_info = ...; h.slot_save = ...; h.slot_load = ...; h.slot_delete = ...; h.settings_changed = ...;
    switch (nes_menu_run(&h)) {
      case NES_MENU_RESUME:  go on (a save may have been made: slot_save was called);
      case NES_MENU_LOADED:  slot_load was called and said 0: go on from the loaded state;
      case NES_MENU_GAMES:   write the game's save, go to the ROM picker;
      case NES_MENU_RESET:   reset the game, go on;
      case NES_MENU_QUIT:    write the game's save, leave.
    }

The menu draws over the whole frame: draw the game's frame (and its border) again afterwards.

The host's functions. Slots are numbered from 0 here; the menu shows them from 1 ("SLOT 1" is slot 0).

  slot_info(slot, out)     out->used, out->time (seconds since 1970, 0 = not known: such a state sorts last and
                           shows no age), out->thumb (96 x 64 RGB565, or NULL: no picture). The menu copies the
                           picture before its next slot_info call, so one buffer of the host's does for all.
                           Called for every slot when the menu opens and again after a delete or a failure.
  slot_save(slot, thumb)   save the paused game there; thumb is the menu's 96 x 64 picture of it (12,288
                           bytes) to keep with the state, good only for the time of the call. 0 = saved. Anything
                           else: the menu says "COULDN'T SAVE" and stays open.
  slot_load(slot)          0 = loaded (the menu returns NES_MENU_LOADED). Anything else: "THAT SAVE CAN'T BE
                           LOADED", the menu stays open and the game must be as it was.
  slot_delete(slot)        0 = gone.
  settings_changed(s)      after every change of a value (each step of the volume too): apply it. The menu
                           hides the game while open, so only the volume could be heard; the rest shows on
                           return.

Any of the five may be NULL (no states: slots = 0).

  disk_sides, disk_side(), disk_insert(side)   a Disk System game: how many sides its disk has, the side in
                           the drive (from 0, -1 none), and put one in (-1 takes the disk out). With
                           disk_sides 0 (a cartridge) there is no Disk tile.
  controllers(out, max)    Settings > Controller's lines: the controllers in (name, player 1 / 2 / 0, USB or
                           Bluetooth); how many. NULL: none ever.
  bluetooth                nes_bt_ops (NULL: no Bluetooth tile). The page's switch also sets s->bluetooth and
                           s->bluetooth_set (the player's choice; else Bluetooth starts on, as gpSP 2.0).

The settings' values:

  volume       0..20
  screen_size  0 ORIGINAL (256 x 240, a border), 1 FIT (292 x 240, the NES's 4:3), 2 STRETCH (320 x 240)
  frameskip    0 AUTO, 1 OFF, 2..4 = skip 1..3 frames
  fps_counter  0 OFF, 1 ON
  palette      0 DEFAULT (InfoNES's), 1 NTSC
  hide_edges   0 SHOWN, 1 HIDDEN (the top and bottom 8 lines)
  bluetooth    0 OFF, 1 ON (the default), with bluetooth_set 1 once the player has switched it
  keys[a][2]   each action's (NES_ACT_*) calculator keys, nes_platform.h's numbers, 0 none
  pad[a][2]    its controller buttons, 1 + the bit, 0 none. nes_keys_defaults() puts both back as they come.

Over the game, each frame, on the frame about to be shown:

    if (s.fps_counter) nes_osd_fps(screen_buf, fps);       /* "FPS: 60", top left */
    nes_osd_toast(screen_buf, NULL);                       /* the message, bottom left, while it is up */

and when something happens: nes_osd_message("Saved"); nes_osd_message("Slot 3 loaded"). The message stays up
2 s (longer for a long one) by menu_port_ticks. nes_osd_toast(frame, "text") draws a text at once instead, for a
frontend that keeps its own clock. Both draw a black plate 13 rows high (NES_OSD_H), as wide as the words, and
touch nothing else. With ORIGINAL or FIT the plate's left end is on the border, which the game's frames don't
redraw: clear the corner once when nes_osd_active() goes from 1 to 0 (and when the fps counter is switched off).

nes_menu_thumb(thumb, picture) makes the same 96 x 64 picture the menu gives slot_save (rows 13-225 of the frame:
a tile is 3:2, the picture 4:3), for a state saved outside the menu.


What the keys do
----------------

The menu opens on SAVES with the arrows in its tiles and RESUME picked.

Anywhere: arrows repeat while held (after 0.4 s, 15 a second). esc and shift are the same key.

The top row (a word is the black block):
  left, right    the word before or after, going round (QUIT, right: SETTINGS)
  down, enter    SETTINGS, SAVES: into its tiles, on the tile last picked there
                 GAMES: leaves with NES_MENU_GAMES
                 QUIT: enter leaves with NES_MENU_QUIT; down does nothing
  esc, menu      back to the game (NES_MENU_RESUME)

SAVES' tiles: RESUME, SAVE, then the states, the newest first, three across; a seventh scrolls (a bar at the
right says where):
  arrows         move; left and right stop at a row's ends, down stops at the last row (down from above a row's
                 gap goes to the last tile); up from the first row: the top row
  enter          RESUME: back to the game. SAVE: saves to the first free slot, back to the game.
                 A state: loads it (NES_MENU_LOADED).
  S              on a state: "REPLACE SLOT N?", then saves over it and back to the game. On RESUME or SAVE: as
                 enter on SAVE.
  D, del         on a state: "DELETE SLOT N?", then deletes it; the menu stays, the band says what happened.
  esc, menu      back to the game
  With every slot used SAVE's band says "NO FREE SLOT: OVER SLOT N, THE OLDEST" and enter asks "REPLACE SLOT N?"
  first.
  The band: the game's name on RESUME, "TO SLOT N" on SAVE, "SLOT N . 6 MIN AGO   S SAVE  D DELETE" on a state.

SETTINGS' tiles, three across, a name over its value (as gpSP 2.0: [DISK] VOLUME SCREEN SIZE FPS COUNTER /
PALETTE KEYS CONTROLLER / [BLUETOOTH] MORE; MORE holds FRAMESKIP EDGES [SCREEN MODE] RESET GAME ABOUT):
  arrows         left and right: the tile before or after, going round; up and down: the row above or below,
                 down from the last row going round; up from the first row: the top row (on MORE: going round)
  enter          FPS COUNTER, PALETTE, EDGES, SCREEN SIZE (four values or fewer): the next value, at once
                 VOLUME, FRAMESKIP (more than four): the value goes between < >; then left and right change it
                 (stopping at its ends), enter keeps it, esc puts it back as it was, up and down keep it and
                 move on
                 KEYS, CONTROLLER, BLUETOOTH, MORE, ABOUT: the page (esc or menu: back to the tile)
                 RESET GAME: "RESET THE GAME?", then NES_MENU_RESET
                 DISK (a Disk System game's first tile, with disk_sides set): the next side in, after the last
                 none ("NO DISK"), then the first again; the band says which went in
  esc, menu      to the top row (from there esc is the game); on MORE back to its tile

KEYS: a line for each action (UP ... SELECT, TURBO A, TURBO B, MENU, FAST FORWARD, SAVE STATE, LOAD STATE,
PALETTE, FPS COUNTER, QUIT), then RESET KEYS; the calculator's keypad at the right, each key marked with what it
does. up and down move, going round, and scroll.
  enter          then a key: the line's only key ("PRESS A KEY" while waited for; esc: nothing changes)
  tab            then a key: a second one
  del            no key (MENU keeps one: "THE MENU KEEPS A KEY")
  left, right    with a controller in (menu_port_pad_name): its buttons, the whole width, set the same way
  A key another line has: "S IS SAVE STATE" / "USE IT FOR A INSTEAD?" (KEEP picked first), then it moves. The
  menu's last calculator key is never taken. RESET KEYS: asked, then nes_keys_defaults.

CONTROLLER: a line for each controller in, its player and USB or Bluetooth at the right; with none a sentence.

BLUETOOTH: the switch and SEARCH as two tiles, the devices under them (PAIRED, then FOUND, scrolling). Arrows
move among the tiles and down into the list; enter pairs a found device, connects or disconnects a paired one,
stops one being paired; del forgets a paired one (asked first). It searches as it opens and every 5 s.

A question ("NO, KEEP IT" / "DELETE"): the safe answer is picked first; any arrow picks the other; enter takes
the picked one, only once the key that asked has been let go; esc or menu is the safe answer. A message has one
answer, OK.


The tests
---------

  tests/menu/run.sh           builds the module for the PC with the sanitizers on, draws every screen and state
                              into build/menu-shots/*.png (2x) through the real code with scripted keys in
                              virtual time, and checks what nes_menu_run returns and what it asked of the host:
                              81 cases, written out by hand from "What the keys do" above
  tests/menu/run.sh --arm     also compiles with nspire-gcc and prints the size and what the module needs from
                              outside (libc's files and strings, malloc, the eight menu_port_ functions)

The pictures in the tiles are real NES frames made at test time by build/host/nes-host from ROMs under
$NES_ROMS (default ~/nspire/build/nes-testroms: smb.nes, zelda.nes). Neither ROMs nor pictures are committed
(build/ is ignored).


What of gpSP's menu was left out
--------------------------------

Asked for: link cable, cheats, the USB drive page, folders, brightness.
With them, having nothing to do here: AUTOSAVE, GAMES' grid of covers (GAMES leaves to the existing ROM picker),
marking / packing / copying saves, the battery reading in the band (the port has no call for it), the big word
type and the icons of gpSP's older looks, the paused game as a backdrop.

Different from gpSP on purpose:
  - FRAMESKIP has five values, so by r19's rule (four at most go round on enter) it is changed between < >.
  - On Keys' keypad the lit key under a word wider than the key (MENU) is a block as wide as the word; in gpSP's
    the word's ends are white on white.
  - Nine tiles use the three rows that fill the screen (gpSP's change of 2026-12-12), not the four-row grid.
  - KEYS' actions are the NES's buttons and NesNspire's hotkeys; the controller's buttons apply to both players.


Not checked on a calculator
---------------------------

Everything above was run on the PC only (and compiled, not run, for the calculator). Not verified: the look on
the real LCD; nes_settings_save on a .tns under Ndless (the same code works in gpSP, but NesNspire's file is made
by genzehn + make-prg: check that the program still starts after the first save appended to it, and that a
transfer over a new build keeps or loses the settings as expected); key capture, the controller view and the
Bluetooth page with a real keypad, controller and dongle.
