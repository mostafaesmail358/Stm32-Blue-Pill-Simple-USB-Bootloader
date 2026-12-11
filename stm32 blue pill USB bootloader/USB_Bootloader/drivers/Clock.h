/*
 * Clock.h : the system clock driver.
 * USB needs an exact 48 MHz clock. The chip's own RC clock (8 MHz) is not exact enough.
 * So we use the 8 MHz crystal, multiply it by 9 (= 72 MHz) and divide by 1.5 (= 48 MHz for USB).
 *
 *   crystal 8 MHz --> PLL x9 --> 72 MHz --> CPU and buses
 *                                    |
 *                                    +--> divide by 1.5 --> 48 MHz --> USB block
 */

#ifndef CLOCK_H                        /* If CLOCK_H is not defined yet ... */
#define CLOCK_H                        /* ... define it. This stops the file being read twice. */

/* Flash needs wait states when the CPU is faster than 24 MHz. Value for FLASH_ACR: */
#define CLOCK_FLASH_PREFETCH_ON     (1UL << 4U)   /*  Prefetch buffer on: reads the next instruction early */
#define CLOCK_FLASH_2_WAIT_STATES   (2UL << 0U)   /*  2 wait states: the flash gets 2 extra cycles per read at 72 MHz */

void Clock_Init(void);                 /*  Switch the whole chip to 72 MHz and give USB its 48 MHz */
void Clock_Deinit(void);               /*  Go back to the 8 MHz internal clock (used just before the application starts) */

#endif /* CLOCK_H */
