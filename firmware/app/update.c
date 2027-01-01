/**
  * Firmware update (see update.h).
  *
  * Each bank: image from offset 0, marks in the last page. Every mark is one flash
  * unit, which is either erased or written:
  *   MARK_TRIAL      written by the old firmware before the swap
  *   MARK_STARTS..   one is used up by each start during the trial
  *   MARK_CONFIRMED  written by the new firmware when a host talks to it
  * An image flashed with a debugger has no marks and is never on trial.
  */
#include <string.h>
#include "update.h"
#include "update_flash.h"
#include "crc32.h"
#include "protocol.h"

#define MARKS_OFFSET    (UPDATE_BANK_SIZE - UPDATE_PAGE_SIZE)
#define MARK_TRIAL      0U
#define MARK_STARTS     1U
#define MARK_CONFIRMED  (MARK_STARTS + UPDATE_TRIAL_BOOTS)

_Static_assert(PROTO_UPDATE_MAX_IMAGE == MARKS_OFFSET, "image space");
_Static_assert(PROTO_UPDATE_CHUNK % UPDATE_UNIT == 0U, "chunks are whole flash units");
_Static_assert(UPDATE_PAGE_SIZE % PROTO_UPDATE_CHUNK == 0U, "a chunk never crosses a page");

/* ------------------------------------------------------------------ image description
   Placed right after the vector table by the linker script. The device and the host
   look for it in the first IMAGE_INFO_SEARCH bytes of an update file. */
typedef struct
{
  char magic[8];
  char board[24];
  char version[16];
} image_info_t;

#define IMAGE_MAGIC        "PONCAFW1"
#define IMAGE_INFO_SEARCH  2048U

__attribute__((section(".fwinfo"), used, aligned(8)))
const image_info_t update_image_info =
{
  .magic = { 'P', 'O', 'N', 'C', 'A', 'F', 'W', '1' },   /* exactly 8, no terminator */
  .board = UPDATE_BOARD,
  .version = FIRMWARE_VERSION,
};

/* An update file ends with the CRC-32 of everything before it, so the CRC-32 over the
   whole file is this constant. */
#define CRC32_RESIDUE  0x2144DF1CU

/* ------------------------------------------------------------------ marks and trial */
static bool trial;
static bool watchdog;

static bool mark_is_set(update_bank_t bank, uint32_t mark)
{
  uint8_t unit[UPDATE_UNIT];
  if (!update_flash_read(bank, MARKS_OFFSET + mark * UPDATE_UNIT, unit, sizeof(unit)))
  {
    return true;   /* power was lost while it was being written */
  }
  for (uint32_t i = 0; i < sizeof(unit); i++)
  {
    if (unit[i] != 0xFFU)
    {
      return true;
    }
  }
  return false;
}

static bool mark_set(update_bank_t bank, uint32_t mark)
{
  uint8_t unit[UPDATE_UNIT];
  memset(unit, 0, sizeof(unit));
  return update_flash_write(bank, MARKS_OFFSET + mark * UPDATE_UNIT, unit, sizeof(unit));
}

/* ------------------------------------------------------------------ image checks */
static uint32_t get_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The other bank holds firmware for this board that can itself be updated. */
static bool other_image_fits(void)
{
  uint8_t unit[UPDATE_UNIT];
  if (!update_flash_read(BANK_OTHER, 0U, unit, sizeof(unit)))
  {
    return false;
  }
  uint32_t stack = get_u32(&unit[0]);
  uint32_t start = get_u32(&unit[4]);
  if (stack < 0x20000000U || stack > 0x20020000U || (start & 1U) == 0U ||
      start < UPDATE_IMAGE_ADDR || start >= UPDATE_IMAGE_ADDR + MARKS_OFFSET)
  {
    return false;
  }
  for (uint32_t at = 0; at < IMAGE_INFO_SEARCH; at += 8U)
  {
    image_info_t info;
    if (!update_flash_read(BANK_OTHER, at, (uint8_t *)&info, sizeof(info)))
    {
      return false;
    }
    if (memcmp(info.magic, IMAGE_MAGIC, sizeof(info.magic)) == 0)
    {
      return memcmp(info.board, update_image_info.board, sizeof(info.board)) == 0;
    }
  }
  return false;
}

static bool other_crc_ok(uint32_t size)
{
  uint8_t buf[256];
  uint32_t crc = CRC32_INIT;
  for (uint32_t at = 0; at < size; at += sizeof(buf))
  {
    uint32_t n = (size - at < sizeof(buf)) ? size - at : sizeof(buf);
    if (!update_flash_read(BANK_OTHER, at, buf, n))
    {
      return false;
    }
    crc = crc32_update(crc, buf, n);
  }
  return crc32_final(crc) == CRC32_RESIDUE;
}

/* ------------------------------------------------------------------ trial */
void update_boot_check(void)
{
  if (!update_flash_usable() || !mark_is_set(BANK_RUNNING, MARK_TRIAL) ||
      mark_is_set(BANK_RUNNING, MARK_CONFIRMED))
  {
    return;
  }

  trial = true;
  for (uint32_t i = 0; i < UPDATE_TRIAL_BOOTS; i++)
  {
    if (!mark_is_set(BANK_RUNNING, MARK_STARTS + i))
    {
      (void)mark_set(BANK_RUNNING, MARK_STARTS + i);
      watchdog = true;
      update_flash_watchdog_start();
      return;
    }
  }

  /* No host talked to this image in any of its starts: go back. */
  if (other_image_fits() && update_flash_swap())
  {
    update_flash_reset();
  }
  /* There is nothing to go back to: carry on with this image. */
}

void update_watchdog(void)
{
  if (watchdog)
  {
    update_flash_watchdog_feed();
  }
}

void update_host_seen(void)
{
  if (trial && mark_set(BANK_RUNNING, MARK_CONFIRMED))
  {
    trial = false;
  }
}

/* ------------------------------------------------------------------ receiving packets */
#define RX_MAX         (PROTO_HEADER_SIZE + 4U + PROTO_UPDATE_CHUNK + PROTO_CRC_SIZE)
#define RX_TIMEOUT_MS  500U

static uint8_t rx[RX_MAX];
static uint32_t rx_len;       /* bytes received */
static uint32_t rx_total;     /* bytes expected, once the header is in */
static uint32_t rx_last_ms;
static bool rx_complete;

static uint8_t state = UPDATE_IDLE;
static uint32_t image_size;
static uint32_t image_next;   /* bytes written so far */

bool update_active(void)
{
  return state != UPDATE_IDLE;
}

void update_host_gone(void)
{
  state = UPDATE_IDLE;
  rx_len = 0U;
  rx_complete = false;
}

bool update_busy(void)
{
  return rx_complete;
}

bool update_receive(uint8_t byte, uint32_t now_ms)
{
  if (rx_len > 0U && now_ms - rx_last_ms > RX_TIMEOUT_MS)
  {
    rx_len = 0U;   /* the rest never came; the host sends the packet again */
  }
  rx_last_ms = now_ms;

  if (rx_len == 0U && byte != PROTO_SYNC0)
  {
    return false;
  }
  if (rx_len == 1U && byte != PROTO_SYNC1)
  {
    rx_len = 0U;
    return true;
  }
  rx[rx_len++] = byte;

  if (rx_len == PROTO_HEADER_SIZE)
  {
    uint32_t payload = get_u32(&rx[16]);
    if (payload > RX_MAX - PROTO_HEADER_SIZE - PROTO_CRC_SIZE)
    {
      rx_len = 0U;
      return true;
    }
    rx_total = PROTO_HEADER_SIZE + payload + PROTO_CRC_SIZE;
  }
  if (rx_len > PROTO_HEADER_SIZE && rx_len == rx_total)
  {
    uint32_t crc = crc32_final(crc32_update(CRC32_INIT, rx, rx_total - PROTO_CRC_SIZE));
    rx_len = 0U;
    rx_complete = crc == get_u32(&rx[rx_total - PROTO_CRC_SIZE]);
  }
  return true;
}

/* ------------------------------------------------------------------ update steps */
static void send_status(uint8_t error)
{
  proto_update_status_t s = {
    .state = state,
    .error = error,
    .chunk = PROTO_UPDATE_CHUNK,
    .next = image_next,
    .size = image_size,
  };
  update_send_status(&s, sizeof(s));
}

static void stop(uint8_t error)
{
  state = UPDATE_IDLE;
  send_status(error);
}

static void on_begin(const uint8_t *payload, uint32_t len)
{
  image_next = 0U;
  image_size = len == 4U ? get_u32(payload) : 0U;
  if (image_size < IMAGE_INFO_SEARCH || image_size > MARKS_OFFSET)
  {
    stop(UPDATE_ERR_SIZE);
    return;
  }
  /* During a trial the other bank is what we fall back to. A host command ended it,
     unless that could not be written down. */
  if (!update_flash_usable() || trial)
  {
    stop(UPDATE_ERR_UNSUPPORTED);
    return;
  }
  if (!update_flash_erase_other(MARKS_OFFSET))
  {
    stop(UPDATE_ERR_FLASH);
    return;
  }
  state = UPDATE_RECEIVING;
  send_status(UPDATE_OK);
}

static void on_data(const uint8_t *payload, uint32_t len)
{
  if (state != UPDATE_RECEIVING)
  {
    send_status(UPDATE_ERR_ORDER);
    return;
  }
  uint32_t n = len > 4U ? len - 4U : 0U;
  uint32_t left = image_size - image_next;
  if (n == 0U || get_u32(payload) != image_next ||
      n != (left < PROTO_UPDATE_CHUNK ? left : PROTO_UPDATE_CHUNK))
  {
    /* Usually a packet sent twice because our answer was late: say what we need next. */
    send_status(UPDATE_OK);
    return;
  }

  static uint8_t chunk[PROTO_UPDATE_CHUNK];
  memset(chunk, 0xFF, sizeof(chunk));
  memcpy(chunk, &payload[4], n);
  uint32_t padded = (n + UPDATE_UNIT - 1U) / UPDATE_UNIT * UPDATE_UNIT;
  if ((image_next % UPDATE_PAGE_SIZE == 0U && !update_flash_erase_other(image_next)) ||
      !update_flash_write(BANK_OTHER, image_next, chunk, padded))
  {
    stop(UPDATE_ERR_FLASH);
    return;
  }
  image_next += n;
  send_status(UPDATE_OK);
}

static bool on_finish(void)
{
  if (state != UPDATE_RECEIVING || image_next != image_size)
  {
    send_status(UPDATE_ERR_ORDER);
    return false;
  }
  if (!other_crc_ok(image_size))
  {
    stop(UPDATE_ERR_CRC);
    return false;
  }
  if (!other_image_fits())
  {
    stop(UPDATE_ERR_IMAGE);
    return false;
  }
  if (!mark_set(BANK_OTHER, MARK_TRIAL) || !update_flash_swap())
  {
    stop(UPDATE_ERR_FLASH);
    return false;
  }
  state = UPDATE_RESTARTING;
  send_status(UPDATE_OK);
  return true;
}

bool update_task(void)
{
  if (!rx_complete)
  {
    return false;
  }
  const uint8_t *payload = &rx[PROTO_HEADER_SIZE];
  uint32_t len = rx_total - PROTO_HEADER_SIZE - PROTO_CRC_SIZE;
  bool restart = false;
  switch (rx[2])
  {
    case PKT_UPDATE_BEGIN:  on_begin(payload, len); break;
    case PKT_UPDATE_DATA:   on_data(payload, len); break;
    case PKT_UPDATE_FINISH: restart = on_finish(); break;
    case PKT_UPDATE_CANCEL: stop(UPDATE_OK); break;
    default:                break;
  }
  rx_complete = false;
  return restart;
}

void update_restart(void)
{
  update_flash_reset();
}
