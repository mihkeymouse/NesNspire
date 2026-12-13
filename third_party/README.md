# third_party: the owner's USB libraries and BTstack, vendored (plain copies, never edited here)

| Folder | Donor (read-only reference tree on the owner's machine) | Commit | Files taken |
|---|---|---|---|
| nspire-usbaudio | ~/nspire/build/speed18/nspire-usbaudio-gpsp (branch ua18; gpSP r19's `../nspire-usbaudio-gpsp`) | c6d48ed | src/pcm.c, pcm.h, uac.c, uac.h, ua_os.c, ua_os.h; NOTES.txt |
| nspire-usbshim | ~/nspire/build/r17/nspire-usbshim (branch r19-nohalt; gpSP r19's `../nspire-usbshim`) | c0d84a4 | usbshim.c, usbshim.h, usbshim_awake.h, usbshim_explore.h, usbshim_halt.h, usbshim_hub.h, usbshim_usb.h, usbshim_xfer.h |
| nspire-usbpad | ~/nspire/build/r19-usb/nspire-usbpad-pad (branch r19-nohalt; gpSP r19's `../nspire-usbpad-pad`) | c47bc8c | Makefile, usbpad.h, nspire_usbpad.h, src/ (all of it) |
| nspire-bt | ~/nspire/build/r19-bt/nspire-bt (branch final/r19-bt; gpSP r19's `../nspire-bt`) | 2d8a1f3 | Makefile, profiles.mk, config/, include/, port/, profiles/, transport/ (not its demo, PC harness, tests, tools, docs) |
| nspire-usbms | ~/nspire/build/r17/nspire-usbms (branch ms17; gpSP r19's `../nspire-usbms`) | e92d35b | all of it but .gitignore: msc.c/.h, usbms.c/.h, usbms_nspire.c, usbms_platform.h; fatfs/ (ChaN's FatFs R0.16 with the owner's marked changes in ff.c, its ffconf.h, LICENSE.txt); tests/ (its PC tests); Makefile.nspire and calc/usbms_demo.c (its hardware demo, which its tests build) |
| btstack | ~/nspire/build/r17/btstack (BlueKitchen BTstack v1.8.3; nspire-bt's `../btstack`) | 51e11ce | the 218 files nspire-bt's library build reads (by its compiler's dependency lists): of src/, src/ble, src/classic, src/le-audio, platform/embedded, chipset/realtek, 3rd-party/bluedroid, micro-ecc, yxml; LICENSE and the two third parties' licence files |

These are the working trees gpSP final/r19 6ad8116 builds against (its Makefile's USB_AUDIO_DIR, USBSHIM,
USBPAD_DIR and USBMS_DIR, through the symlinks in ~/nspire/build/r19), copied file by file (`cp -p`); the trees had no file newer
than their HEAD commit. The pad library built here (`make -C third_party/nspire-usbpad build/nspire/libusbpad.a
SHIM=../nspire-usbshim`) comes out byte for byte the usbpad_all.o of the donor's own build.

The two Bluetooth commits are the ones the owner's notes name for those trees (this copy was made without git:
the trees' files as they stood). The library built here from these copies
(`make -C third_party/nspire-bt lib NBT_NO_AVRCP=1 BTSTACK=../btstack USBSHIM=../nspire-usbshim
USBPAD_DIR=../nspire-usbpad`) comes out byte for byte the donor tree's own
build/nspire/libnspirebt-noavrcp.a (1,135,578 bytes).

How they are built (the top Makefile):
- nspire-bt by its own Makefile into third_party/nspire-bt/build (ignored by git): libnspirebt-noavrcp.a, LE
  controllers in, AVRCP out (gpSP's BT_LE=full BT_AVRCP=0). It holds no usbshim: the program's one copy is the pad
  library's.
- nspire-usbpad by its own Makefile into third_party/nspire-usbpad/build (ignored by git), with this tree's
  nspire-usbshim compiled into it: the one usbshim.c of the link. The program links a copy of its one object,
  usbpad_all.o, whose `nspire_usbpad_active` is renamed `usbpad_lib_active` (objcopy), as gpSP does: the glue
  (src/ndless/dev/nspire_usbpad_glue.c) has the name.
- nspire-usbaudio: pcm.c (-O3), uac.c (-Os) and ua_os.c through gpSP's wrapper src/ndless/dev/nspire_audio_os.c (it
  #includes ua_os.c and leaves the PlayStation pads' audio interfaces to the pad driver), with
  -DUA_NX=4 -DUA_NF=14 -DUA_START_ONE -DRING_FRAMES=16384 on every object that sees pcm.h, as gpSP builds them.

- nspire-usbms (the USB flash drive): msc.c, usbms.c, fatfs/ff.c and fatfs/ffunicode.c for size, and usbms_nspire.c
  through gpSP's wrapper src/ndless/dev/nspire_drive_os.c, as gpSP's Makefile builds them (DRIVE_OBJS). The
  program only reads a drive; the library's writing calls are compiled and never called. Its own tests run on a
  copy of this folder, as they are: `tests/drive.sh` (they need `../nspire-usbshim`, which is this tree's, and its
  tests/newlib_shim.c, which is this tree's tests/newlib_shim.c).

Licence of FatFs (third_party/nspire-usbms/fatfs/LICENSE.txt, and the head of ff.c): ChaN's, one clause:
redistributions of the source keep its copyright notice, condition and disclaimer; a binary needs nothing.

Licence of BTstack (third_party/btstack/LICENSE): BlueKitchen's, BSD-like with a fourth clause: "Any
redistribution, use, or modification is done solely for personal benefit and not for any commercial purpose or for
monetary gain." A NesNspire.tns built from this tree contains BTstack: it may be passed on only without charge and
with that notice (its conditions 1 and 2); anything commercial needs BlueKitchen's licence. Inside BTstack:
bluedroid's SBC codec (Apache 2.0, in the files' heads), micro-ecc (BSD 2-clause, LICENSE.txt), yxml (MIT, COPYING).
Realtek dongles need their firmware files on the calculator (nesnspire_files/bt/, the names the Bluetooth log
asks for); none is in this tree.

Licence of the owner's libraries: the donor trees carry no licence file. The owner's gpSP notes (ps-port/notes/gpsp-r19-sync.md) say the
libraries were published as github jadenmcdaniels/nspire-bt, -usbpad, -usbms, -usbshim, -usbaudio under the
Unlicense. They are the owner's own code.

What is proven on hardware and what is not: src/ndless/dev/README.md.
