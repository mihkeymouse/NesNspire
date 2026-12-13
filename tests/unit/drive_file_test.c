// unit-sources: src/ndless/dev/dev_drive.c src/ndless/dev/nspire_drive.c tests/unit/fake_usbms.c
// unit-flags: -DNSPIRE_HOST -Isrc/ndless -Isrc/ndless/dev -Ithird_party/nspire-usbms
/* The USB flash drive as the frontend has it (nes_devices.h's devices_drive_* in src/ndless/dev/dev_drive.c, over
 * gpSP's nspire_drive.c and a drive made of memory: fake_usbms.h): its states from plug to pull, what asks the
 * drive something and what never does, a file's stream, and a game whose drive is pulled out. The calls
 * devices_nspire.c makes at gpSP's places (nspire_drive_start, _poll at a key read, _frame at a frame, _stop at
 * the exit) are made here as it makes them. */
#include "unit.h"
#include <errno.h>
#include <stdlib.h>
#include "fake_usbms.h"
#include "nes_devices.h"
#include "nspire_drive.h"

static unsigned char game[5000];

int main(void) {
  for (int i = 0; i < (int)sizeof game; ++i)
    game[i] = (unsigned char)(i * 7 + (i >> 8));
  fake_drive_empty();
  fake_drive_file("/NES/Zelda.nes", game, sizeof game);
  fake_drive_file("/empty.nes", "", 0);
  fake_drive_big_file("/huge.bin", 0x80000000ull);         /* 2 GB: one byte more than a long holds here */
  fake_drive_big_file("/almost.bin", 0x7FFFFFFFull);

  /* ---- before the driver starts, and after its stop: off, and every call answers without a drive ---- */
  nspire_drive_stop();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OFF);
  CHECK(devices_drive_fopen("usb:/NES/Zelda.nes") == NULL);
  CHECK_EQ(devices_drive_look(), 0);
  devices_drive_retry();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OFF);
  CHECK(devices_drive_load_error() == NULL);

  /* ---- the states: none, a drive the OS attached, opened, pulled out ---- */
  fake_drive_start();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);
  {
    unsigned e0 = devices_drive_epoch();
    unsigned long asked = fake_drive_asked();
    /* a key read and a frame notice the plug and ask the drive nothing */
    nspire_drive_poll();
    nspire_drive_frame();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);
    CHECK_EQ(devices_drive_epoch(), e0);
    fake_drive_in();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);   /* (not before a key read looks) */
    nspire_drive_poll();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OPENING);
    CHECK(devices_drive_epoch() != e0);
    for (int i = 0; i < 100; ++i) {
      nspire_drive_poll();
      nspire_drive_frame();
    }
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OPENING);
    CHECK_EQ(fake_drive_asked(), asked);
    CHECK_EQ(fake_messages(), 0);
    /* the list's look opens it: once */
    unsigned e1 = devices_drive_epoch();
    CHECK_EQ(devices_drive_look(), 1);
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    CHECK(devices_drive_epoch() != e1);
    CHECK_EQ(fake_drive_asked(), asked + 1);
    unsigned e2 = devices_drive_epoch();
    for (int i = 0; i < 100; ++i)
      CHECK_EQ(devices_drive_look(), 0);
    CHECK_EQ(devices_drive_epoch(), e2);
    CHECK_EQ(fake_drive_asked(), asked + 1);               /* no command a pass once it is opened */
    CHECK(fake_os_sleeps() > 0);                           /* the OS gets its time from the list's look */
    /* pulled out: the next key read says so, the epoch moves */
    fake_drive_out();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    nspire_drive_poll();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);
    CHECK(devices_drive_epoch() != e2);
    CHECK_EQ(fake_messages(), 0);                          /* (no game of the drive's runs: nothing to say) */
  }

  /* ---- a drive that cannot be opened, and enter's second try ---- */
  fake_drive_start();
  fake_faults.no_open = 1;
  fake_drive_in();
  nspire_drive_poll();
  devices_drive_look();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_ERROR);
  CHECK(devices_drive_fopen("usb:/NES/Zelda.nes") == NULL);
  {
    unsigned long asked = fake_drive_asked();
    for (int i = 0; i < 20; ++i)
      devices_drive_look();                                /* not tried again by itself */
    CHECK_EQ(fake_drive_asked(), asked);
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_ERROR);
    devices_drive_retry();                                 /* still without its card */
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OPENING);
    devices_drive_look();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_ERROR);
    fake_faults.no_open = 0;                               /* the card is in */
    unsigned e = devices_drive_epoch();
    devices_drive_retry();
    devices_drive_look();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    CHECK(devices_drive_epoch() != e);
    devices_drive_retry();                                 /* nothing to try again on a drive that is opened */
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
  }
  /* not enough memory to open it: an error for the frontend, said by the drive's line */
  fake_drive_start();
  fake_faults.no_memory = 1;
  fake_drive_in();
  nspire_drive_poll();
  devices_drive_look();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_ERROR);
  CHECK_EQ(nspire_drive_state(), DRIVE_NOMEM);
  CHECK_STR(nspire_drive_summary(), "Not enough memory for the USB drive");
  fake_faults.no_memory = 0;
  devices_drive_retry();
  devices_drive_look();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);

  /* ---- a file's stream ---- */
  {
    unsigned char buf[6000];
    FILE *f = devices_drive_fopen("usb:/NES/Zelda.nes");
    CHECK(f != NULL);
    if (f) {
      CHECK_EQ(fake_drive_files_open(), 1);
      CHECK_EQ(fseek(f, 0, SEEK_END), 0);
      CHECK_EQ(ftell(f), 5000);
      CHECK_EQ(fseek(f, 0, SEEK_SET), 0);
      CHECK_EQ(fread(buf, 1, 16, f), 16);
      CHECK(memcmp(buf, game, 16) == 0);
      CHECK_EQ(ftell(f), 16);
      CHECK_EQ(fseek(f, 4000, SEEK_SET), 0);
      CHECK_EQ(fread(buf, 1, 6000, f), 1000);             /* to the file's end, and no further */
      CHECK(memcmp(buf, game + 4000, 1000) == 0);
      CHECK(feof(f) && !ferror(f));
      CHECK_EQ(fseek(f, -100, SEEK_END), 0);
      CHECK_EQ(fread(buf, 1, 100, f), 100);
      CHECK(memcmp(buf, game + 4900, 100) == 0);
      CHECK_EQ(fseek(f, 100, SEEK_SET), 0);
      CHECK_EQ(fseek(f, 50, SEEK_CUR), 0);
      CHECK_EQ(fread(buf, 1, 1, f), 1);
      CHECK_EQ(buf[0], game[150]);
      CHECK(fseek(f, 5001, SEEK_SET) != 0);               /* past the end, before the start: refused */
      CHECK(fseek(f, -1, SEEK_SET) != 0);
      CHECK(fseek(f, 1, SEEK_END) != 0);
      CHECK(fputc('x', f) == EOF);                        /* read only */
      clearerr(f);
      CHECK_EQ(fseek(f, 0, SEEK_SET), 0);
      CHECK_EQ(fread(buf, 1, 5000, f), 5000);
      CHECK(memcmp(buf, game, 5000) == 0);
      fclose(f);
      CHECK_EQ(fake_drive_files_open(), 0);
    }
    /* what is not there, what is not a file, what is not on the drive */
    CHECK(devices_drive_fopen("usb:/NES/Nothing.nes") == NULL);
    CHECK(devices_drive_fopen("usb:/NES") == NULL);
    CHECK(devices_drive_fopen("usb:/") == NULL);
    CHECK(devices_drive_fopen("/documents/ndless/Zelda.nes.tns") == NULL);
    CHECK(devices_drive_fopen("usb:NES/Zelda.nes") == NULL);
    CHECK(devices_drive_fopen(NULL) == NULL);
    /* an empty file opens and has nothing */
    f = devices_drive_fopen("usb:/empty.nes");
    CHECK(f != NULL);
    if (f) {
      CHECK_EQ(fread(buf, 1, 16, f), 0);
      fclose(f);
    }
    /* a file longer than the stream's offsets can say (2 GB) is refused; one byte less is not */
    CHECK(devices_drive_fopen("usb:/huge.bin") == NULL);
    f = devices_drive_fopen("usb:/almost.bin");
    CHECK(f != NULL);
    if (f)
      fclose(f);
    CHECK_EQ(fake_drive_files_open(), 0);
    /* gpSP's stream takes no mode that writes */
    CHECK(nspire_drive_fopen("usb:/NES/Zelda.nes", "wb") == NULL);
    CHECK(nspire_drive_fopen("usb:/NES/Zelda.nes", "r+") == NULL);
    CHECK(nspire_drive_fopen("usb:/NES/Zelda.nes", "ab") == NULL);
    CHECK(nspire_drive_fopen("usb:/NES/New.nes", "wb") == NULL);
  }

  /* ---- the drive pulled out under an open file: the read fails, at once, and the stream says so ---- */
  {
    unsigned char buf[5000];
    FILE *f = devices_drive_fopen("usb:/NES/Zelda.nes");
    CHECK(f != NULL);
    if (f) {
      CHECK_EQ(fread(buf, 1, 1000, f), 1000);
      fake_drive_out();
      CHECK_EQ(fread(buf, 1, 1000, f), 0);
      CHECK(ferror(f));
      /* plugged in again: the old stream is of the drive that went, and stays dead */
      fake_drive_in();
      nspire_drive_poll();
      devices_drive_look();
      CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
      clearerr(f);
      CHECK_EQ(fread(buf, 1, 1000, f), 0);
      fclose(f);
      CHECK_EQ(fake_drive_files_open(), 0);
      /* a new one reads */
      f = devices_drive_fopen("usb:/NES/Zelda.nes");
      CHECK(f != NULL);
      if (f) {
        CHECK_EQ(fread(buf, 1, 5000, f), 5000);
        fclose(f);
      }
    }
  }

  /* ---- a file opened on a drive the OS attached and nothing opened yet: the open opens the drive ---- */
  fake_drive_start();
  fake_drive_in();
  {
    FILE *f = devices_drive_fopen("usb:/NES/Zelda.nes");   /* (not even a key read since the plug) */
    CHECK(f != NULL);
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    if (f)
      fclose(f);
    /* on a hub whose devices may be dead the drive is not opened */
    fake_drive_out();
    nspire_drive_poll();
    fake_drive_in();
    fake_faults.doubtful = 1;
    unsigned long asked = fake_drive_asked();
    nspire_drive_poll();
    CHECK_EQ(devices_drive_look(), 0);
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OPENING);
    CHECK_EQ(fake_drive_asked(), asked);
    fake_faults.doubtful = 0;
    CHECK_EQ(devices_drive_look(), 1);
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
  }

  /* ---- a game of the drive's whose drive is pulled out while it runs: said once, by a frame ---- */
  {
    unsigned long asked;
    int said = fake_messages();
    devices_drive_game_begin("usb:/NES/Zelda.nes");
    FILE *f = devices_drive_fopen("usb:/NES/Zelda.nes");
    CHECK(f != NULL);
    if (f)
      fclose(f);
    devices_drive_game_end(1);
    asked = fake_drive_asked();
    for (int i = 0; i < 200; ++i) {                        /* the game's frames: a key read and a frame each */
      nspire_drive_poll();
      nspire_drive_frame();
    }
    CHECK_EQ(fake_drive_asked(), asked);                   /* nothing is asked of the drive in a game */
    CHECK_EQ(fake_messages(), said);
    fake_drive_out();
    nspire_drive_poll();
    CHECK_EQ(fake_messages(), said);                       /* (the frame says it, not the key read) */
    nspire_drive_frame();
    CHECK_EQ(fake_messages(), said + 1);
    CHECK_STR(fake_last_message(), "USB drive removed; game is in memory");
    for (int i = 0; i < 200; ++i) {
      nspire_drive_poll();
      nspire_drive_frame();
    }
    CHECK_EQ(fake_messages(), said + 1);                   /* once */
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);
    /* plugged in again and pulled out again in the same game: said again */
    fake_drive_in();
    nspire_drive_poll();
    nspire_drive_frame();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OPENING);  /* (a game's frames do not open it) */
    CHECK_EQ(fake_drive_asked(), asked);
    fake_drive_out();
    nspire_drive_poll();
    nspire_drive_frame();
    CHECK_EQ(fake_messages(), said + 2);

    /* a game of the calculator's: a drive that goes is nobody's loss */
    fake_drive_in();
    nspire_drive_poll();
    devices_drive_look();
    said = fake_messages();
    devices_drive_game_begin("/documents/ndless/Mario.nes.tns");
    devices_drive_game_end(1);
    fake_drive_out();
    nspire_drive_poll();
    nspire_drive_frame();
    CHECK_EQ(fake_messages(), said);

    /* a load of a drive's game that failed with the drive gone: the drive's reason; with the drive in, or for a
     * calculator's game: none of the drive's */
    fake_drive_in();
    nspire_drive_poll();
    devices_drive_look();
    devices_drive_game_begin("usb:/NES/Zelda.nes");
    fake_drive_out();
    nspire_drive_poll();
    devices_drive_game_end(0);
    CHECK(devices_drive_load_error() != NULL);
    CHECK(devices_drive_load_error() && strstr(devices_drive_load_error(), "removed while the game was loading"));
    nspire_drive_frame();
    CHECK_EQ(fake_messages(), said);                       /* (a game that never loaded: no "is in memory") */
    fake_drive_in();
    nspire_drive_poll();
    devices_drive_look();
    devices_drive_game_begin("usb:/NES/Nothing.nes");
    devices_drive_game_end(0);
    CHECK(devices_drive_load_error() == NULL);
    devices_drive_game_begin("/documents/ndless/Mario.nes.tns");
    fake_drive_out();
    nspire_drive_poll();
    devices_drive_game_end(0);
    CHECK(devices_drive_load_error() == NULL);
  }

  /* ---- the exit's stop, with a drive in: off, and again is nothing ---- */
  fake_drive_in();
  nspire_drive_poll();
  devices_drive_look();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
  CHECK_EQ(nspire_drive_stop_quiet(), -2);                 /* (the quick stop is for a port nothing was ever on) */
  CHECK_EQ(nspire_drive_stop_within(1000), 0);
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OFF);
  CHECK_EQ(nspire_drive_stop_within(1000), 0);
  CHECK(devices_drive_fopen("usb:/NES/Zelda.nes") == NULL);
  fake_drive_start();
  CHECK_EQ(nspire_drive_stop_quiet(), 0);                  /* no drive ever in: stopped without the waits */
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OFF);

  CHECK_EQ(fake_drive_writes(), 0);                        /* nothing here ever calls a writing call */
  CHECK_EQ(fake_drive_files_open(), 0);
  fake_drive_empty();
  return unit_done();
}
