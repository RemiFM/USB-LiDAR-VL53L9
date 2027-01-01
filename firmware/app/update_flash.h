/**
  * Flash access for update.c. "Other" is the bank the firmware does not run from.
  * Offsets count from the start of a bank.
  */
#ifndef UPDATE_FLASH_H
#define UPDATE_FLASH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UPDATE_BANK_SIZE     0x40000U   /* 256 KB */
#define UPDATE_PAGE_SIZE     0x2000U    /* 8 KB, the smallest erase */
#define UPDATE_UNIT          16U        /* the smallest write; each can be written once per erase */
#define UPDATE_IMAGE_ADDR    0x08000000U /* where the running bank always appears */

typedef enum { BANK_RUNNING = 0, BANK_OTHER = 1 } update_bank_t;

/* False if this chip or its settings cannot swap banks. */
bool update_flash_usable(void);

/* Erases the page that contains offset, in the other bank. */
bool update_flash_erase_other(uint32_t offset);

/* Writes whole units. */
bool update_flash_write(update_bank_t bank, uint32_t offset, const uint8_t *data, uint32_t len);

/* False if the content is damaged (half-written units read as an ECC error). */
bool update_flash_read(update_bank_t bank, uint32_t offset, uint8_t *data, uint32_t len);

/* Makes the other bank the one that starts after the next reset. */
bool update_flash_swap(void);

void update_flash_reset(void);

/* Starts the watchdog (about 8 s). It cannot be stopped again, only fed. */
void update_flash_watchdog_start(void);
void update_flash_watchdog_feed(void);

/* Lets the BOOT0 pin (TP1) start the chip's built-in USB bootloader, for a board whose
   firmware doesn't start at all. New chips ignore the pin. Does nothing unless the board
   has the resistor that keeps the pin low. True if the pin works, from the next power-up. */
bool update_flash_enable_boot_pin(void);

#ifdef __cplusplus
}
#endif

#endif /* UPDATE_FLASH_H */
