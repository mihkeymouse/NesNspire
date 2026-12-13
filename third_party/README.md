# third_party: the owner's USB libraries, vendored (plain copies, never edited here)

| Folder | Donor (read-only reference tree on the owner's machine) | Commit | Files taken |
|---|---|---|---|
| nspire-usbaudio | ~/nspire/build/speed18/nspire-usbaudio-gpsp (branch ua18; gpSP r19's `../nspire-usbaudio-gpsp`) | c6d48ed | src/pcm.c, pcm.h, uac.c, uac.h, ua_os.c, ua_os.h; NOTES.txt |
| nspire-usbshim | ~/nspire/build/r17/nspire-usbshim (branch r19-nohalt; gpSP r19's `../nspire-usbshim`) | c0d84a4 | usbshim.c, usbshim.h, usbshim_awake.h, usbshim_explore.h, usbshim_halt.h, usbshim_hub.h, usbshim_usb.h, usbshim_xfer.h |
| nspire-usbpad | ~/nspire/build/r19-usb/nspire-usbpad-pad (branch r19-nohalt; gpSP r19's `../nspire-usbpad-pad`) | c47bc8c | Makefile, usbpad.h, nspire_usbpad.h, src/ (all of it) |

These are the working trees gpSP final/r19 6ad8116 builds against (its Makefile's USB_AUDIO_DIR, USBSHIM and
USBPAD_DIR, through the symlinks in ~/nspire/build/r19), copied file by file (`cp -p`); the trees had no file newer
than their HEAD commit. The pad library built here (`make -C third_party/nspire-usbpad build/nspire/libusbpad.a
SHIM=../nspire-usbshim`) comes out byte for byte the usbpad_all.o of the donor's own build.

How they are built (the top Makefile):
- nspire-usbpad by its own Makefile into third_party/nspire-usbpad/build (ignored by git), with this tree's
  nspire-usbshim compiled into it: the one usbshim.c of the link. The program links a copy of its one object,
  usbpad_all.o, whose `nspire_usbpad_active` is renamed `usbpad_lib_active` (objcopy), as gpSP does: the glue
  (src/ndless/dev/nspire_usbpad_glue.c) has the name.
- nspire-usbaudio: pcm.c (-O3), uac.c (-Os) and ua_os.c through gpSP's wrapper src/ndless/dev/nspire_audio_os.c (it
  #includes ua_os.c and leaves the PlayStation pads' audio interfaces to the pad driver), with
  -DUA_NX=4 -DUA_NF=14 -DUA_START_ONE -DRING_FRAMES=16384 on every object that sees pcm.h, as gpSP builds them.

Licence: the donor trees carry no licence file. The owner's gpSP notes (ps-port/notes/gpsp-r19-sync.md) say the
libraries were published as github jadenmcdaniels/nspire-bt, -usbpad, -usbms, -usbshim, -usbaudio under the
Unlicense. They are the owner's own code.

What is proven on hardware and what is not: src/ndless/dev/README.md.
