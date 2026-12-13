# src/ndless/dev: gpSP's USB device layer, vendored for NesNspire

USB sound, USB controllers and Bluetooth for NesNspire are the owner's gpSP device layer (the code that ran on his calculators), not a rewrite.
The frontend sees none of it: it calls `src/ndless/nes_devices.h`, implemented here by
`devices_nspire.c` and on the PC by `tests/frontend/fake_devices.c`.

## Whose file is whose

**gpSP's, byte for byte** (final/r19, commit 6ad8116a835b64576dabc019741c49ba17f79c55, the working tree at
~/nspire/build/r19/gpsp; check with `cmp`):
nspire_os.c/.h, nspire_exit.c/.h, nspire_usbport.c/.h, nspire_usbcycle.c, nspire_arbiter.c/.h,
nspire_padstatus.c/.h, nspire_padlog.c/.h, nspire_usbquiet.c/.h, nspire_usbpad_glue.c/.h, nspire_bt_glue.c/.h,
nspire_bluetooth.h, nspire_bt_page.c, nspire_audio.h, nspire_audio_mix.h, nspire_audio_os.c.

**gpSP's with one marked change**: nspire_audio.c. Its `#define FRAME_Q8` (the GBA's frame in timer ticks, for
the rate control) is wrapped in `#ifndef FRAME_Q8`; dev_compat.h gives the NES's frame (545.24 ticks).

**PocketSNES's adapters** (port/dev-ui, commit f166d3455737701d5c3d7132c62be5cd4be60730,
~/nspire/build/ps-port/dev-ui/frontend/dev): dev_pace.c/.h byte for byte (gpSP's rules for taking the OS's tick at
a frame's points); dev_link_stub.c with "PocketSNES" replaced by "NesNspire" in two sentences (no link cable here:
it answers the layer's questions about one, and refuses a bus power cycle while a TI device, vendor 0451, may be on
the cable); dev_log.c with NesNspire's file names, build text and two sentences (the USB log).

**NesNspire's own**:
- `../dev_compat.h` and `compat/*.h`: what the vendored files expect from the rest of gpSP. They include gpSP's
  header names (common.h, nspire.h, nspire_link.h ...); each compat header is one line including dev_compat.h.
- `dev_host.c/.h`: the clock, the keys, the files' names (a folder `nesnspire_files` beside the program; gpSP's
  `gpsp_` names become `nesnspire_`), the message line, the exit marker, over `../nes_platform.h`.
- `devices_nspire.c`: nes_devices.h, calling the layer in gpSP's order (each part names gpSP's place).
- `dev_exit_wraps.c`: `--wrap=abort` and `--wrap=nspire_os_backstop_arm` (after PocketSNES's).
- `../nes_sound.c`: the NES's five channels into the ring of stereo frames the layer's mixer reads.
- `build_id.sh`: the commit and time for the layer's logs.
- `dev_bt.c`: gpSP's Bluetooth page operations (nspire_bt_page.c) handed to the NES menu as its own `nes_bt_ops`
  (`../menu/nes_menu.h`), and the two names gpSP's menu file gave the glue. The page itself is
  `../menu/nes_menu.c` bluetooth_page (gpSP's nspire_bluetooth_page as a list on the NES menu's kit).

## Bluetooth

Controllers and headphones through a USB Bluetooth dongle: nspire_bt_glue.c and nspire_bt_page.c over
third_party/nspire-bt. It is a setting (Settings > Bluetooth, its switch), **off until switched on**: while off
nothing of it is started (no driver registered, no memory taken, nothing per frame but a test of two words).
Controllers get a player as the USB ones do (devices_nspire.c read_pads: the first in is player 1). Headphones
get the game's sound through nspire_audio.c's own path (bt_frame_end: the mixer's frames read in place, SBC
encoded in the library), with a USB adapter playing beside them or alone; the Volume setting is theirs too. The
key store (nesnspire_files/bt/bt_keys.dat.tns) is written by the glue only from a menu's key read
(devices_poll(0)), never from a game frame. gpSP's settings for the output (Automatic), the codec (Automatic)
and the buffer have no place in NesNspire's menu: they stay at gpSP's defaults.

## What is left out, on purpose

- gpSP's mid-frame input latch of Dec 11-12 (aad7ac7, c16a704): the glue files contain it
  (nspire_usbpad_latch_keys, nspire_bt_glue_latch, nspire_usbpad_wait_look, nspire_bt_glue_wait_look); nothing here
  calls them. Their callers live in gpSP's nspire_input.c and nspire_frameskip.c, which are not vendored.
- gpSP's "bank" for a save with the sound on (r19-snd: the game run ahead before a file call): its hooks
  (nspire_frameskip_run_ahead, _hold, _behind, _spare) are left undefined, which nspire_audio.c tests for. A file
  call is bracketed the r18 way (nspire_audio_serve_ahead, nspire_audio_os_call_begin/end): a call longer than the
  ring and the queue (about 100 ms) is a short silence, faded out and in.
- The USB drive, the link cable, any raising of the CPU clock.

## The rules the frontend keeps (nes_devices.h says them again)

1. `devices_first()` before anything else in main; `devices_quit()` after the last file, before the screen goes
   back; then main returns and the layer's exit handlers run (the hand-back of the timer and the keypad last).
2. A game frame: `devices_frame_end()`, the key read with `devices_poll(1)`, `devices_frame(mode)`, APU_Mute from
   `devices_sound_wanted()`, `devices_os_time()`, the platform's wait, `devices_os_point(START)`.
3. Menus and lists: `devices_pause()`, then `devices_poll(0)` and `devices_menu_tick()` with every key read.
4. Every file written while the program runs goes between `devices_write_begin()` and `devices_write_end()`.
5. Never a timer's clock select on a CX II; on an older CX only the timer's own two bits (nes_platform.cpp).

## Proven on hardware, or not

Nothing of NesNspire's use of this layer has run on a calculator. From gpSP's notes (DEVNOTES.md of the gpSP
tree; ps-port/notes/gpsp-devices.md): the layer's files of r18 and of r19 up to 492b4be ran on both of the owner's
calculators (USB sound adapter, wired pads on the CX II); later r19 commits ran on the CX II; 6ad8116's Dec 12
changes ran in the CX II's menus only. On the older CX (OS 4.5) no USB controller has ever worked, and no
Bluetooth device has ever connected. Bluetooth on the CX II ran in gpSP (controllers, headphones); here it only
compiles and links: dev_bt.c and the menu's page ran on the PC over made-up devices, never over the library. dev_pace.c,
dev_log.c and dev_link_stub.c are PocketSNES's and have run only in its PC and ARM models. dev_host.c,
devices_nspire.c, dev_exit_wraps.c and the platform's changes compile and are read through; the PC tests run the
frontend's side against a stand-in.
