/* fake_usbms.h: a USB flash drive made of memory behind nspire-usbms's calls, and the device layer's few calls
 * that gpSP's nspire_drive.c makes. */
#include "fake_usbms.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nspire_drive.h"
#include "nspire_padlog.h"
#include "nspire_usbport.h"
#include "usbms.h"
#include "usbms_platform.h"

/* ---- the drive's files ---- */

struct entry {
  char *path;                 /* "/NES/Zelda.nes" */
  int is_dir;
  unsigned char *data;        /* NULL: a big file, every byte 0x5A */
  unsigned long long size;
};
#define ENTRIES 6000
static struct entry entries[ENTRIES];
static int n_entries;

struct fake_drive_faults fake_faults;
static int plugged, started, state = USBMS_NONE, no_memory;
static unsigned generation, attach_seen;
static unsigned long asked, writes, read_bytes, sleeps;
static unsigned files_open;
static const char *status = "";

static int find(const char *path) {
  for (int i = 0; i < n_entries; ++i)
    if (strcmp(entries[i].path, path) == 0)
      return i;
  return -1;
}

static int add(const char *path, int is_dir) {
  int i = find(path);
  if (i >= 0)
    return i;
  if (n_entries >= ENTRIES) {
    fprintf(stderr, "fake_usbms: more than %d files\n", ENTRIES);
    exit(2);
  }
  /* the folders above it first */
  char *up = strdup(path);
  char *slash = strrchr(up, '/');
  if (slash && slash != up) {
    *slash = '\0';
    add(up, 1);
  }
  free(up);
  i = n_entries++;
  entries[i].path = strdup(path);
  entries[i].is_dir = is_dir;
  entries[i].data = NULL;
  entries[i].size = 0;
  return i;
}

void fake_drive_empty(void) {
  for (int i = 0; i < n_entries; ++i) {
    free(entries[i].path);
    free(entries[i].data);
  }
  n_entries = 0;
}

void fake_drive_file(const char *path, const void *data, size_t n) {
  int i = add(path, 0);
  free(entries[i].data);
  entries[i].data = (unsigned char *)malloc(n ? n : 1);
  if (n)
    memcpy(entries[i].data, data, n);
  entries[i].size = n;
}

void fake_drive_big_file(const char *path, unsigned long long size) {
  int i = add(path, 0);
  free(entries[i].data);
  entries[i].data = NULL;
  entries[i].size = size;
}

void fake_drive_folder(const char *path) { add(path, 1); }

void fake_drive_in(void) {
  if (!plugged)
    ++generation;
  plugged = 1;
}

void fake_drive_out(void) { plugged = 0; }

void fake_drive_start(void) {
  nspire_drive_stop();
  memset(&fake_faults, 0, sizeof fake_faults);
  fake_faults.pull_after = fake_faults.fail_at = fake_faults.ends_at = -1;
  fake_faults.list_fails_at = fake_faults.list_pull_at = -1;
  plugged = 0;
  asked = writes = read_bytes = sleeps = 0;
  setenv("GPSP_USB_IMAGE", "memory", 1);   /* (nspire_drive.c on the PC: the drive's driver is wanted) */
  nspire_drive_start();
}

unsigned long fake_drive_asked(void) { return asked; }
unsigned long fake_drive_writes(void) { return writes; }
unsigned long fake_drive_read_bytes(void) { return read_bytes; }
unsigned fake_drive_files_open(void) { return files_open; }
unsigned long fake_os_sleeps(void) { return sleeps; }

/* ---- nspire-usbms (usbms.h, usbms_platform.h) ---- */

int usbms_start(void) {
  started = 1;
  state = USBMS_NONE;
  attach_seen = 0;
  status = "Plug in a USB drive";
  return 0;
}

void usbms_stop(void) {
  started = 0;
  state = USBMS_NONE;
}

uint32_t usbms_platform_attached(void) { return started && plugged ? generation : 0; }
int usbms_platform_owns_usb(void) { return started && plugged; }

int usbms_poll(void) {
  if (!started)
    return USBMS_NONE;
  if (!plugged) {
    if (attach_seen)
      status = state == USBMS_READY ? "USB drive removed" : "Plug in a USB drive";
    attach_seen = 0;
    no_memory = 0;
    return state = USBMS_NONE;
  }
  if (attach_seen == generation)
    return state;
  attach_seen = generation;
  no_memory = 0;
  if (fake_faults.no_memory) {   /* (a try short of memory sends the drive nothing) */
    no_memory = 1;
    status = "Not enough memory for the USB drive";
    return state = USBMS_ERROR;
  }
  ++asked;   /* the drive's first commands */
  if (fake_faults.no_open) {
    status = "Can't read the USB drive";
    return state = USBMS_ERROR;
  }
  status = "USB drive: Fake Memory, 16 MB FAT32";
  return state = USBMS_READY;
}

void usbms_retry(void) {
  if (started && state == USBMS_ERROR && attach_seen)
    attach_seen = 0;
}

int usbms_no_memory(void) { return started && state == USBMS_ERROR && no_memory; }
const char *usbms_status(void) { return status; }

void usbms_info(usbms_info_t *info) {
  memset(info, 0, sizeof *info);
  strcpy(info->vendor, "Fake");
  strcpy(info->product, "Memory");
  info->bytes = 16u << 20;
  info->block_size = 512;
  info->filesystem = state == USBMS_READY ? 3 : 0;
}

size_t usbms_mem_held(void) { return 0; }
void usbms_tick(void) {}
void usbms_trim(void) {}

struct usbms_file {
  int entry;
  unsigned long long pos;
  unsigned generation;
};

static int ready(void) { return started && plugged && state == USBMS_READY && attach_seen == generation; }

usbms_file_t *usbms_open(const char *path) {
  ++asked;
  int i = ready() ? find(path) : -1;
  if (i < 0 || entries[i].is_dir)
    return NULL;
  usbms_file_t *f = (usbms_file_t *)malloc(sizeof *f);
  f->entry = i;
  f->pos = 0;
  f->generation = generation;
  ++files_open;
  return f;
}

long usbms_read(usbms_file_t *f, void *buf, unsigned long len) {
  const struct entry *e = &entries[f->entry];
  unsigned long long end = e->size;
  ++asked;
  if (!ready() || f->generation != generation)
    return -1;
  if (fake_faults.ends_at >= 0 && end > (unsigned long long)fake_faults.ends_at)
    end = (unsigned long long)fake_faults.ends_at;
  if (f->pos >= end)
    return 0;
  if (len > end - f->pos)
    len = (unsigned long)(end - f->pos);
  if (fake_faults.fail_at >= 0 && f->pos + len > (unsigned long long)fake_faults.fail_at)
    return -1;
  if (fake_faults.pull_after >= 0 && read_bytes + len > (unsigned long)fake_faults.pull_after) {
    fake_faults.pull_after = -1;
    plugged = 0;
    return -1;
  }
  if (e->data)
    memcpy(buf, e->data + f->pos, len);
  else
    memset(buf, 0x5A, len);
  f->pos += len;
  read_bytes += len;
  return (long)len;
}

int usbms_seek(usbms_file_t *f, uint64_t pos) {
  if (pos > entries[f->entry].size)
    return -1;
  f->pos = pos;
  return 0;
}

uint64_t usbms_tell(usbms_file_t *f) { return f->pos; }
uint64_t usbms_size(usbms_file_t *f) { return entries[f->entry].size; }

void usbms_close(usbms_file_t *f) {
  --files_open;
  free(f);
}

struct usbms_dir {
  char *path;      /* "" for the top, else "/NES" */
  int next, given;
  unsigned generation;
};

usbms_dir_t *usbms_opendir(const char *path) {
  ++asked;
  if (!ready())
    return NULL;
  size_t n = strlen(path);
  while (n > 0 && path[n - 1] == '/')
    --n;
  char *own = (char *)malloc(n + 1);
  memcpy(own, path, n);
  own[n] = '\0';
  if (n) {
    int i = find(own);
    if (i < 0 || !entries[i].is_dir) {
      free(own);
      return NULL;
    }
  }
  usbms_dir_t *d = (usbms_dir_t *)malloc(sizeof *d);
  d->path = own;
  d->next = d->given = 0;
  d->generation = generation;
  return d;
}

int usbms_readdir(usbms_dir_t *d, usbms_entry_t *e) {
  size_t n = strlen(d->path);
  ++asked;
  if (fake_faults.list_pull_at >= 0 && d->given >= fake_faults.list_pull_at) {
    fake_faults.list_pull_at = -1;
    plugged = 0;
  }
  if (!ready() || d->generation != generation)
    return -1;
  if (fake_faults.list_fails_at >= 0 && d->given >= fake_faults.list_fails_at)
    return -1;
  for (; d->next < n_entries; ++d->next) {
    const struct entry *x = &entries[d->next];
    if (strncmp(x->path, d->path, n) != 0 || x->path[n] != '/' || strchr(x->path + n + 1, '/'))
      continue;
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", x->path + n + 1);
    e->size = x->size;
    e->is_dir = x->is_dir;
    ++d->next;
    ++d->given;
    return 1;
  }
  return 0;
}

void usbms_closedir(usbms_dir_t *d) {
  free(d->path);
  free(d);
}

/* The writing calls: counted, and refused as a write-protected drive refuses them. */
int usbms_put(const char *path, const void *data, unsigned long len) {
  (void)path; (void)data; (void)len;
  ++writes;
  return USBMS_E_PROTECTED;
}
int usbms_settle(const char *path) { (void)path; ++writes; return USBMS_E_PROTECTED; }
int usbms_discard(const char *path) { (void)path; ++writes; return USBMS_E_PROTECTED; }
int usbms_remove(const char *path) { (void)path; ++writes; return USBMS_E_PROTECTED; }
int usbms_rename(const char *from, const char *to) { (void)from; (void)to; ++writes; return USBMS_E_PROTECTED; }
int usbms_mkdir(const char *path) { (void)path; ++writes; return USBMS_E_PROTECTED; }
int usbms_stat(const char *path, usbms_entry_t *e) { (void)path; (void)e; ++asked; return USBMS_E_NOENT; }
int usbms_writable(void) { return 0; }
const char *usbms_strerror(int error) { (void)error; return "The USB drive is write-protected"; }

/* ---- the device layer's calls nspire_drive.c makes ---- */

unsigned nspire_os_wanted;
uint32_t nspire_rom_load_need_mb;
static uint32_t ticks;
static enum port_os port;
static int messages;
static char last_message[128];

uint32_t nspire_ticks(void) { return ticks += 1000; }   /* (30 ms a look: the menus' 50 ms pass by) */
int nspire_os_sleep(void) { ++sleeps; return 1; }
void nspire_os_sleep_hold(int on) { (void)on; }
void host_os_irq_window(void) {}
void nspire_padlog_add(enum padlog_kind kind, int a, int b, int c, uint32_t w0, uint32_t w1, uint32_t w2) {
  (void)kind; (void)a; (void)b; (void)c; (void)w0; (void)w1; (void)w2;
}
void nspire_usbport_os_report(enum port_os what, unsigned cls, unsigned vid) { (void)cls; (void)vid; port = what; }
enum port_os nspire_usbport_os(void) { return port; }
int nspire_usbhub_doubtful(void) { return fake_faults.doubtful; }
int fake_plug(const char *image) { (void)image; return 0; }   /* (nspire_drive_start's, on the PC) */

void nspire_osd_message(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(last_message, sizeof last_message, format, args);
  va_end(args);
  ++messages;
}

int fake_messages(void) { return messages; }
const char *fake_last_message(void) { return last_message; }
