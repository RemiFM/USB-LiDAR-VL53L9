/**
  * Tests app/update.c on a computer, with a simulated flash that loses power at every
  * possible moment. Run with tests/run.sh.
  */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include "../app/update.c"

#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

/* ------------------------------------------------------------------ simulated chip */
static uint8_t flash[2][UPDATE_BANK_SIZE];
static uint8_t written[2][UPDATE_BANK_SIZE / UPDATE_UNIT];   /* 0 erased, 1 written, 2 damaged */
static int active_bank, next_bank;
static bool usable = true, flash_broken, watchdog_on;
static jmp_buf power;
static long power_left = -1;   /* flash operations until the power fails, -1 = never */
enum { POWER_LOST = 1, WAS_RESET = 2 };

static int physical(update_bank_t bank) { return bank == BANK_RUNNING ? active_bank : !active_bank; }

/* True if the power fails during this operation. */
static bool fails_now(void) { return power_left >= 0 && power_left-- == 0; }

bool update_flash_usable(void) { return usable; }

bool update_flash_erase_other(uint32_t offset)
{
  int b = physical(BANK_OTHER);
  uint32_t page = offset / UPDATE_PAGE_SIZE * UPDATE_PAGE_SIZE;
  CHECK(page < UPDATE_BANK_SIZE);
  if (flash_broken) return false;
  bool cut = fails_now();
  memset(&flash[b][page], 0xFF, UPDATE_PAGE_SIZE);
  memset(&written[b][page / UPDATE_UNIT], cut ? 2 : 0, UPDATE_PAGE_SIZE / UPDATE_UNIT);
  if (cut) longjmp(power, POWER_LOST);
  return true;
}

bool update_flash_write(update_bank_t bank, uint32_t offset, const uint8_t *data, uint32_t len)
{
  int b = physical(bank);
  CHECK(offset % UPDATE_UNIT == 0 && len % UPDATE_UNIT == 0 && offset + len <= UPDATE_BANK_SIZE);
  CHECK(bank == BANK_OTHER || offset >= MARKS_OFFSET);   /* never the running image */
  for (uint32_t at = 0; at < len; at += UPDATE_UNIT)
  {
    uint8_t *w = &written[b][(offset + at) / UPDATE_UNIT];
    CHECK(*w == 0);   /* once per erase */
    bool cut = fails_now();
    memcpy(&flash[b][offset + at], data + at, UPDATE_UNIT);
    *w = cut ? 2 : 1;
    if (cut) longjmp(power, POWER_LOST);
  }
  return true;
}

bool update_flash_read(update_bank_t bank, uint32_t offset, uint8_t *data, uint32_t len)
{
  int b = physical(bank);
  bool ok = true;
  for (uint32_t i = 0; i < len; i++)
  {
    data[i] = flash[b][offset + i];
    ok = ok && written[b][(offset + i) / UPDATE_UNIT] != 2;
  }
  return ok;
}

bool update_flash_swap(void)
{
  if (fails_now()) longjmp(power, POWER_LOST);   /* ST: the old option bytes stay */
  next_bank = !active_bank;
  return true;
}

void update_flash_reset(void) { longjmp(power, WAS_RESET); }
void update_flash_watchdog_start(void) { watchdog_on = true; }
void update_flash_watchdog_feed(void) { CHECK(watchdog_on); }

static proto_update_status_t last;
static uint32_t answers;
void update_send_status(const void *status, uint32_t len)
{
  CHECK(len == sizeof(last));
  memcpy(&last, status, len);
  answers++;
}

/* What a reset does. */
static void restart(void)
{
  active_bank = next_bank;
  trial = watchdog = watchdog_on = rx_complete = false;
  rx_len = rx_total = image_size = image_next = 0;
  state = UPDATE_IDLE;
}

/* Starts the chip until an image stays running. Returns that image's tag. */
static char boot(void)
{
  for (;;)
  {
    restart();
    if (setjmp(power) == 0)
    {
      update_boot_check();
      return (char)flash[active_bank][1000];
    }
  }
}

/* ------------------------------------------------------------------ host */
static uint8_t file[60000];

static uint32_t make_file(char tag, uint32_t size, const char *board)
{
  for (uint32_t i = 0; i < size; i++) file[i] = (uint8_t)(i * 7 + i / 255);
  uint32_t vectors[2] = { 0x20010000U, 0x08000401U };
  memcpy(file, vectors, sizeof(vectors));
  image_info_t info = { .magic = { 'P', 'O', 'N', 'C', 'A', 'F', 'W', '1' }, .version = "9.9" };
  strcpy(info.board, board);
  memcpy(&file[0x188], &info, sizeof(info));
  file[1000] = (uint8_t)tag;
  uint32_t crc = crc32_final(crc32_update(CRC32_INIT, file, size - 4U));
  for (int i = 0; i < 4; i++) file[size - 4U + (uint32_t)i] = (uint8_t)(crc >> (8 * i));
  return size;
}

static uint32_t clock_ms;

static uint32_t packet(uint8_t *p, uint8_t type, const void *payload, uint32_t len)
{
  memset(p, 0, PROTO_HEADER_SIZE);
  p[0] = PROTO_SYNC0; p[1] = PROTO_SYNC1; p[2] = type; p[3] = PROTO_VERSION;
  for (int i = 0; i < 4; i++) p[16 + i] = (uint8_t)(len >> (8 * i));
  if (len) memcpy(&p[PROTO_HEADER_SIZE], payload, len);
  uint32_t crc = crc32_final(crc32_update(CRC32_INIT, p, PROTO_HEADER_SIZE + len));
  for (int i = 0; i < 4; i++) p[PROTO_HEADER_SIZE + len + (uint32_t)i] = (uint8_t)(crc >> (8 * i));
  return PROTO_HEADER_SIZE + len + PROTO_CRC_SIZE;
}

static bool send(uint8_t type, const void *payload, uint32_t len)
{
  uint8_t p[2000];
  uint32_t n = packet(p, type, payload, len);
  for (uint32_t i = 0; i < n; i++)
  {
    CHECK(!update_busy());
    update_host_seen();
    CHECK(update_receive(p[i], clock_ms));
  }
  CHECK(update_busy());
  return update_task();
}

static void begin_update(uint32_t size) { (void)send(PKT_UPDATE_BEGIN, &size, 4U); }

static void send_data(uint32_t offset, uint32_t size)
{
  uint8_t d[4U + PROTO_UPDATE_CHUNK];
  uint32_t n = size - offset < PROTO_UPDATE_CHUNK ? size - offset : PROTO_UPDATE_CHUNK;
  memcpy(d, &offset, 4U);
  memcpy(&d[4], &file[offset], n);
  CHECK(!send(PKT_UPDATE_DATA, d, 4U + n));
}

static void send_all(uint32_t size)
{
  while (last.next < size)
  {
    uint32_t before = last.next;
    send_data(before, size);
    CHECK(last.error == UPDATE_OK && last.next > before);
  }
}

static void update(uint32_t size)
{
  begin_update(size);
  CHECK(last.state == UPDATE_RECEIVING && last.error == UPDATE_OK && last.next == 0 && last.size == size);
  send_all(size);
  CHECK(send(PKT_UPDATE_FINISH, NULL, 0U));
  CHECK(last.state == UPDATE_RESTARTING && last.error == UPDATE_OK);
}

/* A board flashed with a debugger: image A, no marks. */
static void fresh_board(void)
{
  memset(flash, 0xFF, sizeof(flash));
  memset(written, 0, sizeof(written));
  active_bank = next_bank = 0;
  power_left = -1;
  uint32_t size = make_file('A', 50000U, UPDATE_BOARD);
  memcpy(flash[0], file, size);
  memset(written[0], 1, (size + UPDATE_UNIT - 1U) / UPDATE_UNIT);
  CHECK(boot() == 'A' && !watchdog_on);
}

/* ------------------------------------------------------------------ tests */
static void test_updates_in_a_row(void)
{
  fresh_board();
  const uint32_t sizes[] = { 40001U, 2048U, 57344U, 50000U };
  for (int i = 0; i < 4; i++)
  {
    char tag = (char)('B' + i);
    uint32_t size = make_file(tag, sizes[i], UPDATE_BOARD);
    update(size);
    CHECK(boot() == tag && watchdog_on);
    CHECK(memcmp(flash[active_bank], file, size) == 0);
    update_host_seen();
    for (int n = 0; n < 6; n++) CHECK(boot() == tag && !watchdog_on);
  }
}

static void test_bad_firmware_is_rolled_back(void)
{
  fresh_board();
  update(make_file('B', 40000U, UPDATE_BOARD));
  for (uint32_t i = 0; i < UPDATE_TRIAL_BOOTS; i++) CHECK(boot() == 'B' && watchdog_on);
  for (int n = 0; n < 6; n++) CHECK(boot() == 'A' && !watchdog_on);
  /* and the old one can be updated again */
  update(make_file('C', 40000U, UPDATE_BOARD));
  CHECK(boot() == 'C');
  update_host_seen();
  for (int n = 0; n < 6; n++) CHECK(boot() == 'C');
}

static void test_refused_files(void)
{
  fresh_board();
  begin_update(0U);               CHECK(last.error == UPDATE_ERR_SIZE);
  begin_update(MARKS_OFFSET + 1); CHECK(last.error == UPDATE_ERR_SIZE);
  uint32_t size = make_file('B', 40000U, "another board");
  begin_update(size); send_all(size);
  CHECK(!send(PKT_UPDATE_FINISH, NULL, 0U) && last.error == UPDATE_ERR_IMAGE && !update_active());
  size = make_file('B', 40000U, UPDATE_BOARD);
  file[20000] ^= 1;
  begin_update(size); send_all(size);
  CHECK(!send(PKT_UPDATE_FINISH, NULL, 0U) && last.error == UPDATE_ERR_CRC);
  size = make_file('B', 40000U, UPDATE_BOARD) - 1000U;   /* cut off */
  begin_update(size); send_all(size);
  CHECK(!send(PKT_UPDATE_FINISH, NULL, 0U) && last.error == UPDATE_ERR_CRC);
  begin_update(size);
  CHECK(!send(PKT_UPDATE_FINISH, NULL, 0U) && last.error == UPDATE_ERR_ORDER && last.next == 0);
  CHECK(!send(PKT_UPDATE_CANCEL, NULL, 0U) && !update_active());
  send_data(0U, size);
  CHECK(last.error == UPDATE_ERR_ORDER);
  flash_broken = true;
  begin_update(size);             CHECK(last.error == UPDATE_ERR_FLASH && !update_active());
  flash_broken = false;
  usable = false;
  begin_update(size);             CHECK(last.error == UPDATE_ERR_UNSUPPORTED);
  usable = true;
  CHECK(boot() == 'A');
}

static void test_bad_connection(void)
{
  fresh_board();
  uint32_t size = make_file('B', 40000U, UPDATE_BOARD);
  begin_update(size);
  send_data(0U, size);
  send_data(0U, size);   /* the same again */
  CHECK(last.error == UPDATE_OK && last.next == 1024U);
  send_data(4096U, size);   /* too far ahead */
  CHECK(last.error == UPDATE_OK && last.next == 1024U);

  /* a damaged packet gets no answer */
  uint8_t p[2000];
  uint32_t offset = 1024U, before = answers;
  uint32_t n = packet(p, PKT_UPDATE_DATA, &offset, 4U);
  p[22] ^= 1;
  for (uint32_t i = 0; i < n; i++) CHECK(update_receive(p[i], clock_ms));
  CHECK(!update_busy() && !update_task() && answers == before);
  /* half a packet, then a pause */
  for (uint32_t i = 0; i < 15; i++) CHECK(update_receive(p[i], clock_ms));
  clock_ms += 1000U;
  CHECK(!update_receive('V', clock_ms));
  /* a length that cannot be right */
  (void)packet(p, PKT_UPDATE_DATA, &offset, 4U);
  p[18] = 0xFF;
  for (uint32_t i = 0; i < PROTO_HEADER_SIZE; i++) CHECK(update_receive(p[i], clock_ms));
  CHECK(!update_receive('V', clock_ms));

  send_all(size);
  CHECK(send(PKT_UPDATE_FINISH, NULL, 0U));
  CHECK(boot() == 'B');

  /* the host goes away halfway */
  update(make_file('C', 40000U, UPDATE_BOARD));
  CHECK(boot() == 'C');
  begin_update(size);
  update_host_gone();
  CHECK(!update_active() && !update_receive('L', clock_ms));
  CHECK(boot() == 'C');
}

/* Cuts the power at every flash operation of an update and of the trial after it. */
static void test_power_loss_everywhere(void)
{
  uint32_t cuts = 0, old = 0, new = 0;
  for (long at = 0; ; at++)
  {
    fresh_board();
    uint32_t size = make_file('B', 30000U, UPDATE_BOARD);
    volatile bool finished = false;
    power_left = at;
    if (setjmp(power) == 0)
    {
      update(size);
      restart();
      update_boot_check();
      update_host_seen();
      finished = true;
    }
    if (finished && power_left >= 0) break;
    cuts++;
    power_left = -1;
    char tag = boot();
    CHECK(tag == 'A' || tag == 'B');
    CHECK(memcmp(flash[active_bank], file, 1000) == 0 || tag == 'A');
    if (tag == 'A') old++; else new++;
    update_host_seen();
    for (int n = 0; n < 6; n++) CHECK(boot() == tag);
    /* whatever happened, the next update works */
    update(make_file('C', 30000U, UPDATE_BOARD));
    CHECK(boot() == 'C');
  }
  printf("power lost at %u moments: old firmware %u times, new firmware %u times\n",
         (unsigned)cuts, (unsigned)old, (unsigned)new);
  CHECK(old > 1800 && new >= 2);
}

int main(int argc, char **argv)
{
  if (argc > 1)   /* a file from make_update.py */
  {
    fresh_board();
    FILE *f = fopen(argv[1], "rb");
    CHECK(f);
    static uint8_t image[MARKS_OFFSET];
    uint32_t size = (uint32_t)fread(image, 1, sizeof(image), f);
    fclose(f);
    begin_update(size);
    while (last.next < size)
    {
      uint8_t d[4U + PROTO_UPDATE_CHUNK];
      uint32_t n = size - last.next < PROTO_UPDATE_CHUNK ? size - last.next : PROTO_UPDATE_CHUNK;
      memcpy(d, &last.next, 4U);
      memcpy(&d[4], &image[last.next], n);
      CHECK(!send(PKT_UPDATE_DATA, d, 4U + n) && last.error == UPDATE_OK);
    }
    CHECK(send(PKT_UPDATE_FINISH, NULL, 0U));
    printf("the board accepts %s\n", argv[1]);
    return 0;
  }
  test_updates_in_a_row();
  test_bad_firmware_is_rolled_back();
  test_refused_files();
  test_bad_connection();
  test_power_loss_everywhere();
  printf("all passed\n");
  return 0;
}
