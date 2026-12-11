#include "GPIO.h"                              /* Read our pin definitions */

void GPIO_Init(void)                           /* [CORE] Runs once at start. Sets every pin we use. */
{
    /* ----  START: LED on PC13 ---- */
    GPIOC->CRH &= ~GPIO_CRH_Msk13;             /* Clear the 4 config bits of pin 13 (start from zero) */
    GPIOC->CRH |= GPIO_CRH_PC13_OUT_2MHZ;      /* Write the new setting: output, push-pull, 2 MHz */
    GPIOC->ODR |= GPIO_ODR_ODR13;              /* Put 1 on the pin. The Blue Pill LED is active low, so 1 = LED off. */


    /* ---- START: PB2 (BOOT1), used to choose bootloader or app ---- */
    GPIOB->CRL &= ~GPIO_CRL_Msk2;              /* Clear the 4 config bits of pin 2 */
    GPIOB->CRL |= GPIO_CRL_PB2_INPUT_FLOAT;    /* Pin 2 (BOOT1) = floating input */

    /* ---- START: USB pins PA11 (D-) and PA12 (D+) ---- */
    /* When the USB block is on, it takes control of these two pins by itself. We only make sure they are floating inputs. */
    GPIOA->CRH &= ~GPIO_CRH_Msk11;             /* Clear the 4 config bits of pin 11 */
    GPIOA->CRH |= GPIO_CRH_PA11_INPUT_FLOAT;   /* Pin 11 = floating input */
    GPIOA->CRH &= ~GPIO_CRH_Msk12;             /* Clear the 4 config bits of pin 12 */
    GPIOA->CRH |= GPIO_CRH_PA12_INPUT_FLOAT;   /* Pin 12 = floating input */
   
}

/* ---- START: fake unplug / plug-in of the USB cable ---- */
/*

•  STM32F103 relies on an external resistor (ideally 1.5 kΩ) connected between PA12 (D+) and 3.3V on the PCB. In USB Full-Speed protocol, 
   pulling D+ high tells the host PC that a device is plugged in.
   
•  Configuring PA12 as a floating input puts the pin into a high-impedance state—meaning it does not drive voltage or activate internal resistors. 
   This leaves the line free for the external PCB resistor to pull D+ cleanly up to 3.3V.

 * Why: the Blue Pill has a resistor that always connects D+ to 3.3 V.
 * The PC therefore thinks the cable is always plugged in and may never start talking. hen you plug the cable in and D+ goes high, the PC waits at least 
 * 100 ms (the debounce interval) before sending a USB Reset and asking for descriptors.
 * If your startup tasks take several hundred milliseconds (for example long delays), Windows will send its GET_DESCRIPTOR requests while your USB peripheral 
 * is still off. After 3 failed attempts, Windows gives up, flags the device as "Unknown USB Device (Device Descriptor Request Failed)", 
 * and stops talking to it—even after your USB code finally starts.
 * If we pull D+ low for a moment, the PC sees "unplugged", then "plugged in" and starts again.
 */
void GPIO_USB_DP_PullLow(void)                 /* Drive D+ (PA12) low */
{
    GPIOA->ODR &= ~GPIO_ODR_ODR12;             /* First set the data bit to 0, so the pin goes low without a glitch */
    GPIOA->CRH &= ~GPIO_CRH_Msk12;             /* Clear the 4 config bits of pin 12 */
    GPIOA->CRH |= GPIO_CRH_PA12_OUT_2MHZ;      /* Now make pin 12 an output: it drives 0 V */
}

void GPIO_USB_DP_Release(void)                 /* Let go of D+ (PA12) */
{
    GPIOA->CRH &= ~GPIO_CRH_Msk12;             /* Clear the 4 config bits of pin 12 */
    GPIOA->CRH |= GPIO_CRH_PA12_INPUT_FLOAT;   /* Back to floating input: the board's resistor pulls D+ up to 3.3 V again */
}



void GPIO_LED_Toggle(void)                     /* Flip the LED */
{
    GPIOC->ODR ^= GPIO_ODR_ODR13;              /* XOR with 1 flips the bit: 0 becomes 1, 1 becomes 0 */
}

