/* USB mass storage over Bulk-Only Transport, see msc.h. Follows "USB Mass
 * Storage Class Bulk-Only Transport" rev 1.0: CBW, data, CSW; a stalled data
 * phase is cleared and the CSW still read; a bad CSW or phase error gets the
 * reset recovery of section 5.3.4. */
#include "msc.h"

#include <string.h>

#define CBW_SIG 0x43425355u
#define CSW_SIG 0x53425355u
#define MAX_XFER (64u * 1024u)   /* bytes per READ(10) or WRITE(10); every drive takes this */
/* A flash drive may hold a WRITE's data or its status back while it makes
 * room (erases); the transport's usual limit is for reads. */
#define WRITE_PATIENCE_MS 8000u

enum { CSW_PASS = 0, CSW_FAIL = 1 };
enum { KEY_NOT_READY = 2, KEY_ILLEGAL_REQUEST = 5, KEY_UNIT_ATTENTION = 6, KEY_DATA_PROTECT = 7 };
enum { ASC_MEDIUM_NOT_PRESENT = 0x3a };

static void put32le(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}
static uint32_t get32le(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint32_t get32be(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static void reset_recovery(msc_dev_t *d)
{
	const msc_transport_t *t = d->t;
	d->resets++;
	t->reset(t->ctx);
	t->clear_halt(t->ctx, 1);
	t->clear_halt(t->ctx, 0);
}

static int gone(int r) { return r == MSC_XFER_GONE; }

/* One command: MSC_OK, MSC_CHECK (device says failed: read the sense),
 * MSC_EIO or MSC_GONE. *got = data bytes moved. */
static int bot_command(msc_dev_t *d, const uint8_t *cdb, int cdb_len, int in,
                       void *data, uint32_t len, uint32_t *got)
{
	const msc_transport_t *t = d->t;
	uint8_t cbw[31], csw[13];
	uint32_t n = 0, tag = ++d->tag;
	int r;

	*got = 0;
	d->commands++;
	memset(cbw, 0, sizeof cbw);
	put32le(cbw, CBW_SIG);
	put32le(cbw + 4, tag);
	put32le(cbw + 8, len);
	cbw[12] = in ? 0x80 : 0x00;
	cbw[13] = d->lun;
	cbw[14] = (uint8_t)cdb_len;
	memcpy(cbw + 15, cdb, cdb_len);

	r = t->bulk(t->ctx, 0, cbw, sizeof cbw, &n);
	if (gone(r))
		return MSC_GONE;
	if (r != MSC_XFER_OK || n != sizeof cbw) {
		reset_recovery(d);
		return MSC_EIO;
	}
	if (len) {
		r = t->bulk(t->ctx, in, data, len, &n);
		if (gone(r))
			return MSC_GONE;
		if (r == MSC_XFER_STALL)
			t->clear_halt(t->ctx, in);       /* then the CSW says what happened */
		else if (r != MSC_XFER_OK) {
			reset_recovery(d);
			return MSC_EIO;
		}
		*got = n;
	}
	r = t->bulk(t->ctx, 1, csw, sizeof csw, &n);
	if (r == MSC_XFER_STALL) {                    /* one retry after clearing */
		t->clear_halt(t->ctx, 1);
		r = t->bulk(t->ctx, 1, csw, sizeof csw, &n);
	}
	if (gone(r))
		return MSC_GONE;
	if (r != MSC_XFER_OK || n != sizeof csw || get32le(csw) != CSW_SIG
	    || get32le(csw + 4) != tag || csw[12] > 2) {
		reset_recovery(d);
		return MSC_EIO;
	}
	if (!in && len) {
		/* what the drive took of a data-out phase is what its status says */
		uint32_t residue = get32le(csw + 8);
		*got = residue <= len ? len - residue : 0;
	}
	if (csw[12] == CSW_PASS)
		return MSC_OK;
	if (csw[12] == CSW_FAIL)
		return MSC_CHECK;
	reset_recovery(d);                            /* phase error */
	return MSC_EIO;
}

static int request_sense(msc_dev_t *d)
{
	const uint8_t cdb[6] = { 0x03, 0, 0, 0, 18, 0 };
	uint8_t s[18];
	uint32_t got;
	memset(s, 0, sizeof s);
	int r = bot_command(d, cdb, 6, 1, s, sizeof s, &got);
	if (r != MSC_OK)
		return r == MSC_CHECK ? MSC_EIO : r;
	if (got < 14)
		return MSC_EIO;
	d->sense = (uint32_t)(s[2] & 0x0f) << 16 | s[12] << 8 | s[13];
	return MSC_OK;
}

static int transient(uint32_t sense)
{
	switch (sense >> 16) {
	case 0x1: /* recovered error */
	case 0x3: /* medium error */
	case 0x4: /* hardware error */
	case 0xb: /* aborted command */
		return 1;
	default:
		return 0;
	}
}

/* A command with the usual recovery: a failed command fetches the sense;
 * unit attention (media changed, power on) is retried at once, a transient
 * error (medium, hardware, aborted) and a transfer error are retried; the
 * transfer error after the reset recovery. in = 0: data to the drive (a
 * WRITE(10) may be sent again: the same blocks get the same data). */
static int scsi_dir(msc_dev_t *d, const uint8_t *cdb, int cdb_len, int in, void *data, uint32_t len,
                    uint32_t *got, int attempts)
{
	int r = MSC_EIO;
	for (int attempt = 0; attempt < attempts; attempt++) {
		r = bot_command(d, cdb, cdb_len, in, data, len, got);
		if (r == MSC_OK || r == MSC_GONE)
			return r;
		if (r == MSC_CHECK) {
			int s = request_sense(d);
			if (s == MSC_GONE)
				return s;
			if (s == MSC_OK && ((d->sense >> 16) == KEY_UNIT_ATTENTION || transient(d->sense)))
				continue;
			return MSC_CHECK;
		}
	}
	return r == MSC_CHECK ? MSC_CHECK : MSC_EIO;
}

static int scsi(msc_dev_t *d, const uint8_t *cdb, int cdb_len, void *data, uint32_t len,
                uint32_t *got)
{
	return scsi_dir(d, cdb, cdb_len, 1, data, len, got, 4);
}

static void copy_text(char *dst, const uint8_t *src, int n)
{
	int len = 0;
	for (int i = 0; i < n; i++)
		dst[len++] = (src[i] >= 0x20 && src[i] < 0x7f) ? (char)src[i] : ' ';
	while (len && dst[len - 1] == ' ')
		len--;
	dst[len] = '\0';
}

/* TEST UNIT READY until the medium is ready: flash drives can take a few
 * seconds after power-up; a card reader without a card says "not present". */
static int wait_ready(msc_dev_t *d)
{
	const uint8_t cdb[6] = { 0x00, 0, 0, 0, 0, 0 };
	for (int i = 0; i < 100; i++) {
		uint32_t got;
		int r = bot_command(d, cdb, 6, 0, NULL, 0, &got);
		if (r == MSC_OK || r == MSC_GONE)
			return r;
		if (r == MSC_CHECK) {
			int s = request_sense(d);
			if (s == MSC_GONE)
				return s;
			if (s == MSC_OK && (d->sense >> 16) == KEY_NOT_READY
			    && ((d->sense >> 8) & 0xff) == ASC_MEDIUM_NOT_PRESENT)
				return MSC_NOMEDIA;
			if (s == MSC_OK && (d->sense >> 16) == KEY_UNIT_ATTENTION)
				continue;
		}
		d->t->sleep_ms(d->t->ctx, 50);
	}
	return MSC_EIO;
}

static int open_lun(msc_dev_t *d)
{
	uint8_t buf[36];
	uint32_t got;
	const uint8_t inquiry[6] = { 0x12, 0, 0, 0, sizeof buf, 0 };
	memset(buf, 0, sizeof buf);
	int r = scsi(d, inquiry, 6, buf, sizeof buf, &got);
	if (r != MSC_OK)
		return r == MSC_CHECK ? MSC_EIO : r;
	if (got < 36 || (buf[0] & 0x1f) != 0x00)  /* direct-access block device only */
		return MSC_UNSUPPORTED;
	copy_text(d->vendor, buf + 8, 8);
	copy_text(d->product, buf + 16, 16);

	r = wait_ready(d);
	if (r != MSC_OK)
		return r;

	const uint8_t capacity[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	uint8_t cap[8];
	r = scsi(d, capacity, 10, cap, sizeof cap, &got);
	if (r != MSC_OK || got != sizeof cap)
		return r == MSC_GONE ? r : MSC_EIO;
	uint32_t last = get32be(cap), bs = get32be(cap + 4);
	if (last == 0xffffffffu || bs < 512 || bs > 4096 || (bs & (bs - 1)))
		return MSC_UNSUPPORTED;
	d->blocks = last + 1;
	d->block_size = bs;
	d->max_blocks = MAX_XFER / bs;
	return MSC_OK;
}

int msc_init(msc_dev_t *d, const msc_transport_t *t)
{
	memset(d, 0, sizeof *d);
	d->t = t;
	if (!t->get_max_lun || t->get_max_lun(t->ctx, &d->max_lun) != 0 || d->max_lun > 15)
		d->max_lun = 0;  /* drives may stall the request: one LUN */
	int r = MSC_EIO;
	for (int lun = 0; lun <= d->max_lun; lun++) {  /* card readers: first slot with a card */
		d->lun = (uint8_t)lun;
		r = open_lun(d);
		if (r == MSC_OK || r == MSC_GONE)
			return r;
	}
	return r;
}

int msc_read(msc_dev_t *d, uint32_t lba, uint32_t count, void *buf)
{
	uint8_t *p = buf;
	if (!d->blocks || lba >= d->blocks || count > d->blocks - lba)
		return MSC_EIO;
	while (count) {
		uint32_t n = count > d->max_blocks ? d->max_blocks : count;
		uint8_t cdb[10] = { 0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16),
		                    (uint8_t)(lba >> 8), (uint8_t)lba, 0,
		                    (uint8_t)(n >> 8), (uint8_t)n, 0 };
		uint32_t len = n * d->block_size, got;
		int r = scsi(d, cdb, 10, p, len, &got);
		if (r != MSC_OK)
			return r == MSC_GONE ? r : MSC_EIO;
		if (got != len)
			return MSC_EIO;
		p += len;
		lba += n;
		count -= n;
	}
	return MSC_OK;
}

/* ---- writing ---- */

static void patience(msc_dev_t *d, unsigned ms)
{
	if (d->t->patience)
		d->t->patience(d->t->ctx, ms);
}

/* MODE SENSE(6), all pages, 192 bytes: what PC systems ask a USB drive for
 * its write-protect bit (byte 2, bit 7). Drives that fail the command are
 * taken as writable; a WRITE they refuse with DATA PROTECT says otherwise. */
int msc_write_protected(msc_dev_t *d)
{
	if (!d->blocks)
		return MSC_GONE;
	if (d->protect_known)
		return d->write_protected;
	uint8_t buf[192];
	uint32_t got = 0;
	const uint8_t cdb[6] = { 0x1a, 0, 0x3f, 0, sizeof buf, 0 };
	memset(buf, 0, sizeof buf);
	int r = scsi_dir(d, cdb, 6, 1, buf, sizeof buf, &got, 2);
	if (r == MSC_GONE)
		return r;
	d->protect_known = 1;
	if (r == MSC_OK && got >= 4 && (buf[2] & 0x80))
		d->write_protected = 1;
	return d->write_protected;
}

int msc_write(msc_dev_t *d, uint32_t lba, uint32_t count, const void *buf)
{
	const uint8_t *p = buf;
	int r = MSC_OK;
	if (!d->blocks || lba >= d->blocks || count > d->blocks - lba)
		return MSC_EIO;
	if (d->write_protected)
		return MSC_PROTECTED;
	patience(d, WRITE_PATIENCE_MS);
	while (count) {
		uint32_t n = count > d->max_blocks ? d->max_blocks : count;
		uint8_t cdb[10] = { 0x2a, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16),
		                    (uint8_t)(lba >> 8), (uint8_t)lba, 0,
		                    (uint8_t)(n >> 8), (uint8_t)n, 0 };
		uint32_t len = n * d->block_size, got = 0;
		/* (the transport copies the bytes out of p: never written to) */
		r = scsi_dir(d, cdb, 10, 0, (void *)(uintptr_t)p, len, &got, 3);
		if (r == MSC_CHECK && (d->sense >> 16) == KEY_DATA_PROTECT) {
			d->protect_known = d->write_protected = 1;
			r = MSC_PROTECTED;
		} else if (r == MSC_OK && got != len)
			r = MSC_EIO;
		else if (r != MSC_OK && r != MSC_GONE)
			r = MSC_EIO;
		if (r != MSC_OK)
			break;
		d->writes++;
		p += len;
		lba += n;
		count -= n;
	}
	patience(d, 0);
	return r;
}

int msc_sync(msc_dev_t *d)
{
	if (!d->blocks)
		return MSC_GONE;
	if (d->no_sync)
		return MSC_OK;
	const uint8_t cdb[10] = { 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	uint32_t got;
	patience(d, WRITE_PATIENCE_MS);
	int r = scsi_dir(d, cdb, 10, 0, NULL, 0, &got, 2);
	patience(d, 0);
	if (r == MSC_OK) {
		d->syncs++;
		return r;
	}
	if (r == MSC_GONE)
		return r;
	if (r == MSC_CHECK && (d->sense >> 16) == KEY_ILLEGAL_REQUEST) {
		d->no_sync = 1;        /* no such command: the drive writes as it goes */
		return MSC_OK;
	}
	return MSC_EIO;
}

const char *msc_strerror(int err)
{
	switch (err) {
	case MSC_OK: return "ok";
	case MSC_GONE: return "USB drive removed";
	case MSC_NOMEDIA: return "no card in the card reader";
	case MSC_UNSUPPORTED: return "not a supported USB drive";
	case MSC_PROTECTED: return "USB drive is write-protected";
	default: return "USB drive read error";
	}
}
