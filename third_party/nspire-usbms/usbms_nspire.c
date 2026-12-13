/* TI USB bulk transfers: resolved OS calls, resident callbacks, private
 * DMA buffers. Ndless's NetBSD status enum and raw-buffer declaration do
 * not match the calculator. The full captured status table is checked
 * before registration. Control requests still use plain pointers. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "usbms_platform.h"
#ifdef USBMS_OS_TEST
#define USBSHIM_TEST 1
#else
#include <os.h>
#endif
#include "usbshim.h"
#include "usbshim_usb.h"
/* 2026-11-16: TI's stale "being aborted" mark on transfer blocks (an
 * nspire-usbshim with usbshim_xfer.h; without it nothing is cleaned). */
#if defined(__has_include)
#if __has_include("usbshim_xfer.h")
#include "usbshim_xfer.h"
#define HAVE_XFER_MARK 1
#endif
#endif

#define ST(x) ((unsigned)(x) & 255u)
#define BARRIER() __asm__ volatile("" ::: "memory")
#define XFER_BYTES 65536u
#define TIMEOUT_MS 1500u
typedef void *handle;
struct attach_arg {
  int port, configno, ifaceno, vendor, product, release;
  handle device, iface;
};
struct ti_buffer { void *data; uint32_t zero1, zero2; };
enum { M_FREE = 0, M_USED, M_KEPT };
#define USBMS_MEM_SLOTS 4
#define USBMS_KEPT_MAX  8

/* 2026-11-18: a slot's XFER_BYTES of transfer memory (data) is taken by the
 * program's own task when a drive's first transfer needs it
 * (usbms_platform_mem_take, or t_bulk), never in the OS's callbacks, and
 * given back (usbms_platform_mem_give_back) once no transfer is in it: not
 * while one is in flight (busy, in_cb) and never from a KEPT slot, whose
 * transfer the OS may still finish into it. The slots themselves (a few
 * words each, the descriptor the OS is handed) are taken at start. */
struct transfer_memory {
  uint8_t *data;
  struct ti_buffer descriptor;
  handle xfer, in, out;
  volatile uint8_t mstate;
  volatile uint8_t busy, completed, closing, poisoned, detached;
  volatile uint8_t in_aborted, out_aborted, close_failed, in_cb;
  volatile uint8_t seq;       /* the submission's number, mod XFER_SEQ */
  uint8_t token[8];           /* priv for submission n is &token[n] (never read or written) */
  volatile unsigned status;
};
/* 2026-11-18: each submission hands the OS priv = &token[its number]; a
 * completion whose priv is not the slot's current token belongs to an
 * earlier submission and is ignored: it never ends the next transfer. (Not
 * the pointer's low bits: malloc's alignment is not known to be 8 on every
 * OS and C library this runs on.) */
#define XFER_SEQ 8u
static void *seq_priv(struct transfer_memory *m) { return &m->token[m->seq]; }


#define FUNCTIONS(X) \
 X(ivars,260) X(iface_desc,248) X(iface2dev,240) X(iface2ep,235) \
 X(dev_desc,250) X(open_pipe,227) X(close_pipe,228) X(abort_pipe,236) \
 X(alloc_xfer,230) X(free_xfer,231) X(setup_xfer,232) X(transfer,229) \
 X(xfer_status,234) X(do_request,245) X(clear_stall,237) X(errstr,254)
static struct {
  void *(*ivars)(device_t self);
  const uint8_t *(*iface_desc)(handle iface);
  unsigned (*iface2dev)(handle iface, handle *dev);
  const uint8_t *(*iface2ep)(handle iface, unsigned index);
  const uint8_t *(*dev_desc)(handle dev);
  unsigned (*open_pipe)(handle iface, unsigned ep, unsigned flags, handle *pipe);
  unsigned (*close_pipe)(handle pipe);
  unsigned (*abort_pipe)(handle pipe);
  handle (*alloc_xfer)(handle dev);
  unsigned (*free_xfer)(handle xfer);
  void (*setup_xfer)(handle xfer, handle pipe, void *priv, void *buffer,
                     uint32_t len, unsigned flags, uint32_t timeout, usbshim_cb cb);
  unsigned (*transfer)(handle xfer);
  void (*xfer_status)(handle xfer, void **priv, void **buffer, uint32_t *count, uint8_t *status);
  unsigned (*do_request)(handle dev, void *req, void *data);
  unsigned (*clear_stall)(handle pipe);
  const char *(*errstr)(unsigned status);
} api;

static struct transfer_memory *mem_pool;
static struct transfer_memory *volatile mem;
/* Pools usbms_platform_stop could not free (a slot KEPT or a transfer still
 * in flight: the OS may write them). At most USBMS_KEPT_MAX: a start with
 * that many refuses (usbms_platform_start -1, diag kept), so none is ever
 * lost track of, and their bytes stay bounded. */
static struct transfer_memory *volatile kept_pools[USBMS_KEPT_MAX];
static unsigned kept_n;
static size_t kept_bytes;           /* what kept_pools hold: their slots and the transfer memory kept in them */
static usbshim_t *shim;
static usbshim_cb completion;
static volatile handle device;
static volatile device_t attached_self, matched_self;
static volatile uint32_t generation;
static uint32_t counter;
static volatile unsigned callbacks;
static volatile uint8_t stopping;
static uint8_t endpoint_in, endpoint_out, interface_number;
static unsigned marks_cleaned;      /* attaches that found stale marks in the OS's pool (usbshim_xfer.h) */
/* 2026-11-17: how long a transfer may take. TIMEOUT_MS, except while msc.c
 * writes (t_patience): a flash drive may hold a WRITE's data or its status
 * back for seconds, and a transfer given up on here closes the pipes for
 * good (poisoned: the drive is gone until it is plugged in again). */
static unsigned limit_ms = TIMEOUT_MS;
int nspire_os_sleep(void) __attribute__((weak));
#ifdef USBMS_OS_TEST
extern uintptr_t usbms_os_test_address(unsigned number);
extern int usbms_os_test_ram(const void *, unsigned);
extern void usbms_os_test_sleep(void);
#endif

static uint32_t irq_on(void)
{
#if defined(__arm__) && !defined(USBMS_OS_TEST)
  uint32_t old, on;
  __asm__ volatile("mrs %0,cpsr\n\tbic %1,%0,#0x80\n\tmsr cpsr_c,%1"
                   : "=r"(old), "=r"(on) :: "memory");
  return old;
#else
  return 0;
#endif
}
static void irq_restore(uint32_t old)
{
#if defined(__arm__) && !defined(USBMS_OS_TEST)
  __asm__ volatile("msr cpsr_c,%0" :: "r"(old) : "memory");
#else
  (void)old;
#endif
}
static uint32_t irq_off(void)
{
#if defined(__arm__) && !defined(USBMS_OS_TEST)
  uint32_t old, off;
  __asm__ volatile("mrs %0,cpsr\n\torr %1,%0,#0x80\n\tmsr cpsr_c,%1"
                   : "=r"(old), "=r"(off) :: "memory");
  return old;
#else
  return 0;
#endif
}
static void callback_enter(void) { uint32_t old = irq_off(); callbacks++; irq_restore(old); }
static void callback_leave(void) { uint32_t old = irq_off(); callbacks--; irq_restore(old); }
static void sleep_tick(void)
{
  uint32_t old = irq_on();
#ifdef USBMS_OS_TEST
  usbms_os_test_sleep();
#else
  if (nspire_os_sleep) nspire_os_sleep(); else msleep(10);
#endif
  irq_restore(old);
}
static int ram(const void *ptr, unsigned len, unsigned alignment)
{
  uintptr_t p = (uintptr_t)ptr;
  if (!p || (p & (alignment - 1))) return 0;
#ifdef USBMS_OS_TEST
  return usbms_os_test_ram(ptr, len);
#else
  return p >= 0x10000000u && p < 0x14000000u && len <= 0x14000000u - p;
#endif
}
static int resolve(void)
{
#ifdef USBMS_OS_TEST
#define X(name,nr) api.name = (__typeof__(api.name))usbms_os_test_address(nr); if (!api.name) return 0;
#else
#define X(name,nr) do { \
  register uintptr_t r0 __asm__("r0"); \
  if (!_nl_hassyscall(nr)) return 0; \
  __asm__ volatile("swi %[n]" : "=r"(r0) : [n] "i"(__SYSCALLS_ISVAR | (nr)) \
                   : "r1", "r2", "r3", "r12", "lr", "memory", "cc"); \
  if (!r0 || (r0 & 3u)) return 0; \
  api.name = (__typeof__(api.name))r0; \
} while (0);
#endif
  FUNCTIONS(X)
#undef X
  return usbshim_usb_status_abi(api.errstr);
}

/* 2026-11-17: what the OS offered and what match and attach made of it,
 * for the program's log (usbms_platform_diag): on the calculator the driver
 * said no to every drive for two rounds and nothing said so. */
static volatile uint32_t d_offers, d_ms_offers, d_matches, d_attaches, d_attach_fails, d_detaches;
static volatile uint32_t d_ids;
static volatile uint8_t d_why, d_if, d_step, d_kept;
static volatile uint32_t d_kept_bytes;

/* Descriptor contents decide ownership, not the OS offer's misleading
 * vendor/class words. Never claim a TI calculator/link interface. */
static int offer(device_t self, handle *dev, handle *ifc, const uint8_t **id)
{
  d_why = USBMS_WHY_SELF;
  if (!ram(self, 24, 4)) return 0;
  const struct attach_arg *u = api.ivars(self);
  d_why = USBMS_WHY_ARGS;
  if (!ram(u, sizeof *u, sizeof(void *))) return 0;
  d_why = USBMS_WHY_DEVICE_LEVEL;      /* a device-level offer: no interface in it */
  if (!ram(u->iface, 4, 4)) return 0;
  *ifc = u->iface; *dev = NULL;
  /* 2026-11-17: TI's usbd_interface2device_handle returns nothing (OS
   * 6.4.0.74 10a07c44: ldr r3, [r0]; str r3, [r1]; bx lr): r0 is still the
   * interface's address when it comes back. Its low byte was taken for a
   * status here, so the offer was refused unless that byte happened to be
   * 0: no drive was ever taken on a calculator. What counts is what it
   * stored; the offer's own device word otherwise (as the pad and the
   * sound drivers do). */
  (void)api.iface2dev(*ifc, dev);
  if (!ram(*dev, 4, 4)) *dev = u->device;
  d_why = USBMS_WHY_DEVICE;
  if (!ram(*dev, 4, 4)) return 0;
  const uint8_t *dd = api.dev_desc(*dev);
  *id = api.iface_desc(*ifc);
  d_why = USBMS_WHY_DESCRIPTORS;
  if (!ram(dd, 18, 1) || dd[0] < 18 || dd[1] != 1 || !ram(*id, 9, 1) || (*id)[0] < 9 || (*id)[1] != 4) return 0;
  d_why = USBMS_WHY_TI;
  if (dd[8] == 0x51 && dd[9] == 4) return 0;
  d_why = USBMS_WHY_NOT_STORAGE;
  if (!((*id)[5] == 8 && (*id)[6] == 6 && (*id)[7] == 0x50)) return 0;
  d_ids = (uint32_t)(dd[8] | dd[9] << 8) << 16 | (uint32_t)(dd[10] | dd[11] << 8);
  d_if = (*id)[2];
  d_ms_offers = d_ms_offers + 1;
  d_why = USBMS_WHY_NONE;
  return 1;
}
static int pool_busy(struct transfer_memory *pool)
{
  if (!pool) return 0;
  for (unsigned i = 0; i < USBMS_MEM_SLOTS; i++)
    if (pool[i].mstate != M_FREE && (pool[i].busy || pool[i].in_cb))
      return 1;
  return 0;
}
static int any_pool_busy(void) { return pool_busy(mem_pool); }
/* A kept pool with a transfer still in flight (its completion, after the
 * retirement, lands in the shim's no-op: such a pool stays busy for good). */
static int kept_busy(void)
{
  for (unsigned i = 0; i < kept_n; i++)
    if (pool_busy(kept_pools[i])) return 1;
  return 0;
}

static struct transfer_memory *alloc_mem(void)
{
  if (!mem_pool) return NULL;
  for (unsigned i = 0; i < USBMS_MEM_SLOTS; i++) {
    struct transfer_memory *m = &mem_pool[i];
    if (m->mstate != M_FREE) continue;
    m->xfer = m->in = m->out = NULL;
    m->busy = m->completed = m->closing = m->poisoned = m->detached = 0;
    m->in_aborted = m->out_aborted = m->close_failed = m->in_cb = 0;
    m->status = 0;
    m->mstate = M_USED;
    return m;
  }
  return NULL;
}

static int has_free_mem(void)
{
  if (!mem_pool) return 0;
  for (unsigned i = 0; i < USBMS_MEM_SLOTS; i++)
    if (mem_pool[i].mstate == M_FREE) return 1;
  return 0;
}

/* The slot a priv names and its number; NULL when it names none. */
static struct transfer_memory *priv_slot(void *private, unsigned *seq)
{
  uintptr_t p = (uintptr_t)private;
  for (unsigned i = 0; mem_pool && i < USBMS_MEM_SLOTS; i++) {
    uintptr_t t = (uintptr_t)mem_pool[i].token;
    if (p >= t && p < t + XFER_SEQ) { *seq = (unsigned)(p - t); return &mem_pool[i]; }
  }
  return NULL;
}

static void completed(handle xfer, void *private, unsigned status)
{
  callback_enter();
  unsigned seq = 0;
  struct transfer_memory *m = priv_slot(private, &seq);
  if (m && m->mstate != M_FREE && xfer == m->xfer && seq == m->seq) {
    m->in_cb++;
    BARRIER();
    if (m == mem && !m->detached) {
      m->status = ST(status);
      m->completed = 1;
    }
    BARRIER();
    m->busy = 0; /* the OS returned DMA ownership */
    m->in_cb--;
  }
  callback_leave();
}

static int close_pipes_mem(struct transfer_memory *m, int from_detach)
{
  uint32_t old = irq_off();
  if (!m || m->closing) { irq_restore(old); return 0; }
  /* Never abort/close/free on a pipe after detach returned 0 to TI's OS. */
  if (m->detached && !from_detach) { irq_restore(old); return 0; }
  m->closing = 1; BARRIER();
  irq_restore(old);
  if (m->in && !m->in_aborted && ST(api.abort_pipe(m->in)) == USBSHIM_USB_OK)
    m->in_aborted = 1;
  if (m->out && !m->out_aborted && ST(api.abort_pipe(m->out)) == USBSHIM_USB_OK)
    m->out_aborted = 1;
  int aborts_ok = (!m->in || m->in_aborted) && (!m->out || m->out_aborted);
  if (aborts_ok && !m->busy && !m->in_cb) {
    /* 2026-11-17: TI's usbd_close_pipe returns nothing either (r0 is
     * whatever its last call left: the pad driver's log shows 8 and 0 for
     * the same close). It was read as a status: a "failed" close kept the
     * pipe's word, never closed the other pipe and quarantined the memory
     * slot for good (four of them: then no drive could attach at all). The
     * pipe is closed when the call returns. */
    if (m->in) { (void)api.close_pipe(m->in); m->in = NULL; }
    if (m->out) { (void)api.close_pipe(m->out); m->out = NULL; }
    if (m->xfer) { api.free_xfer(m->xfer); m->xfer = NULL; }
  }
  m->closing = 0;
  return !m->in && !m->out && !m->xfer && !m->busy && !m->in_cb;
}

static void close_pipes(void)
{
  (void)close_pipes_mem(mem, 0);
}

static int match(device_t self)
{
  handle d, i; const uint8_t *id;
  callback_enter();
  d_offers = d_offers + 1;
  int is = offer(self, &d, &i, &id);
  int yes = is && !stopping && mem_pool && !generation && !mem && has_free_mem();
  if (is && !yes)
    d_why = stopping ? USBMS_WHY_STOPPING : generation || mem ? USBMS_WHY_HAS_DRIVE : USBMS_WHY_NO_MEMORY;
  if (yes) { matched_self = self; d_matches = d_matches + 1; }
  callback_leave(); return yes ? 4 : 0;
}

static int attach(device_t self)
{
  handle d, i; const uint8_t *id;
  struct transfer_memory *m;
  int matched;
  callback_enter();
  matched = (self == matched_self);
  if (matched) matched_self = NULL;
  d_attaches = d_attaches + 1;
  d_step = USBMS_STEP_OFFER;
  if (stopping || generation || !mem_pool || mem || !has_free_mem() || !offer(self, &d, &i, &id)) {
    d_attach_fails = d_attach_fails + 1;
    callback_leave(); return matched ? 0 : 6;
  }
  endpoint_in = endpoint_out = 0;
  d_step = USBMS_STEP_ENDPOINTS;
  if (id[4] > 16) { d_attach_fails = d_attach_fails + 1; callback_leave(); return matched ? 0 : 6; }
  for (unsigned n = 0; n < id[4]; n++) {
    const uint8_t *ep = api.iface2ep(i, n);
    if (!ram(ep, 7, 1) || ep[0] < 7 || ep[1] != 5 || (ep[3] & 3) != 2 || !(ep[2] & 15)) continue;
    if (ep[2] & 0x80) { if (!endpoint_in) endpoint_in = ep[2]; }
    else if (!endpoint_out) endpoint_out = ep[2];
  }
  if (!endpoint_in || !endpoint_out) { d_attach_fails = d_attach_fails + 1; callback_leave(); return matched ? 0 : 6; }
  d_step = USBMS_STEP_MEMORY;
  m = alloc_mem();
  if (!m) { d_attach_fails = d_attach_fails + 1; callback_leave(); return matched ? 0 : 6; }
  mem = m;
#ifdef HAVE_XFER_MARK
  /* The host controller's free transfer blocks without the mark an
   * isochronous abort leaves on them (usbshim_xfer.h: a USB sound adapter
   * pulled out earlier in this OS's uptime): a bulk transfer in such a
   * block that reaches its time limit, or is aborted when the drive comes
   * out, would hang the OS's task for good. Before this drive's transfer
   * takes its block. */
  marks_cleaned += usbshim_xfer_pool_clean(d) > 0;
#endif
  d_step = USBMS_STEP_PIPES;
  if (ST(api.open_pipe(i, endpoint_in, 1, &m->in)) ||
      ST(api.open_pipe(i, endpoint_out, 1, &m->out)) || !(m->xfer = api.alloc_xfer(d))) {
    if (close_pipes_mem(m, 0)) m->mstate = M_FREE;
    else m->mstate = M_KEPT;
    mem = NULL;
    d_attach_fails = d_attach_fails + 1;
    callback_leave(); return matched ? 0 : 6;
  }
  d_step = USBMS_STEP_DONE;
#ifdef HAVE_XFER_MARK
  (void)usbshim_xfer_unmark(m->xfer);   /* (its own block: fresh from the pool, nothing aborts it yet) */
#endif
  device = d; attached_self = self; interface_number = id[2];
  if (!++counter) counter = 1;
  BARRIER(); generation = counter;
  callback_leave(); return 0;
}

static int detach(device_t self)
{
  callback_enter();
  if (self == attached_self) {
    struct transfer_memory *m = mem;
    generation = 0; attached_self = NULL; device = NULL;
    d_detaches = d_detaches + 1;
    BARRIER();
    if (m) {
      if (close_pipes_mem(m, 1)) {
        m->detached = 1;
        m->mstate = M_FREE;
      } else {
        /* Quarantine KEPT resources cleanly for late callbacks; never
         * call abort_pipe/close_pipe again once detach returns 0. */
        m->detached = 1;
        m->mstate = M_KEPT;
      }
      mem = NULL;
    }
  }
  if (self == matched_self) matched_self = NULL;
  callback_leave(); return 0;
}

static int t_bulk(void *ctx, int in, void *buf, uint32_t len, uint32_t *done)
{
  (void)ctx; *done = 0;
  struct transfer_memory *m = mem;
  uint32_t seen = generation;
  if (!seen || stopping) return MSC_XFER_GONE;
  if (!m || !m->xfer || m->busy || m->poisoned || len > XFER_BYTES || (!buf && len)) return MSC_XFER_ERR;
  if (!m->data && !(m->data = malloc(XFER_BYTES))) return MSC_XFER_ERR;   /* (not taken: see mem_take) */
  if (!in && len) memcpy(m->data, buf, len);
  m->descriptor.data = m->data; m->descriptor.zero1 = m->descriptor.zero2 = 0;
  uint32_t old = irq_off();
  if (seen != generation || !m->xfer) { irq_restore(old); return MSC_XFER_GONE; }
  m->completed = 0; m->status = USBSHIM_USB_NOT_STARTED; m->busy = 1;
  m->seq = (uint8_t)((m->seq + 1) & (XFER_SEQ - 1));
  unsigned limit = limit_ms;
  api.setup_xfer(m->xfer, in ? m->in : m->out, seq_priv(m), &m->descriptor, len,
                in ? 4u : 0u, limit, completion);
  unsigned s = ST(api.transfer(m->xfer));
  irq_restore(old);
  /* 2026-11-18: busy (the OS owns the memory) ends with the completion, or
   * at once with a status that left nothing queued. TI's usbd_transfer
   * (CX II OS 6.4.0.74; calc-logs/usbaudio-20261114b/cx2-usb_schedule.bin.tns,
   * 109c0000-10a40000; usbd_transfer at 10a084e4), for a transfer without
   * the synchronous flag 2 (ours: 0 or 4):
   *   status       where                          queued?
   *   19 ABORTED   10a0850c: pipe + 17 set (an     no: nothing touched but
   *                abort under way), or the bus's  block + 40
   *                method + 24 says not running
   *   18 INVALID   10a08750: a length with no      no
   *   PARAMETER    buffer descriptor, or its data
   *                pointer NULL
   *   allocm's     10a08670: the bus's method + 8  no: returned before any
   *   error        (the DMA buffer) failed (NetBSD queueing
   *   (e.g. 7)     USBD_NOMEM)
   *   the pipe     10a085d0: pipe->methods->       no: TI frees its DMA
   *   method's     transfer (the controller's,     buffer (10a07f2c, 1) and
   *   error        not in the capture) said no     returns; not inserted
   *   19 ABORTED   10a07e44, in the insert         no: before the insert at
   *                (10a07d64): bus not running,    10a07da8
   *                the device's pipe gone
   *   2 IN         10a07d64 inserted it (block +   YES: a callback, the
   *   PROGRESS     68 bit 0x10, the pipe's queue)  copy back, DMA to come
   *                and 10a0807c started the pipe,
   *                or it waits behind another
   *   0            only with flag 2 (synchronous)  -
   * And a completion: usb_transfer_complete (10a080d4) calls back only for
   * a block with bit 0x10 (set by that insert, 10a07dcc, and by a repeat's
   * re-insert, 10a08274; cleared before the callback, 10a08100); an abort
   * (10a07bc8) completes only what is in the pipe's queue. So any status but
   * 2 left nothing queued: busy ends now, no wait, no poisoned or kept slot.
   * 2: busy until its completion (one that never comes: poisoned, the slot
   * kept at detach, its memory never freed). A completion after a refusal
   * (none can come, by the code above) carries an old number: ignored. */
  if (s != USBSHIM_USB_IN_PROGRESS && !m->completed) {
    m->status = s;
    m->busy = 0;
  }
  for (unsigned tick = 0; m->busy && seen == generation && tick < limit / 10; tick++) sleep_tick();
  if (seen != generation || m->busy) {
    m->poisoned = 1; close_pipes();
    return seen != generation ? MSC_XFER_GONE : MSC_XFER_ERR;
  }
  uint32_t count = 0;
  uint8_t status = 0xff; /* OS writes one byte, not a NetBSD enum */
  void *private = NULL, *buffer = NULL;
  old = irq_off();
  if (seen != generation || !m->xfer) { irq_restore(old); return MSC_XFER_GONE; }
  api.xfer_status(m->xfer, &private, &buffer, &count, &status);
  irq_restore(old);
  s = m->completed ? m->status : s; /* a refusal needn't update the OS status */
  if (s == USBSHIM_USB_OK && status != USBSHIM_USB_OK && status != USBSHIM_USB_SHORT_TRANSFER) s = status;
  if (private != seq_priv(m) || count > len || (s != USBSHIM_USB_OK && s != USBSHIM_USB_SHORT_TRANSFER))
    return s == USBSHIM_USB_STALLED ? MSC_XFER_STALL : MSC_XFER_ERR;
  if (in && count) memcpy(buf, m->data, count);
  *done = count; return MSC_XFER_OK;
}
static int t_clear_halt(void *ctx, int in)
{
  (void)ctx;
  if (!generation || !mem || mem->poisoned) return -1;
  uint32_t old = irq_on();
  unsigned s = ST(api.clear_stall(in ? mem->in : mem->out));
  irq_restore(old); return s == USBSHIM_USB_OK ? 0 : -1;
}
static int request(int read, uint8_t code, uint8_t *data, uint16_t length)
{
  if (!generation || !mem || mem->poisoned) return -1;
  uint32_t seen = generation;
  uint8_t req[8] = { read ? 0xa1 : 0x21, code, 0, 0, interface_number, 0, (uint8_t)length, (uint8_t)(length >> 8) };
  uint32_t old = irq_on();
  unsigned s = ST(api.do_request(device, req, data));
  irq_restore(old); return seen == generation && s == USBSHIM_USB_OK ? 0 : -1;
}
static int t_reset(void *ctx) { (void)ctx; return request(0, 0xff, NULL, 0); }
static int t_get_max_lun(void *ctx, uint8_t *max_lun)
{
  (void)ctx; uint8_t value = 0;
  if (request(1, 0xfe, &value, 1)) return -1;
  *max_lun = value; return 0;
}
void usbms_platform_diag(usbms_platform_diag_t *out)
{
  if (!out) return;
  out->offers = d_offers; out->storage_offers = d_ms_offers; out->matches = d_matches;
  out->attaches = d_attaches; out->attach_fails = d_attach_fails; out->detaches = d_detaches;
  out->ids = d_ids; out->iface = d_if; out->why = d_why; out->step = d_step;
  out->kept = d_kept; out->kept_bytes = d_kept_bytes;
}

static void t_sleep_ms(void *ctx, int ms)
{ (void)ctx; for (int n = 0; n < ms; n += 10) sleep_tick(); }
static void t_patience(void *ctx, unsigned ms)
{ (void)ctx; limit_ms = ms >= TIMEOUT_MS && ms <= 30000u ? ms : TIMEOUT_MS; }
static const msc_transport_t transport = { NULL, t_bulk, t_clear_halt, t_reset, t_get_max_lun, t_sleep_ms,
                                           t_patience };

/* The attached drive's transfer memory, taken now (the program's task):
 * 0, or -1 when there is not enough memory. 0 with no drive attached. */
int usbms_platform_mem_take(void)
{
  struct transfer_memory *m = mem;
  if (!generation || !m || m->data) return 0;
  uint8_t *data = malloc(XFER_BYTES);
  if (!data) return -1;
  uint32_t old = irq_off();
  if (m == mem && generation && !m->data) { m->data = data; data = NULL; }
  irq_restore(old);
  free(data);
  return 0;
}

/* Gives back the transfer memory of every slot no transfer is in: a free
 * slot's, and the attached drive's while it is idle (taken again at its
 * next transfer). A KEPT slot's, or one with a transfer in flight, stays. */
void usbms_platform_mem_give_back(void)
{
  for (unsigned i = 0; mem_pool && i < USBMS_MEM_SLOTS; i++) {
    struct transfer_memory *m = &mem_pool[i];
    uint8_t *data = NULL;
    uint32_t old = irq_off();
    if (m->data && m->mstate != M_KEPT && !m->busy && !m->in_cb && !m->closing) {
      data = m->data;
      m->data = NULL;
    }
    irq_restore(old);
    free(data);
  }
}

static size_t pool_bytes(struct transfer_memory *pool)
{
  size_t n = pool ? USBMS_MEM_SLOTS * sizeof *pool : 0;
  for (unsigned i = 0; pool && i < USBMS_MEM_SLOTS; i++)
    if (pool[i].data) n += XFER_BYTES;
  return n;
}

size_t usbms_platform_mem_held(void) { return pool_bytes(mem_pool) + kept_bytes; }

int usbms_platform_start(void)
{
  if (shim) return 0;
  d_kept = (uint8_t)kept_n; d_kept_bytes = (uint32_t)kept_bytes;
  if (kept_n >= USBMS_KEPT_MAX) return -1;   /* (one more stop could keep a pool it can't track) */
  if (!resolve()) return -1;
  mem_pool = calloc(USBMS_MEM_SLOTS, sizeof *mem_pool);
  if (!mem_pool) return -1;
  mem = NULL;
  stopping = 0; generation = 0; callbacks = 0;
  limit_ms = TIMEOUT_MS;
  device = NULL; attached_self = NULL; matched_self = NULL;
  shim = usbshim_register("umass", match, attach, detach, 8);
  completion = shim ? usbshim_callback(shim, completed) : NULL;
  if (!completion) {
    if (shim) usbshim_retire(shim);
    shim = NULL; free(mem_pool); mem_pool = NULL; return -1;
  }
  return 0;
}
void usbms_platform_stop(void)
{
  if (!shim) return;
  stopping = 1; generation = 0;
  struct transfer_memory *m = mem;
  if (m && !m->detached) {
    close_pipes_mem(m, 0);
    for (unsigned n = 0; (m->busy || m->in_cb || callbacks) && !m->detached && n < 150; n++) sleep_tick();
    if (m == mem && !m->detached)
      close_pipes_mem(m, 0);
  }
  for (unsigned n = 0; (any_pool_busy() || callbacks) && n < 150; n++) sleep_tick();
  /* Callbacks never wait for MAIN, but one suspended inside an OS call
   * must finish before its executable code may be unloaded. */
  uint32_t old;
  for (;;) {
    old = irq_off();
    if (!callbacks) break;
    irq_restore(old); sleep_tick();
  }
  usbshim_retire(shim); shim = NULL;
  irq_restore(old);
  for (unsigned n = 0; n < 10; n++) sleep_tick(); /* callback epilogues */
  int kept = any_pool_busy();
  for (unsigned i = 0; !kept && mem_pool && i < USBMS_MEM_SLOTS; i++)
    if (mem_pool[i].mstate == M_KEPT) kept = 1;
  usbms_platform_mem_give_back();   /* (what no transfer is in; a KEPT or busy slot's stays) */
  if (!kept) free(mem_pool);
  else {
    kept_bytes += pool_bytes(mem_pool);
    kept_pools[kept_n++] = mem_pool;          /* (room: start refuses at USBMS_KEPT_MAX) */
  }
  d_kept = (uint8_t)kept_n; d_kept_bytes = (uint32_t)kept_bytes;
  /* An unacknowledged abort or unclosed KEPT block keeps pool storage live;
   * late completions land in the shim's resident no-op after retirement. */
  mem_pool = NULL; mem = NULL; device = attached_self = matched_self = NULL; completion = NULL;
}
uint32_t usbms_platform_attached(void) { return stopping ? 0 : generation; }
int usbms_platform_owns_usb(void)
{
  uint32_t old = irq_off();
  /* Wait for active attaches, callbacks, any active slot resources, or any
   * live busy DMA transfer in flight (even in a KEPT slot). Once a detached
   * drive has no busy DMA left, it no longer owns the USB bus. */
  struct transfer_memory *m = mem;
  int owned = generation || callbacks || kept_busy() || any_pool_busy() ||
              (m && (m->busy || m->closing || m->xfer || m->in || m->out));
  irq_restore(old);
  return owned != 0;
}
const msc_transport_t *usbms_platform_transport(void) { return &transport; }
