/*
 * RCC.h : Reset and Clock Control.
 * RCC decides which part of the chip gets a clock. No clock = the part is asleep.
 */

#ifndef RCC_H                          /* If RCC_H is not defined yet ...                     */
#define RCC_H                          /* ... define it. This stops the file being read twice. */

typedef unsigned int uint32_t;         /* uint32_t = a 32-bit number, the same size as one register */

typedef struct                         /* A struct = a list of registers in the same order as in memory */
{
  volatile uint32_t CR;                /* Offset 0x00: Clock control. Turns the crystal (HSE) and the PLL on or off.  */
  volatile uint32_t CFGR;              /* Offset 0x04: Clock configuration. Picks the clock source, multiplier and dividers.  */
  volatile uint32_t CIR;               /* Offset 0x08: Clock interrupts. Not used, it only keeps the offsets right. */
  volatile uint32_t APB2RSTR;          /* Offset 0x0C: Resets APB2 peripherals. Not used, it only keeps the offsets right. */
  volatile uint32_t APB1RSTR;          /* Offset 0x10: Resets APB1 peripherals. Not used, it only keeps the offsets right. */
  volatile uint32_t AHBENR;            /* Offset 0x14: Clock switches for AHB peripherals (CRC, DMA ...) */
  volatile uint32_t APB2ENR;           /* Offset 0x18: Clock switches for APB2 peripherals (GPIO, USART1 ...) */
  volatile uint32_t APB1ENR;           /* Offset 0x1C: Clock switches for APB1 peripherals (USB, TIM2 ...) [NEW] */
} RCC_TypeDef;                         /* Before: these five were one line "Reserved[5]". Now they have names. */

/* Base memory addresses */
#define PERIPH_BASE                 0x40000000UL                  /* Where all peripherals start in memory */
#define AHBPERIPH_BASE              (PERIPH_BASE + 0x20000UL)     /* 0x40020000 */
#define RCC_BASE                    (AHBPERIPH_BASE + 0x1000UL)   /* 0x40021000 = address of the RCC registers */

/* Cast base address to pointer structure */
#define RCC                         ((RCC_TypeDef *) RCC_BASE)    /* Now we can write RCC->CR, RCC->CFGR ... */

/* --- CR bits (Clock control register) --- [NEW] */
#define RCC_CR_HSEON                (1UL << 16U)  /* 1 = switch the external 8 MHz crystal (HSE) on */
#define RCC_CR_HSERDY               (1UL << 17U)  /* Hardware sets this to 1 when the crystal is stable */
#define RCC_CR_PLLON                (1UL << 24U)  /* 1 = switch the PLL (the clock multiplier) on */
#define RCC_CR_PLLRDY               (1UL << 25U)  /* Hardware sets this to 1 when the PLL is locked and stable */

/* --- CFGR bits (Clock configuration register) --- [NEW] */
#define RCC_CFGR_SW_Msk             (3UL << 0U)   /* Mask of the 2 bits that choose the system clock */
#define RCC_CFGR_SW_PLL             (2UL << 0U)   /* Value 2 = use the PLL as the system clock */
#define RCC_CFGR_SWS_Msk            (3UL << 2U)   /* Mask of the 2 bits that tell which clock is really in use */
#define RCC_CFGR_SWS_PLL            (2UL << 2U)   /* Value 2 = the PLL is really in use now */
#define RCC_CFGR_PPRE1_DIV2         (4UL << 8U)   /* Slow bus APB1 = system clock / 2 (APB1 must stay at or below 36 MHz) */
#define RCC_CFGR_PLLSRC_HSE         (1UL << 16U)  /* The PLL takes its input from the crystal (HSE) */
#define RCC_CFGR_PLLMUL9            (7UL << 18U)  /* The PLL multiplies by 9: 8 MHz x 9 = 72 MHz */
#define RCC_CFGR_USBPRE             (1UL << 22U)  /* USB divider: 0 = divide the PLL by 1.5 (72/1.5 = 48 MHz). We keep it 0. */

/* --- Peripheral clock switches --- */
#define RCC_APB2ENR_IOPAEN          (1UL << 2U)   /* GPIOA clock enable  */
#define RCC_APB2ENR_IOPBEN          (1UL << 3U)  /* GPIOB clock enable */
#define RCC_APB2ENR_IOPCEN          (1UL << 4U)   /* GPIOC clock enable [OPTIONAL: only the LED on PC13 needs port C] */
#define RCC_APB2ENR_USART1EN        (1UL << 14U)  /* USART1 clock enable [OPTIONAL: kept from the UART bootloader, USB does not use it] */
#define RCC_APB1ENR_USBEN           (1UL << 23U)  /* USB clock enable  */

#define RCC_AHBENR_CRCEN            (1UL << 6U)   /* CRC clock enable */

#endif /* RCC_H */
