/*
 * In-place firmware update over the network, without taking the µSD out (docs/17 §4.5).
 *
 *   host:  make deploy           -> "sd mount", uImage, curl -T to ftp://<bbb>/sd/rtems.new, "update", "reboot"
 *   BBB:   sd mount: /sd = the µSD FAT partition (the one U-Boot boots from), plus the FTP server (root /).
 *          Only on demand: the card is not touched at boot (a boot-time mount crashed the BBB inside the scope,
 *          2026-11-14, cause not yet known)
 *          update: check /sd/rtems.new (uImage header and data CRC), keep rtems.img as rtems.old, install
 *          reboot: flush the card's block cache (no unmount: it waits for all file users), warm reset
 *
 * If a new image does not come up, boot the old one from the U-Boot prompt:
 *   load mmc 0:1 0x82000000 rtems.old; load mmc 0:1 0x88000000 am335x-boneblack.dtb; bootm 0x82000000 - 0x88000000
 */
#ifndef SYS_UPDATE_H
#define SYS_UPDATE_H

#include <stdbool.h>

#define SD_MOUNT	"/sd"

/*
 * Wait for libbsd's mmcsd0, register its partitions, mount partition 1 (FAT) at /sd, start the FTP server
 * (port 21, root /, no login: lab LAN only). Does nothing if already mounted. 0 or -1.
 */
int sd_mount(void);

/* Flush and unmount /sd; blocks while a file there is open (an FTP transfer). 0 or -1. */
int sd_unmount(void);

bool sd_is_mounted(void);

/* Write the block cache of the card's partition; unlike unmount() this never waits for file users. 0 or -1. */
int sd_flush(void);

/* Mount /sd if needed, verify /sd/rtems.new (and am335x-boneblack.dtb.new if present), install them. 0 or -1. */
int update_install(void);

/* Flush the card and reset the BBB after delay_ms, from a separate task, so the caller can still reply. */
void update_reboot(unsigned delay_ms);

#endif
