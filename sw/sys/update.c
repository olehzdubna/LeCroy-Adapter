/*
 * µSD mount, FTP upload and image install for in-place updates. See update.h.
 */
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <bsp/bootcard.h>
#include <rtems.h>
#include <rtems/bdpart.h>
#include <rtems/blkdev.h>
#include <rtems/dosfs.h>
#include <rtems/ftpd.h>
#include <rtems/libio.h>
#include <zlib.h>

#include "update.h"

#define SD_DISK		"/dev/mmcsd0"
#define SD_PART1	"/dev/mmcsd01"

#define IMG		SD_MOUNT "/rtems.img"
#define IMG_NEW		SD_MOUNT "/rtems.new"
#define IMG_OLD		SD_MOUNT "/rtems.old"
#define DTB		SD_MOUNT "/am335x-boneblack.dtb"
#define DTB_NEW		SD_MOUNT "/am335x-boneblack.dtb.new"
#define DTB_OLD		SD_MOUNT "/am335x-boneblack.dtb.old"

#define UIMAGE_MAGIC	0x27051956u
#define FDT_MAGIC	0xd00dfeedu
#define IMG_MAX		(16u << 20)

static bool sd_mounted, sd_registered, ftpd_started;

static int update_ftpd_start(void);

bool sd_is_mounted(void)
{
	return sd_mounted;
}

int sd_mount(void)
{
	struct stat st;
	rtems_status_code sc;
	int i;

	if (sd_mounted)
		return 0;
	/* libbsd attaches the card in the background after rtems_bsd_initialize() */
	for (i = 0; stat(SD_DISK, &st) != 0; i++) {
		if (i == 50) {
			printf("sd: no %s\n", SD_DISK);
			return -1;
		}
		rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(100));
	}
	if (!sd_registered) {
		sc = rtems_bdpart_register_from_disk(SD_DISK);
		if (sc != RTEMS_SUCCESSFUL) {
			printf("sd: partitions: %s\n", rtems_status_text(sc));
			return -1;
		}
		sd_registered = true;
	}
	if (mkdir(SD_MOUNT, 0755) != 0 && errno != EEXIST)
		return -1;
	if (mount(SD_PART1, SD_MOUNT, RTEMS_FILESYSTEM_TYPE_DOSFS, RTEMS_FILESYSTEM_READ_WRITE, NULL) != 0) {
		printf("sd: mount %s: %s\n", SD_PART1, strerror(errno));
		return -1;
	}
	sd_mounted = true;
	if (!ftpd_started && update_ftpd_start() == 0)
		ftpd_started = true;
	printf("sd: %s mounted%s\n", SD_MOUNT, ftpd_started ? ", FTP on port 21" : "");
	return 0;
}

int sd_flush(void)
{
	int fd, rv;

	if (!sd_mounted)
		return 0;
	sync();
	fd = open(SD_PART1, O_RDWR);
	if (fd < 0)
		return -1;
	rv = ioctl(fd, RTEMS_BLKIO_SYNCDEV);
	close(fd);
	return rv;
}

int sd_unmount(void)
{
	if (!sd_mounted)
		return 0;
	sd_flush();
	if (unmount(SD_MOUNT) != 0) {
		printf("sd: unmount: %s\n", strerror(errno));
		return -1;
	}
	sd_mounted = false;
	return 0;
}

static int update_ftpd_start(void)
{
	static struct rtems_ftpd_configuration cfg = {
		.priority = 120,
		.max_hook_filesize = 0,
		.port = 21,
		.hooks = NULL,
		/*
		 * Not SD_MOUNT: the session tasks keep their root for good, and RTEMS' unmount() waits for every
		 * user, so a /sd root made every unmount (and the old reboot path) block forever.
		 */
		.root = "/",
		.tasks_count = 2,
		.idle = 120,
		.access = 0,
		.login = NULL,
		.verbose = false,
	};
	rtems_status_code sc;

	sc = rtems_ftpd_start(&cfg);
	if (sc != RTEMS_SUCCESSFUL) {
		printf("ftpd: %s\n", rtems_status_text(sc));
		return -1;
	}
	return 0;
}

static uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int read_file(const char *path, uint8_t **buf, size_t *len)
{
	struct stat st;
	ssize_t n;
	int fd;

	if (stat(path, &st) != 0 || st.st_size <= 0 || (size_t)st.st_size > IMG_MAX)
		return -1;
	*buf = malloc((size_t)st.st_size);
	if (*buf == NULL)
		return -1;
	fd = open(path, O_RDONLY);
	n = fd >= 0 ? read(fd, *buf, (size_t)st.st_size) : -1;
	if (fd >= 0)
		close(fd);
	if (n != st.st_size) {
		free(*buf);
		return -1;
	}
	*len = (size_t)n;
	return 0;
}

/* The checks U-Boot's bootm makes: magic, header CRC, data size and data CRC. */
static int check_uimage(const uint8_t *p, size_t len)
{
	uint8_t hdr[64];
	uint32_t size;

	if (len < 64 || be32(p) != UIMAGE_MAGIC) {
		printf("update: not a uImage\n");
		return -1;
	}
	memcpy(hdr, p, 64);
	memset(hdr + 4, 0, 4);
	if (crc32(0, hdr, 64) != be32(p + 4)) {
		printf("update: header CRC wrong\n");
		return -1;
	}
	size = be32(p + 12);
	if (64 + (size_t)size != len) {
		printf("update: size %u, file %u bytes: incomplete upload?\n", (unsigned)size, (unsigned)len);
		return -1;
	}
	if (crc32(0, p + 64, size) != be32(p + 24)) {
		printf("update: data CRC wrong\n");
		return -1;
	}
	printf("update: %s: \"%.32s\", %u bytes, CRCs OK\n", IMG_NEW, (const char *)p + 32, (unsigned)size);
	return 0;
}

/* cur -> old, new -> cur. A missing cur is fine (first install). */
static int swap_in(const char *cur, const char *new, const char *old)
{
	unlink(old);
	if (rename(cur, old) != 0 && errno != ENOENT) {
		printf("update: rename %s: %s\n", cur, strerror(errno));
		return -1;
	}
	if (rename(new, cur) != 0) {
		printf("update: rename %s: %s\n", new, strerror(errno));
		rename(old, cur);
		return -1;
	}
	return 0;
}

int update_install(void)
{
	struct stat st;
	uint8_t *buf;
	size_t len;
	int rv;

	if (sd_mount() != 0)
		return -1;
	if (read_file(IMG_NEW, &buf, &len) != 0) {
		printf("update: no %s\n", IMG_NEW);
		return -1;
	}
	rv = check_uimage(buf, len);
	free(buf);
	if (rv != 0)
		return -1;

	if (stat(DTB_NEW, &st) == 0) {
		if (read_file(DTB_NEW, &buf, &len) != 0 || len < 4 || be32(buf) != FDT_MAGIC) {
			printf("update: %s is not a DTB\n", DTB_NEW);
			if (len >= 4)
				free(buf);
			return -1;
		}
		free(buf);
		if (swap_in(DTB, DTB_NEW, DTB_OLD) != 0)
			return -1;
		printf("update: DTB installed (old one kept as %s)\n", DTB_OLD);
	}
	if (swap_in(IMG, IMG_NEW, IMG_OLD) != 0)
		return -1;
	if (sd_flush() != 0) {
		printf("update: flushing the card failed\n");
		return -1;
	}
	printf("update: installed, old image kept as %s. 'reboot' to start it\n", IMG_OLD);
	return 0;
}

/*
 * AM335x PRM_DEVICE (TRM 8.1.12.2): in PRM_RSTCTRL, bit 0 is the global warm software reset, which bsp_reset() uses,
 * and bit 1 the global cold software reset. PRM_RSTST collects the sources of the resets since it was last
 * cleared; writing 1 clears a bit.
 */
#define PRM_RSTCTRL		(*(volatile uint32_t *)0x44E00F00u)
#define PRM_RSTST		(*(volatile uint32_t *)0x44E00F08u)
#define RST_GLOBAL_COLD_SW	0x2u
#define REBOOT_SETTLE_MS	2000

static uint32_t reset_cause;
static bool reboot_cold = true;

void update_reset_cause_init(void)
{
	reset_cause = PRM_RSTST;
	PRM_RSTST = reset_cause;	/* so the next boot sees only its own resets */
}

uint32_t update_reset_cause(void)
{
	return reset_cause;
}

static void board_reset(void)
{
	if (reboot_cold) {
		rtems_interrupt_level level;

		rtems_interrupt_local_disable(level);
		(void)level;
		PRM_RSTCTRL = RST_GLOBAL_COLD_SW;
		for (;;)
			;
	}
	bsp_reset(RTEMS_FATAL_SOURCE_APPLICATION, 0);
}

static void reboot_task(rtems_task_argument arg)
{
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS((uint32_t)arg));
	if (sd_flush() != 0)
		printk("reboot: flushing %s failed\n", SD_PART1);
	/* let the card finish what the flush started before the reset. It doesn't cure the ROM failing on the card
	 * afterwards (docs/17 §4.7), but it costs only the 2 s */
	rtems_task_wake_after(RTEMS_MILLISECONDS_TO_TICKS(REBOOT_SETTLE_MS));
	printk("reboot (%s software reset)\n", reboot_cold ? "cold" : "warm");
	board_reset();
}

void update_reboot(unsigned delay_ms, bool cold)
{
	rtems_id id;

	reboot_cold = cold;
	if (rtems_task_create(rtems_build_name('R', 'B', 'O', 'T'), 10, RTEMS_MINIMUM_STACK_SIZE * 2,
	    RTEMS_DEFAULT_MODES, RTEMS_DEFAULT_ATTRIBUTES, &id) == RTEMS_SUCCESSFUL)
		rtems_task_start(id, reboot_task, delay_ms);
	else
		board_reset();
}
