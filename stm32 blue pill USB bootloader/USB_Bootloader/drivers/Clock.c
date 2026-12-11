#include "Clock.h"                             /* Our clock definitions */
#include "RCC.h"                               /* Clock registers (RCC->CR, RCC->CFGR) */
#include "flash_driver.h"                      /* Gives us FLASH_REG_ACR (the flash wait-state register) */

void Clock_Init(void)                          /* Runs once at the very start of main */
{
    /* Step 1: start the 8 MHz crystal */
    RCC->CR |= RCC_CR_HSEON;                   /* Switch the crystal (HSE) on */
    while ((RCC->CR & RCC_CR_HSERDY) == 0) {}  /* Wait here until the crystal says "I am stable". (No crystal = stuck here.) */

    /* Step 2: tell the flash to be slower than the CPU (needed above 24 MHz) */
    *FLASH_REG_ACR = CLOCK_FLASH_PREFETCH_ON | CLOCK_FLASH_2_WAIT_STATES;   /* Prefetch on + 2 wait states */

    /* Step 3: set the PLL (the multiplier) while it is still off */
    RCC->CFGR = RCC_CFGR_PLLSRC_HSE            /* PLL input = crystal (8 MHz) */
              | RCC_CFGR_PLLMUL9               /* Multiply by 9 = 72 MHz. USB divider bit stays 0 = divide by 1.5 = 48 MHz for USB. */
              | RCC_CFGR_PPRE1_DIV2;           /* Slow bus APB1 gets 72 / 2 = 36 MHz (its maximum) */

    /* Step 4: start the PLL */
    RCC->CR |= RCC_CR_PLLON;                   /* Switch the PLL on */
    while ((RCC->CR & RCC_CR_PLLRDY) == 0) {}  /* Wait here until the PLL is locked and stable */

    /* Step 5: make the CPU use the PLL */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW_Msk) | RCC_CFGR_SW_PLL;           /* Clear the 2 switch bits, then choose "PLL" */
    while ((RCC->CFGR & RCC_CFGR_SWS_Msk) != RCC_CFGR_SWS_PLL) {}           /* Wait until the chip says "I am really running on the PLL" */
}

void Clock_Deinit(void)                        /* [CORE] Put the clock back to how it was after reset */
{
    RCC->CFGR &= ~RCC_CFGR_SW_Msk;             /* Choose the internal 8 MHz clock again (SW = 00) */
    while ((RCC->CFGR & RCC_CFGR_SWS_Msk) != 0U) {}   /* Wait until the chip really runs on it */
    RCC->CR &= ~(RCC_CR_PLLON | RCC_CR_HSEON); /* Now the PLL and the crystal can be switched off */
    RCC->CFGR = 0;                             /* All dividers back to their reset values */
    *FLASH_REG_ACR = CLOCK_FLASH_PREFETCH_ON;  /* Back to 0 wait states (the clock is slow again), prefetch stays on */
}
