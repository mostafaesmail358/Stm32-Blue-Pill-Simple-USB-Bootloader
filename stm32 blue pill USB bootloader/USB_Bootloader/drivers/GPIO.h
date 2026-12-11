#ifndef GPIO_H                         /* If GPIO_H is not defined yet ...                    */
#define GPIO_H                         /* ... define it. This stops the file being read twice. */

typedef unsigned int uint32_t;         /* uint32_t = a 32-bit number, the same size as one register */

typedef struct                         /* A struct = a list of registers in the same order as in memory */
{
  volatile uint32_t CRL;               /* Offset 0x00: Controls pins 0 to 7 configuration */
  volatile uint32_t CRH;               /* Offset 0x04: Controls pins 8 to 15 configuration */
  volatile uint32_t IDR;               /* Offset 0x08: Reads input state of the pins */
  volatile uint32_t ODR;               /* Offset 0x0C: Controls output states of the pins */
} GPIO_TypeDef;

/* Base memory addresses */
#define PERIPH_BASE                 0x40000000UL                  /* Where all peripherals start in memory */
#define APB2PERIPH_BASE             (PERIPH_BASE + 0x10000UL)     /* 0x40010000 */
#define GPIOA_BASE                  0x40010800UL                  /* Address of the port A registers */
#define GPIOB_BASE                  0x40010C00UL                
#define GPIOC_BASE                  (APB2PERIPH_BASE + 0x1000UL)  /* 0x40011000 = address of the port C registers */

/* Cast base address to pointer structure */
#define GPIOA                       ((GPIO_TypeDef *) GPIOA_BASE) /* Now we can write GPIOA->ODR ... */
#define GPIOB                       ((GPIO_TypeDef *) GPIOB_BASE) 
#define GPIOC                       ((GPIO_TypeDef *) GPIOC_BASE) /* Now we can write GPIOC->ODR ... */

/* Each pin has 4 configuration bits: 0x2 = output push-pull 2 MHz, 0x4 = floating input, 0x8 = input with pull-up/down, 0xB = alternate function 50 MHz */

/* --- CRH Pin Control Definitions (Pins 8 to 15). Pin 8 uses bits 3..0, pin 9 bits 7..4, and so on --- */
#define GPIO_CRH_PA9_AF_PP          (0xBUL << 4U)   /* [OPTIONAL] Alternate Function Push-Pull, 50MHz. Was the UART TX pin. Unused in USB. */
#define GPIO_CRH_PA10_INPUT_FLOAT   (0x4UL << 8U)   /* [OPTIONAL] Floating Input. Was the UART RX pin. Unused in USB. */
#define GPIO_CRH_PC13_OUT_2MHZ      (0x2UL << 20U)  /* [DEMO] Output Mode 2MHz, Push-Pull: the LED pin */

#define GPIO_CRH_PA11_INPUT_FLOAT   (0x4UL << 12U)  /* [CORE][NEW] PA11 = USB D- line. Must be a floating input. */
#define GPIO_CRH_PA12_INPUT_FLOAT   (0x4UL << 16U)  /* [CORE][NEW] PA12 = USB D+ line. Floating input while USB works. */
#define GPIO_CRH_PA12_OUT_2MHZ      (0x2UL << 16U)  /* [CORE][NEW] PA12 as a normal output: used only for the fake unplug pulse */

#define GPIO_CRH_Msk9               (0xFUL << 4U)   /* [OPTIONAL] Mask (all 4 bits) of pin 9 */
#define GPIO_CRH_Msk10              (0xFUL << 8U)   /* [OPTIONAL] Mask of pin 10 */
#define GPIO_CRH_Msk11              (0xFUL << 12U)  /* [CORE][NEW] Mask of pin 11 */
#define GPIO_CRH_Msk12              (0xFUL << 16U)  /* [CORE][NEW] Mask of pin 12 */
#define GPIO_CRH_Msk13              (0xFUL << 20U)  /* [DEMO] Mask of pin 13 */

/* --- CRL Pin Control Definitions (Pins 0 to 7) --- */
#define GPIO_CRL_PA0_INPUT_PULL     (0x8UL << 0U)   /* [LATER] Input with Pull-Up / Pull-Down configuration (emergency pin) */
#define GPIO_CRL_Msk0               (0xFUL << 0U)   /* [LATER] Mask for Pin 0 configuration bits */

#define GPIO_CRL_PB2_INPUT_FLOAT    (0x4UL << 8U)  /* PB2 (BOOT1) Floating Input */
#define GPIO_CRL_Msk2               (0xFUL << 8U)  /* Mask for Pin 2 configuration bits */

/* --- Output/Input Bit Positions --- */
#define GPIO_ODR_ODR0               (1UL << 0U)     /* [LATER] Pin 0 Output data configuration bit */
#define GPIO_ODR_ODR12              (1UL << 12U)    /* [CORE][NEW] Pin 12 output data bit (used for the unplug pulse) */
#define GPIO_ODR_ODR13              (1UL << 13U)    /* [DEMO] Pin 13 Output data configuration bit (the LED) */
#define GPIO_IDR_IDR0               (1UL << 0U)     /* [LATER] Pin 0 Input data check bit */
#define GPIO_IDR_IDR2               (1UL << 2U)    /* Pin 2 Input data check bit */


/* Driver function prototypes (a prototype tells other files the function exists) */
void GPIO_Init(void);                  /* [CORE] Set up all pins once at start */
void GPIO_USB_DP_PullLow(void);        /* [CORE][NEW] Drive the USB D+ pin low (fake unplug) */
void GPIO_USB_DP_Release(void);        /* [CORE][NEW] Let go of the D+ pin (fake plug-in) */
void GPIO_LED_Toggle(void);            /* [DEMO][NEW] Flip the LED on PC13 */

#endif /* GPIO_H */
