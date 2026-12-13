/* Exercises the real OS adapter with TI's captured call signatures and
 * statuses. Checks caller-buffer lifetime, queued status 2, byte writes,
 * descriptor form, unplug, late abort, and retired resident callbacks. */
#define USBSHIM_TEST 1
#include "usbshim.h"
#include "usbshim_usb.h"
#include "usbms_platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
struct usbshim { usbshim_fn match, attach, detach; usbshim_cb cb; int retired; };
static struct usbshim shims[16], *current;
static unsigned nshim;
usbshim_t *usbshim_register(const char *name, usbshim_fn m, usbshim_fn a, usbshim_fn d, unsigned size)
{
  CHECK(!strcmp(name, "umass") && size >= 4 && nshim < 16);
  current = &shims[nshim++];
  *current = (struct usbshim){ m, a, d, NULL, 0 };
  return current;
}
static void resident(void *x, void *p, unsigned s)
{ if (!current->retired) current->cb(x, p, s); }
usbshim_cb usbshim_callback(usbshim_t *s, usbshim_cb cb) { s->cb = cb; return resident; }
void usbshim_retire(usbshim_t *s) { s->retired = 1; }

static uint32_t self[6], dev, ifc, pin, pout;
static struct { int port, configno, ifaceno, vendor, product, release; void *dev, *iface; } args;
static uint8_t dd[18] = { 18,1,0,2,0,0,0,64,0x34,0x12,0x78,0x56 };
static uint8_t id[9] = { 9,4,2,0,2,8,6,0x50,0 };
static uint8_t ep[2][7] = { {7,5,0x81,2,64,0,0}, {7,5,2,2,64,0,0} };
struct desc { void *data; uint32_t z1, z2; };
struct xfer { void *priv, *buffer; uint32_t len, got; usbshim_cb cb; unsigned status; int pending, in, detached; };
static struct xfer *xfers[16], *active;
static unsigned next_status, transfer_return = 2, sleeps, freed, aborts, closes, setups, want_timeout = 1500;
static int delay, detach_tick, abort_late, abort_error, close_error, pipe_error, bad_abi, missing;
static int pin_open, pout_open, pin_detached, pout_detached;
static void *caller;
/* a completion the OS should never give (for a submission it refused), at a sleep tick */
static unsigned stale_tick;
static void *stale_priv;
/* (tests/run.sh links this with -Wl,--wrap=malloc) while set, a 64 KB malloc fails */
static int fail_xfer_malloc;
void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n) { return fail_xfer_malloc && n == 65536 ? NULL : __real_malloc(n); }

int usbms_os_test_ram(const void *p, unsigned size)
{
  struct { const void *p; unsigned size; } allowed[] = {
    {self,sizeof self},{&dev,sizeof dev},{&ifc,sizeof ifc},{&args,sizeof args},
    {dd,sizeof dd},{id,sizeof id},{ep[0],7},{ep[1],7}
  };
  for (unsigned i = 0; i < sizeof allowed / sizeof allowed[0]; i++)
    if (p == allowed[i].p && size <= allowed[i].size) return 1;
  return 0;
}
static void *ivars(void *p) { CHECK(p == self); return &args; }
static const uint8_t *iface_desc(void *p) { CHECK(p == &ifc); return id; }
/* TI's returns nothing: r0 is still its first argument when it comes back
 * (OS 6.4.0.74 10a07c44). A driver that reads a status from it reads the
 * interface's address. */
static unsigned iface2dev(void *p, void **d) { CHECK(p == &ifc); *d = &dev; return (unsigned)(uintptr_t)p | 4u; }
static const uint8_t *iface2ep(void *p, unsigned i) { CHECK(p == &ifc && i < 2); return i < 2 ? ep[i] : NULL; }
static const uint8_t *dev_desc(void *p) { CHECK(p == &dev); return dd; }
static unsigned open_pipe(void *p, unsigned e, unsigned flags, void **out)
{
  CHECK(p == &ifc && flags == 1 && (e == 0x81 || e == 2));
  CHECK(usbms_platform_owns_usb()); /* attach owns USB before the first pipe */
  if (pipe_error) return 5;
  if (e & 0x80) { pin_open = 1; pin_detached = 0; *out = &pin; }
  else { pout_open = 1; pout_detached = 0; *out = &pout; }
  return 0;
}
static unsigned close_pipe(void *p)
{
  CHECK(p == &pin || p == &pout);
  if (p == &pin) CHECK(!pin_detached); else CHECK(!pout_detached);
  closes++;
  /* TI's close returns nothing either: the pipe is closed, and r0 is
   * whatever its last call left (close_error: 8, as the pad driver's log
   * shows on the calculator) */
  if (p == &pin) pin_open = 0; else pout_open = 0;
  return close_error ? 8 : 0;
}
static void finish_xfer(struct xfer *x, unsigned status)
{
  CHECK(x && x->pending);
  if (!x || !x->pending) return;
  x->status = status;
  x->got = status == 0 ? x->len : status == 20 ? x->len / 2 : 0;
  if (x->in) memset(((struct desc *)x->buffer)->data, 0x67, x->got);
  x->pending = 0;
  x->cb(x, x->priv, status);
}
static void finish(unsigned status) { finish_xfer(active, status); }
static unsigned abort_pipe(void *p)
{
  CHECK(p == &pin || p == &pout);
  if (p == &pin) CHECK(!pin_detached); else CHECK(!pout_detached);
  aborts++;
  if (abort_error) return 5;
  if (active && active->pending && !abort_late) finish(19);
  return 0;
}
static void *alloc_xfer(void *d)
{
  CHECK(d == &dev);
  CHECK(!active || active->detached);
  struct xfer *x = calloc(1, sizeof *x);
  for (unsigned i = 0; i < 16; i++)
    if (!xfers[i]) { xfers[i] = x; break; }
  return active = x;
}
static unsigned free_xfer(void *xv)
{
  struct xfer *x = xv;
  CHECK(x && !x->pending && !x->detached);
  for (unsigned i = 0; i < 16; i++)
    if (xfers[i] == x) { xfers[i] = NULL; break; }
  if (x == active) active = NULL;
  free(x); freed++; return 0;
}
static void fake_detach(void)
{
  current->detach(self);
  if (pin_open) pin_detached = 1;
  if (pout_open) pout_detached = 1;
  for (unsigned i = 0; i < 16; i++)
    if (xfers[i]) xfers[i]->detached = 1;
}
static void setup_xfer(void *x, void *p, void *priv, void *buffer, uint32_t len,
                       unsigned flags, uint32_t timeout, usbshim_cb cb)
{
  CHECK(x == active && !active->pending && cb == resident && timeout == want_timeout);
  CHECK(p == &pin || p == &pout);
  struct desc *desc = buffer;
  CHECK(desc && desc->data && !desc->z1 && !desc->z2 && desc->data != caller && buffer != caller);
  CHECK(flags == (p == &pin ? 4u : 0u));
  *active = (struct xfer){ priv, buffer, len, 0, cb, 1, 0, p == &pin, 0 };
  setups++;
}
static unsigned transfer(void *x)
{
  CHECK(x == active && !active->pending);
  /* As TI's usbd_transfer (usbms_nspire.c's table): 2, queued (its callback
   * later); any other status, nothing queued and no callback ever (0 here:
   * done inside, its callback first: the synchronous flag's case, kept for
   * the tests' short transfers). */
  if (transfer_return == 2) active->pending = 1;
  else if (transfer_return == 0) { active->pending = 1; finish(next_status); }
  return transfer_return;
}
static void xfer_status(void *x, void **priv, void **buffer, uint32_t *count, uint8_t *status)
{
  CHECK(x == active && !active->pending);
  *priv = active->priv; *buffer = active->buffer; *count = active->got;
  *status = active->status; /* exactly one byte as in the captured ARM leaf */
}
static unsigned do_request(void *d, void *raw, void *data)
{
  uint8_t *r = raw;
  CHECK(d == &dev && r[4] == 2 && r[2] == 0 && r[3] == 0);
  if (r[1] == 0xfe) { CHECK(r[0] == 0xa1 && r[6] == 1 && data); *(uint8_t *)data = 3; }
  else CHECK(r[1] == 0xff && r[0] == 0x21 && !r[6] && !data);
  return 0;
}
static unsigned clear_stall(void *p) { CHECK(p == &pin || p == &pout); return 0; }
static const char *errstr(unsigned s)
{
  static const char *const names[] = { "NORMAL COMPLETION", "OPERATION NOT STARTED", "OPERATION IN PROGRESS",
    "OPERATION NOT PERMITTED", "NO SUCH ENTRY", "INPUT/OUTPUT ERROR", "DEVICE NOT CONFIGURED",
    "FAILED ALLOCATING MEMORY", "RESOURCE IS BUSY", "NO SUCH DEVICE", "INVALID ARGUMENT",
    "OPERATION NOT SUPPORTED", "OPERATION TIMED OUT", "DEVICE IS SUSPENDED", "GENERAL PURPOSE ERROR",
    "LOGICAL TEST FAILURE", "INCORRECT STATE", "PIPE IS STALLED", "INVALID PARAMETER", "OPERATION ABORTED", "SHORT TRANSFER" };
  CHECK(s < 21); return bad_abi ? "NetBSD" : s < 21 ? names[s] : "bad";
}
uintptr_t usbms_os_test_address(unsigned n)
{
  if ((int)n == missing) return 0;
#define F(nr,fn) case nr: return (uintptr_t)fn
  switch (n) {
  F(260,ivars); F(248,iface_desc); F(240,iface2dev); F(235,iface2ep); F(250,dev_desc);
  F(227,open_pipe); F(228,close_pipe); F(236,abort_pipe); F(230,alloc_xfer); F(231,free_xfer);
  F(232,setup_xfer); F(229,transfer); F(234,xfer_status); F(245,do_request); F(237,clear_stall); F(254,errstr);
  default: CHECK(0); return 0;
  }
#undef F
}
void usbms_os_test_sleep(void)
{
  sleeps++;
  if (detach_tick && sleeps == (unsigned)detach_tick) fake_detach();
  if (stale_tick && sleeps == stale_tick && active) { stale_tick = 0; active->cb(active, stale_priv, 0); }
  if (active && active->pending && delay >= 0 && sleeps >= (unsigned)delay) finish(next_status);
}
static void start(void)
{
  args.dev = (void *)1; args.iface = &ifc; args.vendor = 0x451; /* OS words intentionally disagree */
  pin_open = pout_open = pin_detached = pout_detached = 0;
  CHECK(usbms_platform_start() == 0);
  CHECK(current->match(self) == 4);
  CHECK(current->attach(self) == 0);
  CHECK(usbms_platform_attached() != 0);
  CHECK(usbms_platform_owns_usb());
  {
    /* 2026-11-17: the driver's own account of the offer (for gpSP's log) */
    usbms_platform_diag_t g;
    usbms_platform_diag(&g);
    CHECK(g.offers >= 1 && g.storage_offers >= 1 && g.matches >= 1 && g.attaches >= 1);
    CHECK(g.why == USBMS_WHY_NONE && g.step == USBMS_STEP_DONE && g.ids == 0x12345678u && g.iface == 2);
  }
  sleeps = 0; delay = 1; detach_tick = abort_late = abort_error = close_error = pipe_error = 0; next_status = 0; transfer_return = 2;
}
int main(void)
{
  bad_abi = 1; CHECK(usbms_platform_start() < 0 && !nshim); bad_abi = 0;
  missing = 235; CHECK(usbms_platform_start() < 0 && !nshim); missing = 0;
  CHECK(!usbms_platform_owns_usb());
  start();
  const msc_transport_t *t = usbms_platform_transport();
  uint8_t b[100]; uint32_t done;
  caller = b;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b && b[99] == 0x67);
  CHECK(sleeps == 1 && setups == 1);
  memset(b, 0x45, sizeof b); next_status = 20;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == 50 && b[49] == 0x67 && b[50] == 0x45);
  next_status = 0; transfer_return = 0;
  CHECK(t->bulk(NULL, 0, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
  transfer_return = 17;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_STALL && !done);
  transfer_return = 4;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && !done);
  transfer_return = 19;                  /* refused at once: final, nothing in flight, the pipe still used */
  unsigned was_sleeps = sleeps;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && !done && sleeps == was_sleeps && !active->pending);
  transfer_return = 2;
  uint8_t lun = 0;
  CHECK(t->get_max_lun(NULL, &lun) == 0 && lun == 3);
  CHECK(t->reset(NULL) == 0 && t->clear_halt(NULL, 1) == 0);
  detach_tick = sleeps + 1; delay = -1;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_GONE && !done);
  CHECK(!usbms_platform_attached() && !active);
  CHECK(!usbms_platform_owns_usb());
  usbms_platform_stop(); CHECK(current->retired);
  CHECK(!usbms_platform_owns_usb());

  start(); delay = -1; abort_late = 1;
  unsigned was_freed = freed;
  memset(b, 0x55, sizeof b);
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && !done);
  CHECK(sleeps == 150 && freed == was_freed && active && active->pending);
  CHECK(b[0] == 0x55 && b[99] == 0x55);
  unsigned was_setups = setups;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && setups == was_setups);
  struct xfer *old_x = active;
  fake_detach();
  CHECK(!usbms_platform_attached() && usbms_platform_owns_usb());
  /* Replug on another hub port works immediately before late cancel finishes. */
  CHECK(current->match(self) == 4);
  pin_detached = pout_detached = 0;
  CHECK(current->attach(self) == 0);
  CHECK(usbms_platform_attached() != 0 && active && active != old_x);
  finish_xfer(old_x, 19);          /* late cancel lands on retired slot 0 cleanly */
  CHECK(!old_x->pending && active && usbms_platform_attached());
  delay = sleeps + 1; next_status = 0;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b && b[0] == 0x67);
  fake_detach();
  CHECK(!usbms_platform_attached() && !usbms_platform_owns_usb());
  usbms_platform_stop(); CHECK(current->retired);
  CHECK(!usbms_platform_owns_usb());

  /* 2026-11-17: a write's patience. msc.c asks for 8 s around its WRITE and
   * SYNCHRONIZE CACHE commands (a flash drive may hold a write back for
   * seconds): the OS's own limit for the transfer and the wait here follow
   * it, a transfer that comes back after 3 s is taken (it was given up on at
   * 1.5 s, the pipes closed for good), and 0 puts the usual limit back; a
   * limit out of range is the usual one. */
  start();
  CHECK(t->patience != NULL);
  t->patience(NULL, 8000); want_timeout = 8000;
  delay = sleeps + 300; next_status = 0;
  memset(b, 0x11, sizeof b);
  CHECK(t->bulk(NULL, 0, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
  delay = sleeps + 300;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b && b[0] == 0x67);
  t->patience(NULL, 0); want_timeout = 1500;
  delay = sleeps + 1;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
  t->patience(NULL, 5); 
  delay = sleeps + 1;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
  t->patience(NULL, 8000); want_timeout = 8000;
  fake_detach();
  CHECK(!usbms_platform_attached() && !usbms_platform_owns_usb());
  usbms_platform_stop(); CHECK(current->retired);
  CHECK(!usbms_platform_owns_usb());
  want_timeout = 1500;             /* a new start has the usual limit again */

  /* 2026-11-17: TI's close returns a leftover word, not a status: both
   * pipes are closed and the transfer freed at detach whatever it reads
   * (it was taken for a failure: the other pipe stayed open and the slot
   * was quarantined), and the next drive attaches. */
  start(); close_error = 1;
  was_freed = freed;
  unsigned was_closes = closes;
  fake_detach();
  CHECK(closes == was_closes + 2);
  CHECK(!pin_open && !pout_open);
  CHECK(!usbms_platform_attached() && !usbms_platform_owns_usb());
  CHECK(freed == was_freed + 1);
  CHECK(current->match(self) == 4);
  close_error = 0; pin_detached = pout_detached = 0;
  CHECK(current->attach(self) == 0);
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
  fake_detach();
  CHECK(!usbms_platform_attached() && !usbms_platform_owns_usb());
  usbms_platform_stop(); CHECK(current->retired);
  CHECK(!usbms_platform_owns_usb());

  /* Six clean hub port moves (> USBMS_MEM_SLOTS) and TI's non-failing
   * attach rule after a nonzero match. */
  CHECK(usbms_platform_start() == 0);
  pipe_error = 1;
  CHECK(current->match(self) == 4);
  CHECK(current->attach(self) == 0);
  CHECK(!usbms_platform_attached() && !usbms_platform_owns_usb());
  {
    usbms_platform_diag_t g;
    usbms_platform_diag(&g);
    CHECK(g.attach_fails >= 1 && g.step == USBMS_STEP_PIPES);
    /* a device-level offer (no interface in it) and an interface that is
     * not mass storage say why they were left */
    void *was = args.iface;
    args.iface = NULL;
    CHECK(current->match(self) == 0);
    usbms_platform_diag(&g);
    CHECK(g.why == USBMS_WHY_DEVICE_LEVEL);
    args.iface = was;
    id[5] = 3;
    CHECK(current->match(self) == 0);
    usbms_platform_diag(&g);
    CHECK(g.why == USBMS_WHY_NOT_STORAGE);
    id[5] = 8;
  }
  pipe_error = 0;
  for (unsigned n = 0; n < 6; n++) {
    CHECK(current->match(self) == 4);
    CHECK(current->attach(self) == 0);
    delay = sleeps + 1; next_status = 0;
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
    fake_detach();
    CHECK(!usbms_platform_attached() && !usbms_platform_owns_usb());
  }
  usbms_platform_stop(); CHECK(current->retired && !usbms_platform_owns_usb());

  /* 2026-11-18: transfer memory. None in the OS's callbacks: taken by the
   * program (usbms_platform_mem_take, or a transfer that finds none), given
   * back when no transfer is in it, attached or not; a kept slot's (a
   * transfer the OS may still finish) stays, even past usbms_platform_stop,
   * and the next drive takes another slot's. */
  {
    size_t base = usbms_platform_mem_held();   /* (the pools kept by the tests above) */
    CHECK(usbms_platform_start() == 0);
    size_t table = usbms_platform_mem_held() - base;
    CHECK(table > 0 && table < 1024);          /* no drive: the slots' few words alone */
    CHECK(usbms_platform_mem_take() == 0 && usbms_platform_mem_held() == base + table);
    usbms_platform_stop();
    CHECK(usbms_platform_mem_held() == base);
    start();
    CHECK(usbms_platform_mem_held() == base + table);
    unsigned was_setups = setups;
    fail_xfer_malloc = 1;                      /* not enough memory: said so, nothing sent */
    CHECK(usbms_platform_mem_take() == -1 && usbms_platform_mem_held() == base + table);
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && setups == was_setups);
    CHECK(usbms_platform_attached() && usbms_platform_mem_held() == base + table);
    fail_xfer_malloc = 0;
    CHECK(usbms_platform_mem_take() == 0 && usbms_platform_mem_held() == base + table + 65536);
    CHECK(usbms_platform_mem_take() == 0 && usbms_platform_mem_held() == base + table + 65536);
    delay = sleeps + 1; next_status = 0;
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
    usbms_platform_mem_give_back();            /* attached and idle: given back, taken again */
    CHECK(usbms_platform_mem_held() == base + table);
    delay = sleeps + 1;
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
    CHECK(usbms_platform_mem_held() == base + table + 65536);
    for (unsigned n = 0; n < 6; n++) {         /* attach, use, detach: back to the slots alone */
      fake_detach();
      usbms_platform_mem_give_back();
      CHECK(!usbms_platform_owns_usb() && usbms_platform_mem_held() == base + table);
      CHECK(current->match(self) == 4 && current->attach(self) == 0);
      CHECK(usbms_platform_mem_take() == 0 && usbms_platform_mem_held() == base + table + 65536);
      delay = sleeps + 1;
      CHECK(t->bulk(NULL, 0, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
    }
    /* a transfer that can't be aborted: kept at detach, its memory with it */
    delay = -1; abort_error = 1;
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR);
    struct xfer *stuck = active;
    usbms_platform_mem_give_back();            /* (in flight: stays) */
    CHECK(usbms_platform_mem_held() == base + table + 65536);
    fake_detach();
    abort_error = 0;
    usbms_platform_mem_give_back();
    CHECK(usbms_platform_owns_usb() && usbms_platform_mem_held() == base + table + 65536);
    CHECK(current->match(self) == 4);          /* the next drive: another slot, its own memory */
    pin_detached = pout_detached = 0;
    CHECK(current->attach(self) == 0 && active != stuck);
    CHECK(usbms_platform_mem_take() == 0 && usbms_platform_mem_held() == base + table + 2 * 65536);
    delay = sleeps + 1;
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
    fake_detach();
    usbms_platform_mem_give_back();
    CHECK(usbms_platform_mem_held() == base + table + 65536);
    finish_xfer(stuck, 0);                     /* the OS finishes into the kept memory (ASan: still ours) */
    usbms_platform_mem_give_back();
    CHECK(usbms_platform_mem_held() == base + table + 65536);
    usbms_platform_stop();
    CHECK(current->retired && usbms_platform_mem_held() == base + table + 65536);
    for (unsigned i = 0; i < 16; i++)
      if (xfers[i]) { free(xfers[i]); xfers[i] = NULL; }
    active = NULL;
  }
  CHECK(!usbms_platform_owns_usb());

  /* 2026-11-18: usbd_transfer's statuses (usbms_nspire.c's table, from
   * TI's code). Anything but 2 left nothing queued: the transfer ends at
   * once (no wait), the slot is not poisoned, the next one works. A
   * completion for such a refused submission (none can come; a stray one
   * here) carries its old number: ignored, it does not end the transfer
   * after it, which ends with its own (a short one: 50 bytes, not 100).
   * 2 that completes late: waited for; one that never comes: kept with
   * its memory (ASan when it lands at last). */
  {
    static const unsigned refused[] = { 7, 5, 17, 18, 19, 4 };
    start();
    size_t held0 = usbms_platform_mem_held();
    for (unsigned k = 0; k < sizeof refused / sizeof refused[0]; k++) {
      transfer_return = refused[k];
      unsigned was_sleeps = sleeps;
      int r = t->bulk(NULL, 1, b, sizeof b, &done);
      CHECK(r == (refused[k] == 17 ? MSC_XFER_STALL : MSC_XFER_ERR) && !done && sleeps == was_sleeps);
      CHECK(!active->pending);
    }
    transfer_return = 7;                  /* a refusal, and its priv kept for the stray completion */
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && !done);
    stale_priv = active->priv;
    transfer_return = 2;
    stale_tick = sleeps + 1; delay = sleeps + 4; next_status = 20;
    memset(b, 0x11, sizeof b);
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == 50 && b[49] == 0x67 && b[50] == 0x11);
    CHECK(!stale_tick && sleeps >= (unsigned)delay);   /* (the stray one came, and was not taken for it) */
    next_status = 0;
    delay = sleeps + 3;                   /* 2, completed later: waited for */
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b && b[0] == 0x67);
    CHECK(usbms_platform_mem_held() == held0 + 65536);
    delay = -1; abort_late = 1;           /* 2 that does not complete in time, nor at its abort */
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR && !done && active->pending);
    struct xfer *late = active;
    usbms_platform_mem_give_back();
    CHECK(usbms_platform_mem_held() == held0 + 65536);   /* in flight: not given back */
    fake_detach();
    usbms_platform_mem_give_back();
    CHECK(usbms_platform_mem_held() == held0 + 65536 && usbms_platform_owns_usb());
    finish_xfer(late, 0);                 /* it lands in memory that is still ours */
    usbms_platform_mem_give_back();
    CHECK(usbms_platform_mem_held() == held0 + 65536);   /* the slot is kept: so is its memory */
    abort_late = 0;
    CHECK(current->match(self) == 4);     /* the next drive takes another slot */
    pin_detached = pout_detached = 0;
    CHECK(current->attach(self) == 0);
    delay = sleeps + 1;
    CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_OK && done == sizeof b);
    fake_detach();
    usbms_platform_stop();
    CHECK(current->retired && !usbms_platform_owns_usb());
    for (unsigned i = 0; i < 16; i++)
      if (xfers[i]) { free(xfers[i]); xfers[i] = NULL; }
    active = NULL;
  }

  /* Retained DMA while still attached / at stop keeps owns_usb claimed and
   * survives late callbacks landing in the retired stub. */
  start(); delay = -1; abort_late = 1;
  memset(b, 0x55, sizeof b);
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR);
  usbms_platform_stop();
  CHECK(current->retired && active && active->pending);
  CHECK(usbms_platform_owns_usb()); /* retained DMA is still an ownership claim */
  finish(0);
  CHECK(b[0] == 0x55 && b[99] == 0x55);
  active = NULL;

  start(); delay = -1; abort_error = 1;
  was_freed = freed;
  was_closes = closes;
  CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR);
  fake_detach();
  CHECK(!usbms_platform_attached() && usbms_platform_owns_usb());
  CHECK(closes == was_closes);     /* never closed with busy xfer or after detach */
  usbms_platform_stop();
  CHECK(current->retired && active && active->pending && freed == was_freed);
  CHECK(closes == was_closes);
  finish(19);
  for (unsigned i = 0; i < 16; i++)
    if (xfers[i]) { free(xfers[i]); xfers[i] = NULL; }
  abort_error = 0;
  active = NULL;

  /* 2026-11-18: kept pools are bounded: a start with USBMS_KEPT_MAX (8) of
   * them refuses, and says how many and how much (diag). */
  {
    usbms_platform_diag_t g;
    int refused = 0;
    for (unsigned n = 0; n < 12 && !refused; n++) {
      if (usbms_platform_start() != 0) { refused = 1; break; }
      pin_open = pout_open = pin_detached = pout_detached = 0;
      CHECK(current->match(self) == 4 && current->attach(self) == 0);
      sleeps = 0; delay = -1; abort_late = 1;
      CHECK(t->bulk(NULL, 1, b, sizeof b, &done) == MSC_XFER_ERR);
      usbms_platform_stop();             /* busy at stop: its pool is kept */
      for (unsigned i = 0; i < 16; i++)
        if (xfers[i]) { xfers[i]->pending = 0; free(xfers[i]); xfers[i] = NULL; }
      active = NULL; abort_late = 0;
    }
    usbms_platform_diag(&g);
    CHECK(refused && g.kept == 8 && g.kept_bytes >= 8 * 65536 && usbms_platform_start() != 0);
    CHECK(usbms_platform_mem_held() == g.kept_bytes);
  }
  printf("usbms OS: %d checks, %d failed\n", checks, failed);
  return failed != 0;
}
