/*
 * USB.h : the USB peripheral (full speed, 12 Mbit/s) seen as a virtual COM port (CDC-ACM).
 * The PC sees a normal COM port. The board only sees USB packets.
 */

#ifndef USB_H                          /* If USB_H is not defined yet ... */
#define USB_H                          /* ... define it. This stops the file being read twice. */

typedef unsigned char  uint8_t;        /* An 8-bit number (one byte) */
typedef unsigned short uint16_t;       /* A 16-bit number (two bytes) */
typedef unsigned int   uint32_t;       /* A 32-bit number (four bytes) */

typedef struct                         /* The USB registers in the same order as in memory */
{
  volatile uint32_t EPR[8];            /* Offset 0x00-0x1C: one register for each endpoint (EP0R ... EP7R), 4 bytes apart.  */
  volatile uint32_t Reserved[8];       /* Offset 0x20-0x3C: not used, it only keeps the offsets right */
  volatile uint32_t CNTR;              /* Offset 0x40: Control register (power, reset, which events we want to see)  */
  volatile uint32_t ISTR;              /* Offset 0x44: Interrupt status register = list of events (bus reset, packet done ...)  */
  volatile uint32_t FNR;               /* Offset 0x48: Frame number. Not used. */
  volatile uint32_t DADDR;             /* Offset 0x4C: Device address (the number the PC gives us) and the enable bit  */
  volatile uint32_t BTABLE;            /* Offset 0x50: Where the buffer table starts inside packet memory  */
} USB_TypeDef;

/* Base memory addresses */
#define PERIPH_BASE                 0x40000000UL                  /* Where all peripherals start in memory */
#define APB1PERIPH_BASE             (PERIPH_BASE + 0x0UL)         /* The slow bus APB1 starts at the same place */
#define USB_BASE                    (APB1PERIPH_BASE + 0x5C00UL)  /* 0x40005C00 = address of the USB registers */
#define USB_PMA_BASE                (APB1PERIPH_BASE + 0x6000UL)  /* 0x40006000 = start of the USB packet memory (512 bytes) */

/* Cast base address to pointer structure */
#define USB                         ((USB_TypeDef *) USB_BASE)    /* Now we can write USB->CNTR, USB->ISTR ... */

/* --- CNTR bits (control register) --- */
#define USB_CNTR_FRES               (1UL << 0U)   /* 1 = hold the USB block in reset */
#define USB_CNTR_PDWN               (1UL << 1U)   /* 1 = power down (we keep it 0 = powered) */
#define USB_CNTR_RESETM             (1UL << 10U)  /* 1 = let the "bus reset" event show in ISTR */
#define USB_CNTR_CTRM               (1UL << 15U)  /* 1 = let the "packet finished" event show in ISTR */

/* --- ISTR bits (event list) --- */
#define USB_ISTR_EP_ID              (0xFUL << 0U) /* The 4 bits that tell WHICH endpoint finished a packet */
#define USB_ISTR_RESET              (1UL << 10U)  /* 1 = the PC reset the bus */
#define USB_ISTR_CTR                (1UL << 15U)  /* 1 = a packet finished correctly */

/* --- DADDR bits (device address) --- */
#define USB_DADDR_EF                (1UL << 7U)   /* 1 = USB function enabled. Without it the board ignores the PC. */

/* --- EPR bits (endpoint register). Careful: three kinds of bits live here! --- */
#define USB_EPR_CTR_RX              (1UL << 15U)  /* Flag: a packet was received. Write 0 to clear it, write 1 = leave it. */
#define USB_EPR_DTOG_RX             (1UL << 14U)  /* Receive data toggle. Write 1 = flip it. */
#define USB_EPR_STAT_RX             (3UL << 12U)  /* Receive status (2 bits). Write 1 = flip that bit. */
#define USB_EPR_SETUP               (1UL << 11U)  /* Read only: the last packet was a SETUP packet */
#define USB_EPR_EP_TYPE             (3UL << 9U)   /* Endpoint type (2 bits). Normal read/write bits. */
#define USB_EPR_EP_KIND             (1UL << 8U)   /* Extra option bit (we do not use it). Normal read/write bit. */
#define USB_EPR_CTR_TX              (1UL << 7U)   /* Flag: a packet was sent. Write 0 to clear it, write 1 = leave it. */
#define USB_EPR_DTOG_TX             (1UL << 6U)   /* Transmit data toggle. Write 1 = flip it. */
#define USB_EPR_STAT_TX             (3UL << 4U)   /* Transmit status (2 bits). Write 1 = flip that bit. */
#define USB_EPR_EA                  (0xFUL << 0U) /* Endpoint address (its number, 4 bits). Normal read/write bits. */

#define USB_EPR_TYPE_BULK           (0UL << 9U)   /* Endpoint type: bulk (big data, no timing promise) */
#define USB_EPR_TYPE_CONTROL        (1UL << 9U)   /* Endpoint type: control (requests and answers) */
#define USB_EPR_TYPE_INTERRUPT      (3UL << 9U)   /* Endpoint type: interrupt (small notifications) */

/* Driver function prototypes (a prototype tells other files the function exists) */
void USB_ForceReconnect(void);         /*  Fake unplug and plug-in so the PC starts talking to us */
void USB_Init(void);                   /*  Power up the USB block (clock must be on before this) */
void USB_Poll(void);                   /*  Call this again and again in the main loop. It does all the USB work. */
int  USB_CDC_Send(const uint8_t *data, uint16_t len);   /*  Send up to 64 bytes to the PC. Returns 1 if accepted, 0 if busy. */
void USB_CDC_Flush(void);             /*  Wait until the last queued byte has been collected by the PC */
void USB_Deinit(void);                 /*  Switch USB off (used just before the application starts) */

/* YOU write this function (in Bootloader.c). The USB driver calls it when bytes arrive from the PC.  */
void USB_CDC_OnReceive(const uint8_t *data, uint16_t len);

#endif /* USB_H */
