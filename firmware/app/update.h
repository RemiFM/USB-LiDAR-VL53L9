/**
  * Firmware update over the normal USB connection (packets: protocol.h).
  *
  * The flash has two halves (banks). The firmware runs from one and writes the new
  * image to the other, so an update that is interrupted at any point leaves the
  * running firmware untouched. Only after the whole image has been checked are the
  * banks swapped (an option bit) and the chip reset.
  *
  * A new image is on trial until a host has talked to it, which proves that its USB
  * works and that it can be updated again. The trial runs under the watchdog. After
  * UPDATE_TRIAL_BOOTS starts without a host command, the old image is swapped back.
  * The trial's progress is kept in flash, so it survives unplugging.
  *
  * This file's logic has no hardware access (update_flash.h has) and is tested on a
  * computer: tests/run.sh.
  */
#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FIRMWARE_VERSION      "0.4.0"
#define UPDATE_BOARD          "USB-LiDAR-VL53L9"
#define UPDATE_TRIAL_BOOTS    3U

/* Call first in main(), before the clocks are set up: counts a trial start, and
   returns to the old image when the new one has used up its starts. */
void update_boot_check(void);

/* Restarts the watchdog if it runs. Call often. */
void update_watchdog(void);

/* A host sent something: the running image works, so the trial ends. */
void update_host_seen(void);

/* True while an update is being received: no streaming then. */
bool update_active(void);

/* The host closed the connection: an unfinished update is dropped. */
void update_host_gone(void);

/* Takes the next received byte. True if it belongs to an update packet, false if it
   is an ordinary command. Don't call while update_busy(). */
bool update_receive(uint8_t byte, uint32_t now_ms);

/* True while a complete packet waits for update_task(). */
bool update_busy(void);

/* Handles a received packet, from the main loop only. True when the new firmware is in
   place: send what is queued, then call update_restart(). */
bool update_task(void);
void update_restart(void);

/* Sends PKT_UPDATE_STATUS. Provided by the application. */
void update_send_status(const void *status, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* UPDATE_H */
