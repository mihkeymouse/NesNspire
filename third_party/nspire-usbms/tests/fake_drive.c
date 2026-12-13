/* A pretend USB flash drive for the PC tests: speaks Bulk-Only Transport and
 * the SCSI commands msc.c uses, serves blocks from a disk image, and can be
 * told to misbehave the way real drives do (see struct fake_faults). It is
 * also usbms_platform.h for the tests. */
#include "fake_drive.h"
#include "../usbms_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fake_faults fake;

/* fake_scratch: blocks written, by block number (NULL: as the image has it) */
static uint8_t **scratch;
static uint64_t scratch_blocks;
static uint32_t scratch_bs;
static int scratch_on;

void fake_scratch(int on)
{
	for (uint64_t i = 0; scratch && i < scratch_blocks; i++)
		free(scratch[i]);
	free(scratch);
	scratch = NULL;
	scratch_blocks = 0;
	scratch_on = on;
}

static struct {
	FILE *img;
	uint64_t img_bytes;
	uint32_t attach_id, attach_count;
	int registered;
	/* BOT state */
	enum { WAIT_CBW, DATA_IN, DATA_OUT, SEND_CSW } phase;
	uint32_t tag, residue;
	uint8_t status, lun;
	uint8_t data[64 * 1024];
	uint32_t data_len, data_pos;
	int stall_in, stall_out;
	uint8_t sense_key, asc, ascq;
	int ua_pending;
	uint32_t commands, reads, not_ready_left;
	/* a WRITE(10) whose data is still to come */
	uint32_t w_lba, w_blocks, w_expect, write_tries;
	int w_discard, protect, slow;
} f;

/* the calculator's transfer memory, as usbms_nspire.c takes and gives it back
 * (only counted here: the fake moves its data through f.data) */
#define XFER_MEM 65536u
static uint8_t *xfer_mem;

static void put32be(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put32le(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t get32le(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t get32be(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int has_media(void) { return !(fake.no_media_lun0 && f.lun == 0); }
static int protected(void) { return f.protect || fake.write_protect; }

static void check(uint8_t key, uint8_t asc, uint8_t ascq)
{
	f.status = 1;
	f.sense_key = key; f.asc = asc; f.ascq = ascq;
}

static void scsi(const uint8_t *cdb, uint32_t xfer_len)
{
	f.status = 0;
	f.data_len = 0;
	if (f.ua_pending && cdb[0] != 0x03 && cdb[0] != 0x12) {
		f.ua_pending = 0;
		check(6, 0x28, 0);          /* not ready to ready change */
		return;
	}
	switch (cdb[0]) {
	case 0x12: {                    /* INQUIRY */
		memset(f.data, 0, 36);
		f.data[0] = fake.device_type;
		f.data[1] = 0x80;          /* removable */
		f.data[4] = 31;
		memcpy(f.data + 8, "FakeCo  ", 8);
		memcpy(f.data + 16, "Pretend Drive   ", 16);
		f.data_len = 36;
		break;
	}
	case 0x00:                      /* TEST UNIT READY */
		if (!has_media())
			check(2, 0x3a, 0);
		else if (f.not_ready_left) {
			f.not_ready_left--;
			check(2, 0x04, 0x01);  /* becoming ready */
		}
		break;
	case 0x03:                      /* REQUEST SENSE */
		memset(f.data, 0, 18);
		f.data[0] = 0x70;
		f.data[2] = f.sense_key;
		f.data[7] = 10;
		f.data[12] = f.asc;
		f.data[13] = f.ascq;
		f.data_len = 18;
		f.sense_key = f.asc = f.ascq = 0;
		break;
	case 0x25: {                    /* READ CAPACITY(10) */
		if (!has_media()) { check(2, 0x3a, 0); break; }
		uint64_t blocks = f.img_bytes / fake.block_size;
		uint64_t last = fake.report_huge ? 0xffffffffu : blocks - 1;
		put32be(f.data, (uint32_t)last);
		put32be(f.data + 4, fake.block_size);
		f.data_len = 8;
		break;
	}
	case 0x28: {                    /* READ(10) */
		if (!has_media()) { check(2, 0x3a, 0); break; }
		uint32_t lba = get32be(cdb + 2), n = cdb[7] << 8 | cdb[8];
		uint64_t len = (uint64_t)n * fake.block_size;
		f.reads++;
		if (len > sizeof f.data || len != xfer_len
		    || (uint64_t)(lba + (uint64_t)n) * fake.block_size > f.img_bytes) {
			check(5, 0x21, 0);     /* LBA out of range */
			break;
		}
		fseek(f.img, (long)((uint64_t)lba * fake.block_size), SEEK_SET);
		if (fread(f.data, 1, len, f.img) != len) { check(3, 0x11, 0); break; }
		for (uint32_t i = 0; scratch && i < n; i++)
			if (lba + i < scratch_blocks && scratch[lba + i])
				memcpy(f.data + (size_t)i * fake.block_size, scratch[lba + i], fake.block_size);
		f.data_len = (uint32_t)len;
		fake.blocks_read += n;
		if (fake.medium_error_every && f.reads % fake.medium_error_every == 0) {
			f.data_len = 0;        /* fail this one: the retry succeeds */
			f.stall_in = 1;
			check(3, 0x11, 0);
		}
		break;
	}
	case 0x1a: {                    /* MODE SENSE(6) */
		if (fake.no_mode_sense) { check(5, 0x20, 0); break; }
		uint32_t n = cdb[4] < 4 ? cdb[4] : 4;
		memset(f.data, 0, 4);
		f.data[0] = 3;             /* mode data length: the header alone */
		f.data[2] = protected() ? 0x80 : 0;
		f.data_len = n;
		fake.mode_senses++;
		break;
	}
	case 0x2a: {                    /* WRITE(10): the data comes next */
		if (!has_media()) { check(2, 0x3a, 0); break; }
		uint32_t lba = get32be(cdb + 2), n = cdb[7] << 8 | cdb[8];
		uint64_t len = (uint64_t)n * fake.block_size;
		f.write_tries++;
		f.w_lba = lba; f.w_blocks = n; f.w_expect = (uint32_t)len; f.w_discard = 0;
		if (len > sizeof f.data || len != xfer_len
		    || (uint64_t)(lba + (uint64_t)n) * fake.block_size > f.img_bytes) {
			check(5, 0x21, 0);
			f.w_blocks = 0;
		} else if (protected()) {
			check(7, 0x27, 0);     /* write protected: the data phase is stalled */
			f.w_blocks = 0;
		} else if ((fake.write_fail_after && f.write_tries > fake.write_fail_after) ||
		           (fake.write_error_every && f.write_tries % fake.write_error_every == 0)) {
			check(3, 0x0c, 0);     /* write error: the data is taken and dropped */
			f.w_discard = 1;
		}
		f.slow = fake.slow_write_ms != 0;
		break;
	}
	case 0x35:                      /* SYNCHRONIZE CACHE(10) */
		if (fake.no_sync_cache) { fake.syncs_refused++; check(5, 0x20, 0); break; }
		if (!has_media()) { check(2, 0x3a, 0); break; }
		fflush(f.img);
		fake.syncs++;
		break;
	default:
		check(5, 0x20, 0);         /* invalid command */
	}
}

static void write_blocks(const uint8_t *data, uint32_t blocks)
{
	fake.blocks_written += blocks;
	if (scratch_on) {
		if (!scratch || scratch_bs != fake.block_size) {
			fake_scratch(1);
			scratch_blocks = f.img_bytes / fake.block_size;
			scratch_bs = fake.block_size;
			scratch = calloc(scratch_blocks ? scratch_blocks : 1, sizeof *scratch);
		}
		for (uint32_t i = 0; i < blocks && f.w_lba + i < scratch_blocks; i++) {
			uint8_t **b = &scratch[f.w_lba + i];
			if (!*b)
				*b = malloc(fake.block_size);
			memcpy(*b, data + (size_t)i * fake.block_size, fake.block_size);
		}
		return;
	}
	fseek(f.img, (long)((uint64_t)f.w_lba * fake.block_size), SEEK_SET);
	fwrite(data, fake.block_size, blocks, f.img);
	fflush(f.img);
}

static int bulk(int in, void *buf, uint32_t len, uint32_t *done)
{
	if (fake.gone_after && f.commands >= fake.gone_after) {
		/* pulled out as a WRITE's data goes: none of it written, or its first half */
		if (!in && f.phase == DATA_OUT && fake.torn_write && f.w_blocks && !f.w_discard && len == f.w_expect)
			write_blocks(buf, f.w_blocks / 2);
		fake_unplug();
		return MSC_XFER_GONE;
	}
	if (!in && f.phase == DATA_OUT) {
		if (f.stall_out)
			return MSC_XFER_STALL;
		if (len != f.w_expect) {
			f.stall_in = f.stall_out = 1;
			return MSC_XFER_STALL;
		}
		if (f.w_blocks && !f.w_discard) {
			write_blocks(buf, f.w_blocks);
			fake.writes++;
		}
		f.residue = 0;
		*done = len;
		f.phase = SEND_CSW;
		return MSC_XFER_OK;
	}
	if (!in) {
		if (f.stall_out)
			return MSC_XFER_STALL;
		if (f.phase != WAIT_CBW || len != 31 || get32le(buf) != 0x43425355u) {
			f.stall_in = f.stall_out = 1; /* invalid CBW: stall until reset */
			return MSC_XFER_STALL;
		}
		const uint8_t *cbw = buf;
		f.tag = get32le(cbw + 4);
		uint32_t xfer = get32le(cbw + 8);
		f.lun = cbw[13] & 0x0f;
		f.commands++;
		f.slow = 0;
		scsi(cbw + 15, xfer);
		f.data_pos = 0;
		f.residue = xfer - (f.data_len < xfer ? f.data_len : xfer);
		if (xfer && !(cbw[12] & 0x80)) {
			/* data to the drive: taken (and written, or dropped), or stalled when refused outright */
			f.phase = DATA_OUT;
			f.residue = xfer;
			if (f.status && !f.w_discard)
				f.stall_out = 1;
			*done = 31;
			return MSC_XFER_OK;
		}
		f.phase = xfer ? DATA_IN : SEND_CSW;
		if (f.status && xfer && !f.stall_in)
			f.stall_in = 1;         /* failed command with a data phase: stall it */
		*done = 31;
		return MSC_XFER_OK;
	}
	if (f.stall_in)
		return MSC_XFER_STALL;
	if (f.phase == DATA_IN) {
		uint32_t n = f.data_len - f.data_pos;
		if (n > len) n = len;
		memcpy(buf, f.data + f.data_pos, n);
		f.data_pos += n;
		*done = n;
		f.phase = SEND_CSW;
		return MSC_XFER_OK;
	}
	if (f.phase == SEND_CSW && len >= 13) {
		uint8_t *csw = buf;
		if (f.slow) {
			/* the drive sits on the write: the transport waits as long as it was told to */
			f.slow = 0;
			if (fake.slow_write_ms > (fake.patience_ms ? fake.patience_ms : 1500))
				return MSC_XFER_ERR;
		}
		put32le(csw, 0x53425355u);
		put32le(csw + 4, f.tag);
		put32le(csw + 8, f.residue);
		csw[12] = f.status;
		if (fake.phase_error_on && f.commands == fake.phase_error_on) {
			csw[12] = 2;
			fake.phase_error_on = 0;
		}
		if (fake.bad_tag_on && f.commands == fake.bad_tag_on) {
			put32le(csw + 4, f.tag + 1);
			fake.bad_tag_on = 0;
		}
		*done = 13;
		f.phase = WAIT_CBW;
		return MSC_XFER_OK;
	}
	return MSC_XFER_ERR;
}

static int fake_clear_halt(void *ctx, int in)
{
	(void)ctx;
	if (in) {
		f.stall_in = 0;
		if (f.phase == DATA_IN) f.phase = SEND_CSW;
	} else {
		f.stall_out = 0;
		if (f.phase == DATA_OUT) f.phase = SEND_CSW;
	}
	return f.attach_id ? 0 : -1;
}

static int fake_reset(void *ctx)
{
	(void)ctx;
	f.phase = WAIT_CBW;
	f.stall_in = f.stall_out = 0;
	return f.attach_id ? 0 : -1;
}

static int fake_get_max_lun(void *ctx, uint8_t *max_lun)
{
	(void)ctx;
	if (fake.stall_max_lun)
		return -1;
	*max_lun = fake.no_media_lun0 ? 1 : 0;
	return 0;
}

static void fake_sleep(void *ctx, int ms) { (void)ctx; fake.slept_ms += ms; }
static void fake_patience(void *ctx, unsigned ms) { (void)ctx; fake.patience_ms = ms; }

/* As the calculator's: the data goes through the transport's memory (taken
 * at a transfer when it wasn't before), so a transfer whose memory was given
 * back reads or writes freed memory (AddressSanitizer); and giving it back
 * while a transfer is in it is counted (fake.mem_in_flight). */
static int in_flight;
static int fake_bulk(void *ctx, int in, void *buf, uint32_t len, uint32_t *done)
{
	(void)ctx;
	*done = 0;
	if (!f.attach_id)
		return MSC_XFER_GONE;
	if (len > XFER_MEM || (!buf && len))
		return MSC_XFER_ERR;
	if (!xfer_mem && !(xfer_mem = malloc(XFER_MEM)))
		return MSC_XFER_ERR;
	uint8_t *m = xfer_mem;
	in_flight = 1;
	if (!in && len)
		memcpy(m, buf, len);
	int r = bulk(in, m, len, done);
	if (in && *done)
		memcpy(buf, m, *done);
	in_flight = 0;
	return r;
}

static const msc_transport_t transport = {
	NULL, fake_bulk, fake_clear_halt, fake_reset, fake_get_max_lun, fake_sleep, fake_patience,
};

int fake_plug(const char *image)
{
	fake_unplug();
	const char *env = getenv("USBMS_FAKE_PROTECT");
	f.protect = env && env[0] == '1';
	f.img = fopen(image, "r+b");
	if (!f.img) {
		f.img = fopen(image, "rb");
		f.protect = 1;
	}
	if (!f.img)
		return -1;
	fseek(f.img, 0, SEEK_END);
	f.img_bytes = (uint64_t)ftell(f.img);
	if (!fake.block_size)
		fake.block_size = 512;
	f.phase = WAIT_CBW;
	f.stall_in = f.stall_out = 0;
	f.ua_pending = fake.unit_attention;
	f.not_ready_left = fake.not_ready;
	f.commands = f.reads = 0;
	f.write_tries = 0;
	fake.patience_ms = 0;
	if (!f.registered)
		return 0;                   /* plugged before the driver: the OS won't offer it */
	f.attach_id = ++f.attach_count;
	return 0;
}

void fake_unplug(void)
{
	if (f.img)
		fclose(f.img);
	f.img = NULL;
	f.attach_id = 0;
}

uint32_t fake_commands(void) { return f.commands; }

int usbms_platform_start(void) { f.registered = 1; return 0; }
void usbms_platform_stop(void) { f.registered = 0; f.attach_id = 0; free(xfer_mem); xfer_mem = NULL; }
int usbms_platform_mem_take(void)
{
	if (f.attach_id && !xfer_mem && !(xfer_mem = malloc(XFER_MEM)))
		return -1;
	return 0;
}
void usbms_platform_mem_give_back(void)
{
	if (in_flight) {
		fake.mem_in_flight++;         /* (never: the memory stays) */
		return;
	}
	free(xfer_mem);
	xfer_mem = NULL;
}
size_t usbms_platform_mem_held(void) { return xfer_mem ? XFER_MEM : 0; }
uint32_t usbms_platform_attached(void) { return f.attach_id; }
int usbms_platform_owns_usb(void) { return f.attach_id != 0; }
const msc_transport_t *usbms_platform_transport(void) { return &transport; }
