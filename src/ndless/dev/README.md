# src/ndless/dev: gpSP's USB device layer, vendored for NesNspire

USB sound, USB controllers, Bluetooth and the USB flash drive for NesNspire are the owner's gpSP device layer (the code that ran on his calculators), not a rewrite.
The frontend sees none of it: it calls `src/ndless/nes_devices.h`, implemented here by
`devices_nspire.c` and on the PC by `tests/frontend/fake_devices.c`.

## Whose file is whose

**gpSP's, byte for byte** (gpSP 2.0, commit df5c5f9ffc1c082adbdb1a3ce445ab692e2e8f66 on branch beta3, the same as
the public fork's main; the working tree at ~/nspire/build/r19-public/gpsp; check with `cmp`. Updated from final/r19
6ad8116, from which these files differ only in comments):
nspire_os.c/.h, nspire_exit.c/.h, nspire_usbport.c/.h, nspire_usbcycle.c, nspire_arbiter.c/.h,
nspire_padstatus.c/.h, nspire_padlog.c/.h, nspire_usbquiet.c/.h, nspire_usbpad_glue.c/.h, nspire_bt_glue.c/.h,
nspire_bluetooth.h, nspire_bt_page.c, nspire_audio.h, nspire_audio_mix.h, nspire_audio_os.c,
nspire_drive.c/.h, nspire_drive_os.c (the USB flash drive: below).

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
- `dev_host.c/.h`: the clock, the keys, the files' names (in NesNspire's files folder, My Documents/zNesNspire_files,
  which the frontend makes and gives as devices_host.folder; gpSP's `gpsp_` names become `nesnspire_`), the message line, the exit marker, over `../nes_platform.h`.
- `devices_nspire.c`: nes_devices.h, calling the layer in gpSP's order (each part names gpSP's place).
- `dev_exit_wraps.c`: `--wrap=abort` and `--wrap=nspire_os_backstop_arm` (after PocketSNES's).
- `../nes_sound.c`: the NES's five channels into the ring of stereo frames the layer's mixer reads.
- `build_id.sh`: the commit and time for the layer's logs.
- `dev_bt.c`: gpSP's Bluetooth page operations (nspire_bt_page.c) handed to the NES menu as its own `nes_bt_ops`
  (`../menu/nes_menu.h`), and the two names gpSP's menu file gave the glue. The page itself is
  `../menu/nes_menu.c` bluetooth_page (gpSP's nspire_bluetooth_page as a list on the NES menu's kit).

- `dev_drive.c`: the USB flash drive for the frontend (nes_devices.h's `devices_drive_*`) over gpSP's
  nspire_drive.c: a path on the drive, the drive's state, a folder's entries, a file's stream.
- `../drive_list.c/.h`: the drive's folder as the list's rows, the paths on it, and where a drive game's battery
  save and save states lie. It is the list's, not the layer's: it calls nes_devices.h only.

## The USB flash drive

Games are read from a FAT16, FAT32 or exFAT flash drive in the OTG adapter or on a hub: gpSP's nspire_drive.c
over the owner's nspire-usbms and its FatFs (third_party/nspire-usbms), built as gpSP builds them (the top
Makefile's DRIVE_OBJS). nspire_drive_os.c is gpSP's wrapper around the library's OS layer (usbms_nspire.c): its
attach never returns an error to the OS after its match said yes, because TI's OS then offers that port nothing
more.

- The driver is started with the others (devices_nspire.c, gpSP's order: after the pad driver, before the sound)
  and stopped with them at the exit, after the pad driver's stop and inside the same time limit; also after an
  abort; nspire_drive.c's own exit handler is the backstop.
- A key read and a frame look at one word (nspire_drive_poll, nspire_drive_frame). The drive gets a command only
  from the list (a drive that came is opened; a folder is listed; a picked game's first bytes are read) and from
  the loader (the game's file, whole, into memory; then closed). A running game has no file open.
- A path on the drive starts with `usb:/` (gpSP's DRIVE_PREFIX). `../rom_source.c` routes such a path to the
  drive's stream inside its raw_* functions and nowhere else.
- A drive pulled out: in the list, the drive's line instead of its rows; in a load, the load fails with gpSP's
  words and the list comes back; in a game, the game goes on ("USB drive removed; game is in memory", once).
- Nothing is written to a drive. A drive game's battery save and save states are files beside the program on the
  calculator, named as its copy there would be (`../drive_list.h` game_files_path); the settings are in the
  program's own file as ever. gpSP's "Saves on: USB drive" (nspire_drive_saves.c, its states and backups written
  to the drive) is not brought over: it is built on gpSP's own state files. The library's writing calls are
  compiled and never called; the linker drops them.
- gpSP's nspire_drive_page.c (its drive page) is gpSP's menu and is not taken: the drive's folders are rows of
  NesNspire's own list (`../InfoNES_System_Ndless.cpp` choose_from_drive). nspire_drive_list knows only the GBA's
  file names, so dev_drive.c reads a folder with the library's own calls and the same exclusions.
- A device that is on the port before the program starts is never offered to the drivers by the OS (as with
  the pads): the drive's line then asks for it to be plugged in again.

The PC's checks: `tests/unit/drive_*_test.c` and `rom_source_test.c` (NesNspire's rules over a drive made of
memory, with nspire_drive.c the real file), `tests/drive.sh` (gpSP's own test of nspire_drive_os.c,
`tests/drive/drive_os_tests.c`, a plain copy of its tests/host/drive_os_tests.c; the whole stack on FAT16, FAT32
and exFAT images, `tests/drive/stack_test.c`; the calculator build's own objects of that stack under qemu's
ARM926 with the SDK's C library on the same images, `tests/drive/arm_test.c`; the library's own tests on the
vendored copy), `tests/frontend/run.sh` (the list on a pretend drive).

The run under qemu is there for the C library: the drive's file is a newlib fopencookie stream on the calculator
and a glibc one on the PC, and they differ. The stream refuses a place past the file's end; glibc's fseek then
says -1, newlib's says 0 and leaves the place where it was. `../rom_source.c` raw_seek therefore asks the place
back after every seek.

## Bluetooth

Controllers and headphones through a USB Bluetooth dongle: nspire_bt_glue.c and nspire_bt_page.c over
third_party/nspire-bt. It is a setting (Settings > Bluetooth, its switch), **off until switched on**: while off
nothing of it is started (no driver registered, no memory taken, nothing per frame but a test of two words).
Controllers get a player as the USB ones do (devices_nspire.c read_pads: the first in is player 1). Headphones
get the game's sound through nspire_audio.c's own path (bt_frame_end: the mixer's frames read in place, SBC
encoded in the library), with a USB adapter playing beside them or alone; the Volume setting is theirs too. The
key store (zNesNspire_files/bt/bt_keys.dat.tns) is written by the glue only from a menu's key read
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
- Saves and states on the USB drive (above), the link cable, any raising of the CPU clock.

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

The USB flash drive: nothing of NesNspire's use of it has run on a calculator. gpSP's own document
(docs/usb-drive.txt at 6ad8116) says that no drive has been read or written on a calculator yet, and that
physical enumeration, loading throughput, writing, and unplugging and the exit with a drive in still need
hardware testing. Its notes (DEVNOTES.md): until nspire-usbms 309908f the drive driver never attached on a
calculator; logs of the CX II from 2026-11-18 and 2026-11-21 show a SanDisk drive on a hub taken by the driver;
the one quit recorded with that drive attached froze (2026-11-21, gpSP e4d92fa, "r19-usb, after e4d92fa: the CX
II's quit froze"; cause not determined; the exit's trail and the bounded wait before the drive's stop, which this
tree has, came after it), and nothing read here says a later quit with a drive in was tried. On the PC, nspire_drive.c, the library and
FatFs run for real over a pretend drive (image files behind the mass storage commands); the library's OS layer
(usbms_nspire.c, with gpSP's wrapper) runs over a fake of the OS's USB calls on the PC and under qemu's ARM926.
No transfer has gone through TI's USB stack from this program.
