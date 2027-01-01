/**
  * Flash access for the firmware update (see update_flash.h).
  *
  * Uses ST's LL functions: the HAL's erase and program functions are switched off in the
  * generated configuration, and update_boot_check() runs before the HAL is set up.
  *
  * With the banks swapped, the running bank still appears at 0x08000000 and the other
  * one behind it. Erasing however selects a physical bank.
  */
#include <string.h>
#include "stm32_hal.h"
#include "stm32c5xx_ll_flash.h"
#include "stm32c5xx_ll_gpio.h"
#include "stm32c5xx_ll_icache.h"
#include "stm32c5xx_ll_iwdg.h"
#include "update_flash.h"

/* More than any operation takes (a page erase is milliseconds), at any clock speed. */
#define WAIT_LOOPS  20000000U

_Static_assert(UPDATE_PAGE_SIZE == FLASH_PAGE_SIZE, "page size");
_Static_assert(UPDATE_BANK_SIZE == FLASH_SIZE_MAX / 2U, "bank size");

static volatile bool reading;
static volatile bool read_damaged;

static uint32_t address(update_bank_t bank, uint32_t offset)
{
  return FLASH_BASE + (bank == BANK_OTHER ? UPDATE_BANK_SIZE : 0U) + offset;
}

/* A unit whose writing was cut short by a power loss gives this when it is read. */
void NMI_Handler(void)
{
  if (reading && LL_FLASH_IsActiveFlag_ECCD(FLASH) != 0U)
  {
    LL_FLASH_ClearFlag_ECCD(FLASH);
    read_damaged = true;
    return;
  }
  for (;;)
  {
  }
}

static bool wait_ready(void)
{
  for (uint32_t i = 0; i < WAIT_LOOPS; i++)
  {
    if (LL_FLASH_IsActiveFlag_BSY(FLASH) == 0U && LL_FLASH_IsActiveFlag_WBNE(FLASH) == 0U &&
        LL_FLASH_IsActiveFlag_DBNE(FLASH) == 0U)
    {
      return true;
    }
  }
  return false;
}

static bool begin(void)
{
  if (!wait_ready())
  {
    return false;
  }
  if (LL_FLASH_IsLocked(FLASH) != 0U)
  {
    LL_FLASH_SetUnlockKey(FLASH, LL_FLASH_KEY1);
    LL_FLASH_SetUnlockKey(FLASH, LL_FLASH_KEY2);
  }
  LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL | LL_FLASH_FLAG_EOP);
  return LL_FLASH_IsLocked(FLASH) == 0U;
}

static bool finish(void)
{
  bool ok = wait_ready() && LL_FLASH_ReadFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL) == 0U;
  LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL | LL_FLASH_FLAG_EOP);
  return ok;
}

/* The cache may hold what was in flash before. */
static void forget_cache(void)
{
  if (LL_ICACHE_IsEnabled(ICACHE) != 0U)
  {
    LL_ICACHE_ClearFlag_BSYEND(ICACHE);
    LL_ICACHE_Invalidate(ICACHE);
    while (LL_ICACHE_IsActiveFlag_BSYEND(ICACHE) == 0U)
    {
    }
    LL_ICACHE_ClearFlag_BSYEND(ICACHE);
  }
  __DSB();
  __ISB();
}

bool update_flash_usable(void)
{
  return FLASH_SIZE == 2U * UPDATE_BANK_SIZE &&
         (FLASH->OPTSR_CUR & FLASH_OPTSR_CUR_SINGLE_BANK) == 0U &&
         LL_FLASH_OB_IsLockedBootConfig(FLASH) == 0U;
}

bool update_flash_erase_other(uint32_t offset)
{
  if (!begin())
  {
    return false;
  }
  uint32_t bank = LL_FLASH_OB_IsBankSwapped(FLASH) != 0U ? LL_FLASH_ERASE_BANK_1 : LL_FLASH_ERASE_BANK_2;
  LL_FLASH_StartErasePage(FLASH, bank, LL_FLASH_ERASE_USER_AREA, offset / UPDATE_PAGE_SIZE);
  bool ok = finish();
  LL_FLASH_DisablePageErase(FLASH);
  LL_FLASH_Lock(FLASH);
  forget_cache();
  return ok;
}

bool update_flash_write(update_bank_t bank, uint32_t offset, const uint8_t *data, uint32_t len)
{
  if (!begin())
  {
    return false;
  }
  volatile uint32_t *to = (volatile uint32_t *)address(bank, offset);
  bool ok = true;
  LL_FLASH_EnableProgramming(FLASH);
  for (uint32_t at = 0; ok && at < len; at += UPDATE_UNIT)
  {
    uint32_t words[UPDATE_UNIT / 4U];
    memcpy(words, &data[at], sizeof(words));
    /* The four words of a unit must follow each other. */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    for (uint32_t i = 0; i < UPDATE_UNIT / 4U; i++)
    {
      *to++ = words[i];
    }
    __DSB();
    __set_PRIMASK(primask);
    ok = finish();
  }
  LL_FLASH_DisableProgramming(FLASH);
  LL_FLASH_Lock(FLASH);
  forget_cache();
  return ok;
}

bool update_flash_read(update_bank_t bank, uint32_t offset, uint8_t *data, uint32_t len)
{
  const volatile uint8_t *from = (const volatile uint8_t *)address(bank, offset);
  read_damaged = false;
  reading = true;
  for (uint32_t i = 0; i < len; i++)
  {
    data[i] = from[i];
  }
  __DSB();
  __ISB();
  reading = false;
  return !read_damaged;
}

static bool options_begin(void)
{
  if (!begin())
  {
    return false;
  }
  if (LL_FLASH_OB_IsLocked(FLASH) != 0U)
  {
    LL_FLASH_OB_SetUnlockKey(FLASH, LL_FLASH_OB_OPTKEY1);
    LL_FLASH_OB_SetUnlockKey(FLASH, LL_FLASH_OB_OPTKEY2);
  }
  return LL_FLASH_OB_IsLocked(FLASH) == 0U;
}

static bool options_program(void)
{
  LL_FLASH_OB_StartModification(FLASH);
  bool ok = finish();
  LL_FLASH_OB_Lock(FLASH);
  LL_FLASH_Lock(FLASH);
  return ok;
}

bool update_flash_swap(void)
{
  if (!options_begin())
  {
    return false;
  }
  LL_FLASH_OB_SetSwapBank(FLASH, LL_FLASH_OB_IsBankSwapped(FLASH) != 0U ? LL_FLASH_OB_BANK_NOT_SWAPPED
                                                                        : LL_FLASH_OB_BANK_SWAPPED);
  return options_program();
}

void update_flash_reset(void)
{
  NVIC_SystemReset();
}

void update_flash_watchdog_start(void)
{
  LL_IWDG_Enable(IWDG);   /* also starts its 32 kHz clock */
  LL_IWDG_EnableWriteAccess(IWDG);
  LL_IWDG_SetPrescaler(IWDG, LL_IWDG_PRESCALER_64);
  LL_IWDG_SetReloadCounter(IWDG, 4000U);
  for (uint32_t i = 0; i < WAIT_LOOPS && LL_IWDG_IsReady(IWDG) == 0U; i++)
  {
  }
  LL_IWDG_ReloadCounter(IWDG);
}

void update_flash_watchdog_feed(void)
{
  LL_IWDG_ReloadCounter(IWDG);
}

bool update_flash_enable_boot_pin(void)
{
  if (LL_FLASH_OB_GetBoot0SourceSelection(FLASH) == LL_FLASH_OB_BOOT0_BOOTPIN)
  {
    return true;
  }
  if (LL_FLASH_OB_IsLockedBootConfig(FLASH) != 0U)
  {
    return false;
  }

  /* Without a pull-down the pin could start the bootloader at any power-up. The board's
     10k wins from the chip's own pull-up (about 40k); an open pin reads high. */
  HAL_RCC_GPIOH_EnableClock();
  LL_GPIO_SetPinPull(GPIOH, LL_GPIO_PIN_2, LL_GPIO_PULL_UP);
  LL_GPIO_SetPinMode(GPIOH, LL_GPIO_PIN_2, LL_GPIO_MODE_INPUT);
  HAL_Delay(2U);
  bool pulled_down = LL_GPIO_IsInputPinSet(GPIOH, LL_GPIO_PIN_2) == 0U;
  LL_GPIO_SetPinPull(GPIOH, LL_GPIO_PIN_2, LL_GPIO_PULL_NO);
  LL_GPIO_SetPinMode(GPIOH, LL_GPIO_PIN_2, LL_GPIO_MODE_ANALOG);
  if (!pulled_down || !options_begin())
  {
    return false;
  }
  LL_FLASH_OB_SetBoot0SourceSelection(FLASH, LL_FLASH_OB_BOOT0_BOOTPIN);
  return options_program();
}
