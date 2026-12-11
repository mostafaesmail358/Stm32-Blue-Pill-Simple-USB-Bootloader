/*
 * Bootloader.c : USB bootloader. Same frame protocol and same main loop as the UART bootloader.
 *
 * Frame sent by the PC : [SOF 0x02] [len] [len data bytes] [4-byte CRC, big-endian] [EOF 0x03]
 * Reply from the board : 'A' frame written | 'M' wrong start byte | 'N' wrong end byte or length
 *                        'O' CRC error | 'F' finish frame (len = 0) received, the application starts
 *
 * USB_ReadChar() and USB_WriteChar() work like UART1_ReadChar() and UART1_WriteChar() did.
 */

#include "RCC.h"                                   
#include "GPIO.h"                                  
#include "Clock.h"                                 
#include "USB.h"                                   
#include "CRC_driver.h"                            
#include "flash_driver.h"                          

#define SOF_BYTE        0x02                       /* First byte of every frame */
#define EOF_BYTE        0x03                       /* Last byte of every frame */
#define FLASH_APP_START 0x08002000UL               /* Where the user application starts (page 8) */
#define MAX_DATA_SIZE   64                         /* Biggest data part of one frame */
#define RX_BUF_SIZE     128                        /* Size of the receive buffer, the buffer in which we put the bootloader frame */

unsigned char data_buffer[MAX_DATA_SIZE];       /* Holds the data part of the frame being received */

static unsigned char rx_buf[RX_BUF_SIZE];          /* Bytes that came from the PC and are not read yet */
static unsigned int  rx_head = 0;                  /* Where the next received byte is stored */
static unsigned int  rx_tail = 0;                  /* Where the next byte is read from */

/*The USB CallBack Function. The USB driver calls this every time a packet (up to 64 bytes) arrives from the PC. */
void USB_CDC_OnReceive(const uint8_t *data, uint16_t len)
{
    uint16_t i;                                    /* Counter for the received bytes */
    for (i = 0; i < len; i++)                      /* Take every received byte */
    {
        rx_buf[rx_head] = data[i];                 /*  put it in the buffer */
        rx_head = (rx_head + 1) & (RX_BUF_SIZE - 1);   /* and move the write place (wraps to 0 at the end & 0x0000007F) */
    }
}

/* similar to UART1_ReadChar(): wait for one byte from the PC and return it. */
static unsigned char USB_ReadChar(void)
{
    unsigned char c;                               /* The byte we will return */
    while (rx_tail == rx_head)                     /* While the buffer is empty ... */
    {
        USB_Poll();                                /* let the USB driver work, it fills the buffer when a packet arrives */
    }
    c = rx_buf[rx_tail];                           /* Take the oldest byte */
    rx_tail = (rx_tail + 1) & (RX_BUF_SIZE - 1);   /* Move the read place on */
    return c;                                      /* Give it to the caller */
}

/* Same job as UART1_WriteChar(): send one byte to the PC. */
static void USB_WriteChar(unsigned char c)
{
    while (USB_CDC_Send(&c, 1) == 0)               /* Try to send the byte. 0 means the send buffer is busy or usb is OFF */
    {
        USB_Poll();                                /* so keep serving USB until it is free */
    }
}

/* Start the application that is stored at FLASH_APP_START. */
static void Jump_To_App(void)
{
    unsigned long app_stack_pointer = *(volatile unsigned long*)FLASH_APP_START;   /* First word of the app = its stack pointer */
    void (*app_reset_handler)(void) = (void (*)(void))(*(volatile unsigned long*)(FLASH_APP_START + 4));   /* Second word = where the app starts */

    __asm volatile ("msr msp, %0" : : "r" (app_stack_pointer));   /* Change the main stack pointer */
    (*(volatile unsigned int*)0xE000ED08UL) = FLASH_APP_START;    /* Move the vector table to the start of the app */

    app_reset_handler();                           /* Run the application */
    while (1);                                     /* Never reached */
}

/* Start everything the bootloader mode needs. Only called when we stay in the bootloader. */
static void Bootloader_Init(void)
{
    Clock_Init();                                  /* 72 MHz and the exact 48 MHz that USB needs */
    RCC->AHBENR |= RCC_AHBENR_CRCEN;               /* Clock for the CRC unit */
    Flash_Unlock();                                /* Allow flash erase and write */
    USB_ForceReconnect();                          /* Fake unplug and plug-in so the PC starts talking to us */
    RCC->APB1ENR |= RCC_APB1ENR_USBEN;             /* Clock for the USB block */
    USB_Init();                                    /* Power up the USB block */
}

/* Put the chip back to its reset state, so the application starts as if it was just powered. */
static void Bootloader_Cleanup(void)
{
    Flash_Lock();                                  /* Lock the flash again */
    USB_Deinit();                                  /* USB off (the PC sees the device unplugged) */
    RCC->APB1ENR &= ~RCC_APB1ENR_USBEN;            /* Take the clock away from the USB block */
    Clock_Deinit();                                /* Back to the 8 MHz internal clock the application expects */
}



/* Simple software delay loop function */
void Delay(volatile uint32_t count) {
    while (count--) {
        __asm volatile ("nop");
    }
}

int main(void)
{
    /* 1. Pins first, on the default 8 MHz clock, so PA0 can be read. USB is NOT started yet. */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN | RCC_APB2ENR_IOPCEN;   /* Clock for port A and port C */
    GPIO_Init();     

    // by default the stm32 board will pull the D+ to 3.3v so we need to avoid that during the time before bootloader execution specially due to the delay
    // of the 5 blinks	
    GPIO_USB_DP_PullLow();	

    /*we are using BOOT1 to choose from bootloader or app. Small delay to let PB2 settle through the 100kΩ board resistor */
    for (volatile int d = 0; d < 1000; d++);	
	
    /* Read PB2 (BOOT1): Non-zero = Jumper at 1 (3.3V -> App), 0 = Jumper at 0 (GND -> Bootloader) */
    unsigned long boot1_state = (GPIOB->IDR & GPIO_IDR_IDR2);

    if (boot1_state == 0) 
    {
        if (*(volatile unsigned long*)FLASH_APP_START != 0xFFFFFFFF)   // First word is not empty: there is an app 
        {
            Jump_To_App();                         // Start it. We never come back. 
        }
    }
	
	
	 //indication we are in bootloader (LED blinks 5 times)
    for(int i=0 ; i < 10 ; i++)
    {
      GPIO_LED_Toggle();
      Delay(75000);
    }


    /* --- BOOTLOADER USB MODE ACTIVE ---
     * We get here only if BOOT1 is at 1, or the application area is empty. */
    Bootloader_Init();                             /* Clock, flash, USB: starts as early as possible, before the blink below */

    
    unsigned long current_flash_address = FLASH_APP_START;   /* Where the next data goes in flash */

    while (1)
    {
        if (USB_ReadChar() != SOF_BYTE)            /* Every frame must start with SOF */
        {
            USB_WriteChar('M');                    /* Wrong start byte: tell the PC */
            continue;                              /* Wait for the next byte */
        }

        unsigned char len = USB_ReadChar();        /* Second byte: how many data bytes follow */

        if (len > MAX_DATA_SIZE)                 /* More than data_buffer can hold? */
        {
            USB_WriteChar('N');                    /* Refuse it (this protects the RAM) */
            continue;                              /* Wait for the next byte */
        }

        for (int i = 0; i < len; i++)              /* Read the data bytes */
        {
            data_buffer[i] = USB_ReadChar();      /* Store each one */
        }

        unsigned long received_crc = 0;            /* The CRC the PC sent, 4 bytes, biggest byte first */
        received_crc |= ((unsigned long)USB_ReadChar() << 24);
        received_crc |= ((unsigned long)USB_ReadChar() << 16);
        received_crc |= ((unsigned long)USB_ReadChar() << 8);
        received_crc |= ((unsigned long)USB_ReadChar());

        if (USB_ReadChar() != EOF_BYTE)            /* The frame must end with EOF */
        {
            USB_WriteChar('N');                    /* Wrong end byte: tell the PC */
            continue;                              /* Wait for the next frame */
        }

        if (len == 0)                              /* A frame with no data = "finished" */
        {
            USB_WriteChar('F');                    /* Tell the PC we are done */
            USB_CDC_Flush();                       /* Wait until the PC has really received the 'F' */
            Bootloader_Cleanup();                  /* Flash locked, USB off, clock back to 8 MHz */
            Jump_To_App();                         /* Start the new application */
        }

        CRC_Reset();                               /* Start a new CRC calculation */
        for (int i = 0; i < len; i += 4)           /* The CRC unit takes 4 bytes at a time */
        {
            unsigned long word = ((unsigned long)data_buffer[i]   << 24) |
                                 ((unsigned long)data_buffer[i+1] << 16) |
                                 ((unsigned long)data_buffer[i+2] << 8)  |
                                 ((unsigned long)data_buffer[i+3]);
            CRC_Accumulate(word);                  /* Feed 4 bytes to the CRC unit */
        }
        unsigned long calculated_crc = CRC_GetResult();   /* Our own result */

        if (calculated_crc != received_crc)        /* Does it match the PC's CRC? */
        {
            USB_WriteChar('O');                    /* No: the data is damaged, tell the PC */
            continue;                              /* Wait for the frame again */
        }

        for (int i = 0; i < len; i += 2)           /* The flash is written 2 bytes (a half-word) at a time */
        {
            unsigned short half_word = (data_buffer[i+1] << 8) | data_buffer[i];   /* Join 2 bytes (first byte is the low half) */

            if ((current_flash_address % 1024) == 0)   /* At the start of a new 1 KB page ... */
            {
                Flash_ErasePage(current_flash_address);   /* ... erase it first */
            }

            while (Flash_WriteHalfWord(current_flash_address, half_word) != 0) {}   /* Write it, repeat until the flash accepts it */
            current_flash_address += 2;            /* Move to the next 2 bytes */
        }

        USB_WriteChar('A');                        /* Frame written: tell the PC to send the next one */
    }
}
