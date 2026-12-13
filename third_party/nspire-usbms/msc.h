/* USB mass storage, Bulk-Only Transport + the SCSI commands a flash drive or
 * card reader needs (INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY,
 * READ(10); and for writing WRITE(10), SYNCHRONIZE CACHE(10) and one MODE
 * SENSE(6) for the write-protect switch). Portable C: the USB side is a
 * transport of callbacks (the calculator's is in usbms_nspire.c, the PC tests
 * use a fake device). */
#ifndef NSPIRE_USBMS_MSC_H
#define NSPIRE_USBMS_MSC_H

#include <stdint.h>

/* transport results */
enum { MSC_XFER_OK = 0, MSC_XFER_STALL, MSC_XFER_ERR, MSC_XFER_GONE };

typedef struct {
	void *ctx;
	/* One bulk transfer, in = 1 device-to-host. *done = bytes moved (a short
	 * IN transfer is MSC_XFER_OK with *done < len). */
	int (*bulk)(void *ctx, int in, void *buf, uint32_t len, uint32_t *done);
	int (*clear_halt)(void *ctx, int in);      /* CLEAR_FEATURE(ENDPOINT_HALT) */
	int (*reset)(void *ctx);                   /* Bulk-Only Mass Storage Reset */
	int (*get_max_lun)(void *ctx, uint8_t *max_lun); /* 0 = ok; many drives stall it */
	void (*sleep_ms)(void *ctx, int ms);
	/* Optional (may be NULL): how long the transfers that follow may take
	 * before the transport gives up on them, 0 = its usual limit. A flash
	 * drive can sit on a WRITE or a SYNCHRONIZE CACHE for seconds. */
	void (*patience)(void *ctx, unsigned ms);
} msc_transport_t;

/* msc_* results */
enum {
	MSC_OK = 0,
	MSC_EIO = -1,       /* transfer or protocol error that retries didn't cure */
	MSC_GONE = -2,      /* the device was unplugged */
	MSC_NOMEDIA = -3,   /* card reader with no card */
	MSC_UNSUPPORTED = -4, /* not a disk, odd block size, or over 2 TB */
	MSC_CHECK = -5,     /* internal: command failed, sense data available */
	MSC_PROTECTED = -6, /* the medium is write-protected */
};

typedef struct {
	const msc_transport_t *t;
	uint32_t tag;
	uint8_t lun, max_lun;
	uint32_t block_size;   /* bytes, 512..4096 */
	uint32_t blocks;       /* number of blocks */
	uint32_t max_blocks;   /* blocks per READ(10) command */
	uint32_t sense;        /* last sense: key << 16 | ASC << 8 | ASCQ */
	uint32_t commands, resets; /* counters for tests and the status screen */
	char vendor[9], product[17];
	uint8_t protect_known;  /* msc_write_protected() asked the drive */
	uint8_t write_protected;/* its answer, or a WRITE refused with DATA PROTECT */
	uint8_t no_sync;        /* the drive has no SYNCHRONIZE CACHE: not sent again */
	uint32_t writes, syncs; /* WRITE(10) and SYNCHRONIZE CACHE commands that passed */
} msc_dev_t;

int msc_init(msc_dev_t *d, const msc_transport_t *t); /* finds a LUN with media */
int msc_read(msc_dev_t *d, uint32_t lba, uint32_t count, void *buf);
/* Writing. Nothing here is sent to a drive that is only read.
 * msc_write_protected: 1 protected, 0 not (also when the drive can't say:
 * a WRITE then tells), < 0 MSC_GONE. Asks the drive once.
 * msc_write: MSC_OK, MSC_PROTECTED, MSC_GONE or MSC_EIO; blocks that a failed
 * call covered may hold the old data, the new, or a mix.
 * msc_sync: the drive's own cache to its medium; MSC_OK also for a drive
 * without the command. */
int msc_write_protected(msc_dev_t *d);
int msc_write(msc_dev_t *d, uint32_t lba, uint32_t count, const void *buf);
int msc_sync(msc_dev_t *d);
const char *msc_strerror(int err);

#endif
