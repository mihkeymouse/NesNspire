/* Two calls wrapped on the way out (the Makefile links with --wrap=nspire_os_backstop_arm and --wrap=abort), after
 * PocketSNES's frontend/dev/dev_exit_wraps.c (f166d34: its DEVNOTES "Devices (from gpSP)", second review B1-B3,
 * third review B2, review-t4 B-3). The vendored files stay gpSP's; what NesNspire needs differently is here.
 *
 * nspire_os_backstop_arm (nspire_os.c, from nspire_exit_usb_begin) times the SP805 watchdog against nspire_ticks in
 * two spins. gpSP always had a timer; NesNspire runs on without one (nes_platform.cpp: the ticks then move only
 * by waiting) and there the spin would never end: without a running timer the backstop isn't armed (nothing is
 * written to the watchdog); the shutdowns' own bounds remain. No driver is registered in that case anyway.
 *
 * Ndless's abort() shows the OS's crash box and leaves with _exit: no atexit handler runs, so the exit's hand-back
 * never would: the OS's keypad line stays off (the box can't be dismissed), the timer stays NesNspire's, and the
 * drivers' callbacks stay registered in a program that is unloaded. Here, in the exit's order: the drivers
 * stopped within the exit's budget (devices_abort), the screen back (the frontend's), the timer, then the keypad,
 * the cursor and line 16 (nspire_os_hand_back), then Ndless's abort. */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"
#include "nspire.h"
#include "nspire_os.h"
#include "nspire_exit.h"
#include "dev_host.h"

uint32_t __real_nspire_os_backstop_arm(uint32_t ms);
static char backstop_step[48];

uint32_t __wrap_nspire_os_backstop_arm(uint32_t ms)
{
  uint32_t rate = 0;

  if (!nspire_timer_runs())
    snprintf(backstop_step, sizeof(backstop_step), "watchdog backstop not armed (no timer)");
  else
  {
    rate = __real_nspire_os_backstop_arm(ms);
    if (rate)
      snprintf(backstop_step, sizeof(backstop_step), "watchdog backstop armed at %lu counts/ms", (unsigned long)rate);
    else
      snprintf(backstop_step, sizeof(backstop_step), "watchdog backstop not armed (it doesn't count)");
  }
  nspire_exit_step(backstop_step);
  return rate;
}

void __real_abort(void) __attribute__((noreturn));

void __wrap_abort(void)
{
  static int handed;

  if (!handed)
  {
    handed = 1;
    devices_abort();
    if (dev_host && dev_host->screen_back)
      dev_host->screen_back();
    nspire_timer_hand_back();
    nspire_os_hand_back();
  }
  __real_abort();
}
