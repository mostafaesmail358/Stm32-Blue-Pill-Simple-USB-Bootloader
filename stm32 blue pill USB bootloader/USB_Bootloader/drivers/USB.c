/*
 * USB.c : a very small USB driver. It works by POLLING (no interrupts).
 * 
 *   1. Packet memory (the private RAM of the USB block)
 *   2. Endpoint register helpers 
 *   3. Descriptors (the "ID card" the PC reads)
 *   4. Endpoint 0 (the PC asks questions, we answer: this is called enumeration)
 *   5. Endpoint 1 (the real serial data)
 *   6. Bus reset, init and poll
 */

#include "USB.h"                               
#include "GPIO.h"                              

/* ============================================================================ */
/* 1. PACKET MEMORY (PMA): the USB block has its own 512 bytes of RAM            */
/* ============================================================================ */
/* The first bytes hold the BUFFER TABLE: 8 bytes per endpoint = 4 numbers of 16 bits:
 *   ADDR_TX  = where the send buffer starts
 *   COUNT_TX = how many bytes to send
 *   ADDR_RX  = where the receive buffer starts
 *   COUNT_RX = buffer size (set by us) and how many bytes arrived (set by hardware)
 * We use 3 endpoints, so the table needs 24 bytes. Our buffers start after it. */
#define EP0_TX_ADDR     0x20U                  /*  EP0 send buffer starts at byte 0x20 of packet memory */
#define EP0_RX_ADDR     0x60U                  /*  EP0 receive buffer starts at byte 0x60 */
#define EP1_TX_ADDR     0xA0U                  /*  EP1 send buffer starts at byte 0xA0 */
#define EP1_RX_ADDR     0xE0U                  /*  EP1 receive buffer starts at byte 0xE0 */
#define EP2_TX_ADDR     0x120U                 /*  EP2 send buffer starts at byte 0x120 (never used, but the table needs it) */
#define EP0_SIZE        64U                    /*  EP0 packets are at most 64 bytes */
#define EP1_SIZE        64U                    /*  EP1 packets are at most 64 bytes */
#define RXCNT_64        0x8400U                /*  Code for "the receive buffer is 64 bytes": bit15=1 (32-byte blocks), 1+1 blocks = 64 */

/* The packet memory is special: every 16-bit word sits in a 32-bit slot.
 * So byte offset N is really at address base + 2*N. This function hides that. */
static volatile uint16_t *PMA(uint16_t byte_offset)    /*  Give me an offset, I give you the real address */
{
    return (volatile uint16_t *)(USB_PMA_BASE + ((uint32_t)byte_offset * 2U));   /* base + 2 * offset */
}

#define BT_ADDR_TX(n)   PMA((uint16_t)((n) * 8U + 0U))   /*  Table entry: send buffer address of endpoint n */
#define BT_COUNT_TX(n)  PMA((uint16_t)((n) * 8U + 2U))   /*  Table entry: bytes to send on endpoint n */
#define BT_ADDR_RX(n)   PMA((uint16_t)((n) * 8U + 4U))   /*  Table entry: receive buffer address of endpoint n */
#define BT_COUNT_RX(n)  PMA((uint16_t)((n) * 8U + 6U))   /*  Table entry: size and received count of endpoint n */


//each time you write you start from the start from the buffer start address of the buffer
static void PMA_Write(uint16_t offset, const uint8_t *src, uint16_t len)   /*  Copy bytes from RAM into packet memory */
{
    while (len > 1U)                                       /* While at least 2 bytes are left ... */
    {
        *PMA(offset) = (uint16_t)(src[0] | (src[1] << 8)); /* Join 2 bytes into one 16-bit word: first byte is the low half */
        src += 2;                                          /* Move to the next 2 source bytes */
        offset += 2U;                                      /* Move to the next word in packet memory */
        len -= 2U;                                         /* 2 fewer bytes to copy */
    }
    if (len != 0U)                                         /* If one single byte is left ... */
    {
        *PMA(offset) = src[0];                             /* Write it alone (the high half is ignored by the hardware) */
    }
}

static void PMA_Read(uint16_t offset, uint8_t *dst, uint16_t len)         /*  Copy bytes from packet memory into RAM */
{
    while (len > 1U)                                       /* While at least 2 bytes are left ... */
    {
        uint16_t w = *PMA(offset);                         /* Read one 16-bit word */
        dst[0] = (uint8_t)(w & 0xFFU);                     /* Low half is the first byte */
        dst[1] = (uint8_t)(w >> 8);                        /* High half is the second byte */
        dst += 2;                                          /* Move to the next 2 destination bytes */
        offset += 2U;                                      /* Move to the next word in packet memory */
        len -= 2U;                                         /* 2 fewer bytes to copy */
    }
    if (len != 0U)                                         /* If one single byte is left ... */
    {
        dst[0] = (uint8_t)(*PMA(offset) & 0xFFU);          /* Read the word and keep only the low byte (the high byte has no meaning) */
		//dst pointer is increasing step by step in the while by 2 so dst[0] is not the same as the one in the while loop
    }
}

/* ============================================================================ */
/* 2. ENDPOINT REGISTER HELPERS                                                   */
/* ============================================================================ */
/* The register USB->EPR[n] has THREE kinds of bits, so we can NOT just use |= or &=:
 *   normal bits   : EP_TYPE, EP_KIND, EA            -> we write what we want
 *   toggle bits   : STAT_RX, STAT_TX, DTOG_RX/TX    -> writing 1 FLIPS the bit, writing 0 keeps it
 *   flag bits     : CTR_RX, CTR_TX                  -> writing 0 CLEARS the flag, writing 1 keeps it
 * So every write below is built carefully. */
#define EP_RW_MASK      (USB_EPR_EP_TYPE | USB_EPR_EP_KIND | USB_EPR_EA)   /*  The normal bits only */

#define STAT_DISABLED   0UL                    /*  Status value: endpoint does not answer at all */
#define STAT_STALL      1UL                    /*  Status value: endpoint says "I refuse" */
#define STAT_NAK        2UL                    /*  Status value: endpoint says "not ready, ask again" */
#define STAT_VALID      3UL                    /*  Status value: endpoint is ready, it accepts or sends data */


/*ctr_tx is for the relation between usb periph and cpu in the bluepill(interrupt flag) and the stat_tx is for the comm between 
the host and the bluepill usb to check the success of comm operations */
static void EP_SetTxStatus(uint8_t ep, uint32_t status)    /*  Change the SEND status of an endpoint */
{
    uint32_t r = USB->EPR[ep];                             /* Read the register now */
    uint32_t w = (r & EP_RW_MASK) | USB_EPR_CTR_RX | USB_EPR_CTR_TX;   /* Keep normal bits. Write 1 on both flags = leave them alone. */
    w |= (r ^ (status << 4U)) & USB_EPR_STAT_TX;           /* Write 1 only on the status bits that are different from what we want */
    USB->EPR[ep] = w;                                      /* Write the result: the hardware flips exactly those bits */
}

static void EP_SetRxStatus(uint8_t ep, uint32_t status)    /*  Change the RECEIVE status of an endpoint */
{
    uint32_t r = USB->EPR[ep];                             /* Read the register now */
    uint32_t w = (r & EP_RW_MASK) | USB_EPR_CTR_RX | USB_EPR_CTR_TX;   /* Keep normal bits. Write 1 on both flags = leave them alone. */
    w |= (r ^ (status << 12U)) & USB_EPR_STAT_RX;          /* Write 1 only on the status bits that are different from what we want */
    USB->EPR[ep] = w;                                      /* Write the result */
}

//This bit is set by the hardware when an OUT/SETUP transaction is successfully completed on this endpoint
static void EP_ClearCtrRx(uint8_t ep)                      /*  Clear the "packet received" flag */
{
    USB->EPR[ep] = (USB->EPR[ep] & EP_RW_MASK) | USB_EPR_CTR_TX;   /* CTR_RX gets 0 = cleared. CTR_TX gets 1 = left alone. */
}

static void EP_ClearCtrTx(uint8_t ep)                      /*  Clear the "packet sent" flag */
{
    USB->EPR[ep] = (USB->EPR[ep] & EP_RW_MASK) | USB_EPR_CTR_RX;   /* CTR_TX gets 0 = cleared. CTR_RX gets 1 = left alone. */
}

static void EP_ClearToggles(uint8_t ep)                    /*  Put both data toggle bits back to 0 */
{
    uint32_t r = USB->EPR[ep];                             /* Read the register now */
    uint32_t w = (r & EP_RW_MASK) | USB_EPR_CTR_RX | USB_EPR_CTR_TX;   /* Keep normal bits and leave both flags alone */
    w |= r & (USB_EPR_DTOG_RX | USB_EPR_DTOG_TX);          /* If a toggle bit is 1, write 1 to flip it to 0 */
    USB->EPR[ep] = w;                                      /* Write the result */
}

static void EP_Init(uint8_t ep, uint32_t type)             /*  Tell an endpoint its type and its number */
{
    uint32_t r = USB->EPR[ep];                             /* Read the register now */
    uint32_t w = type | ep | USB_EPR_CTR_RX | USB_EPR_CTR_TX;   /* New type + number. Both flags written as 1 = left alone. */
    w |= r & (USB_EPR_DTOG_RX | USB_EPR_DTOG_TX);          /* Reset the data toggles to 0 (write 1 only where they are 1) */
    USB->EPR[ep] = w;                                      /* Write the result. Status bits stay as they are (written 0). */
}

/* ============================================================================ */
/* 3. DESCRIPTORS: the "ID card" of our device                                    */
/* ============================================================================ */
/* Device descriptor (18 bytes). It says who we are. */

/*
When the engineers invented the USB CDC (Serial) standard in the 1990s, they made a strict rule: 
You are not allowed to mix Settings and Data in the same USB "department" (Interface). USB solves this using Endpoints (numbered mailboxes).
Endpoint 2 IN (Belongs to Interface 0). Endpoint 1 OUT & Endpoint 1 IN (Belongs to Interface 1)
IAD is literally just 8 lines of text you put in your code right above Interface 0 and Interface 1. 
It acts like a staple that staples those two pages together and tells the pc deal with them as single device.
If you change the baud rate in PuTTY from 9600 to 115200, Windows tags that message for Interface 0 instead, so your STM32 knows "This is a
setting change, not a letter typed by the user."

For a gaming headset, you do NOT use an IAD.
• You set bDeviceClass = 0x00 (meaning "Look at each interface individually").
• When you plug the headset in, Windows looks at Interface 0 and Interface 1 separately:
	• Interface 0 gets its own independent Speaker Driver.
	• Interface 1 gets its own independent Microphone Driver.
• Result: In Windows, they appear as two unrelated devices. You can use the microphone while muting the speakers, or use a different program for each.
 Neither driver knows the other exists.
 
 When a single function (like your Virtual COM Port) requires two Interfaces to work together, you use 0xEF, 0x02, 0x01 + an IAD to tell the PC:
 "Group these two Interfaces together under one single driver (usbser.sys) so they act as one device."
 
 each interface has describtion so the first one pc understand it is only commands and the other data and if there is no wrapper, 
 it will understand each interface is lacking a basic part and will not consider it.

*/
static const uint8_t DeviceDescriptor[18] =    /*  */
{
    18,                                        /* bLength: this descriptor is 18 bytes long */
    0x01,                                      /* bDescriptorType: 1 = DEVICE */
    0x00, 0x02,                                /* bcdUSB: we follow USB version 2.00 (low byte first) */
    0xEF, 0x02, 0x01,                          /* Class/subclass/protocol = "composite device with an association descriptor". Makes Windows load its serial driver by itself. */
    EP0_SIZE,                                  /* bMaxPacketSize0: endpoint 0 packets are 64 bytes */
    0x09, 0x12,                                /* idVendor = 0x1209 (free ID range for open-source/hobby projects) */
    0x01, 0x00,                                /* idProduct = 0x0001 (the free "test" product ID) */
    0x00, 0x01,                                /* bcdDevice: our version 1.00 */
	//the description is stored in the flash and my code is going to send it as data, other specific devices like keyboard do this natively in usb HW.
	//If you change 1 to 0: In the USB standard, 0 means "No string exists." Windows sees 0, skips asking for text names completely, and just displays a generic Windows label like "USB Serial Device" in Device Manager.
    1,                                         /* iManufacturer: text number 1 = maker name.  Put 0 if you remove the strings. */
    2,                                         /* iProduct: text number 2 = product name.  Put 0 if you remove the strings. */
    0,                                         /* iSerialNumber: no serial number text */
    1                                          /* bNumConfigurations: we have one configuration */
};

#define CFG_TOTAL_LEN   75U                    /*  Total length of the whole configuration descriptor below */

/* Configuration descriptor (75 bytes). It lists every interface and endpoint. */
static const uint8_t ConfigDescriptor[CFG_TOTAL_LEN] =   /*  */
{
    /* --- Configuration header (9 bytes) --- */
    9, 0x02,                                   /* Length 9, type 2 = CONFIGURATION */
    CFG_TOTAL_LEN, 0,                          /* Total length of everything (75), low byte first 0x4B(75) 00  */
    2,                                         /* Number of interfaces: 2 (control part and data part) */
    1,                                         /* This configuration is number 1 */
    0,                                         /* No text for the configuration */
    0x80,                                      /* Powered from the USB cable (bus powered) */
    50,                                        /* Maximum current: 50 x 2 mA = 100 mA */

    /* --- Interface association (8 bytes): "interface 0 and 1 belong together" --- */
    8, 0x0B,                                   /* Length 8, type 0x0B = INTERFACE ASSOCIATION */
    0, 2,                                      /* First interface is 0, group 2 interfaces */
    0x02, 0x02, 0x01,                          /* Class = communications, subclass = ACM (serial), protocol = AT commands */
	
	//AT commands (short for ATtention commands) are a simple, text-based instruction language originally invented in the 1980s for dial-up
	//telephone modems (ATD to dial a number). When the inventors of USB wrote their official rulebook in the 1990s, they forgot to make a 
	//category called "Basic Serial Port." The closest thing they had in their list was "Telephone Modem (which uses AT commands)"—and they 
	//gave it the ID number 0x01. AT attention. ATI information. AT+RST reset. And so on.
	//it is information more than configuration even if you choose something other than 0x01 no difference will happen it just tells the pc
	//how the it will understand commands even if you choose AT commands you just send direct commands like erase no difference as this is your.
	//code you can do what you want but for preprogrammed chips you are limited to the command the device understands.
    0,                                         /* No text */

    /* --- Interface 0: the control part of the serial port (9 bytes) --- */
    9, 0x04,                                   /* Length 9, type 4 = INTERFACE */
    0, 0,                                      /* Interface number 0, alternate setting 0 means this is the only configuration for the interface*/
	//different configurations for the interface can be used to tell the pc how many bytes are stored for one time and how ofter the usb will send
	//packets so the stm32 must poll in a time that meet that speed of sending. usb is 12 Mbps but it is not sending all the time.
	
    1,                                         /* This interface uses 1 endpoint (EP2) */
    0x02, 0x02, 0x01,                          /* Class = communications, subclass = ACM, protocol = AT commands */
	
	//you may say this is redundant we know that before but the shape is standard so this field must be filled, in the association the pc knows
	//the driver it must use but it don't look at the protocol we are going to use. All three bytes together decide the driver.
    //driver matches your device against its internal driver database using a 3-part hierarchy (Class + SubClass + Protocol), then the driver
	//decides the control endpoint and communicate with it.
    0,                                         /* No text */

    /* --- CDC functional descriptors: extra facts about the serial port --- */
    5, 0x24, 0x00, 0x10, 0x01,                 /* Header: "we follow the CDC specification version 1.10" for example there is hid and cdc*/
    5, 0x24, 0x01, 0x00, 0x01,                 /* Call management: the data goes through interface 1 */
    4, 0x24, 0x02, 0x02,                       /* ACM(Abstract Control Management): we understand "line coding" requests (baud rate etc.) */
	//When a terminal program like PuTTY or Tera Term opens the COM port and tries to configure the baud rate, stop bits, parity, or DTR/RTS lines,
	//my STM32 understands those requests—don't crash or fail!"
    5, 0x24, 0x06, 0x00, 0x01,                 /* Union: interface 0 is the master, interface 1 is the slave */

    /* --- Endpoint 2 IN (7 bytes): notifications to the PC. We never send on it. --- */
    7, 0x05,                                   /* Length 7, type 5 = ENDPOINT */
    0x82,                                      /* Address: endpoint 2, direction IN (bit 7 = 1 means board to PC) */
    0x03,                                      /* Type 3 = interrupt */
	//Because USB is strictly host-driven (your STM32 is never allowed to speak over the wire unless Windows asks it first), an Interrupt Endpoint
	//forces Windows to automatically knock on that endpoint's door on a guaranteed schedule to check if the device has an urgent status update.
    8, 0,                                      /* Maximum packet size 8 bytes */
    0xFF,                                      /* The PC asks every 255 ms */

    /* --- Interface 1: the data part of the serial port (9 bytes) --- */
    9, 0x04,                                   /* Length 9, type 4 = INTERFACE */
    1, 0,                                      /* Interface number 1, alternate setting 0 */
    2,                                         /* This interface uses 2 endpoints (EP1 OUT and EP1 IN) */
    0x0A, 0x00, 0x00,                          /* Class 0x0A = CDC data, no subclass, no protocol */
    0,                                         /* No text */

    /* --- Endpoint 1 OUT (7 bytes): bytes from the PC to the board --- */
    7, 0x05,                                   /* Length 7, type 5 = ENDPOINT */
    0x01,                                      /* Address: endpoint 1, direction OUT (bit 7 = 0 means PC to board) */
    0x02,                                      /* Type 2 = bulk */
    EP1_SIZE, 0,                               /* Maximum packet size 64 bytes */
    0,                                         /* Interval not used for bulk  Bulk transfers are asynchronous and only 
	use leftover bandwidth on the USB bus after periodic transfers (Isochronous and Interrupt) are served. Because they 
	do not have guaranteed, fixed polling intervals, the host controller ignores the bInterval field for bulk endpoints. */

    /* --- Endpoint 1 IN (7 bytes): bytes from the board to the PC --- */
    7, 0x05,                                   /* Length 7, type 5 = ENDPOINT */
    0x81,                                      /* Address: endpoint 1, direction IN */
    0x02,                                      /* Type 2 = bulk */
    EP1_SIZE, 0,                               /* Maximum packet size 64 bytes */
    0                                          /* Interval not used for bulk */
};

/* ----  START: text strings (maker and product name shown in Windows) ---- */
/* If you delete this block you lose only the names. Windows shows a generic "USB Serial Device". */
/* Also: set iManufacturer and iProduct to 0 in DeviceDescriptor, and delete "case 0x03" in HandleGetDescriptor. */
static const uint8_t LanguageDescriptor[4] = { 4, 0x03, 0x09, 0x04 };   /* Length 4, type 3 = STRING, language 0x0409 = English */
static const char *const StringTable[] = { 0, "DIY", "BluePill USB CDC" };   /* Text 0 is unused, 1 = maker, 2 = product */
static uint8_t StringBuffer[64];                                          /* Work area where we build the text before sending */

static uint16_t BuildString(const char *s)     /* Turn a normal C text into a USB string descriptor */
{
    uint16_t n = 0;                            /* How many letters we copied */
    while ((s[n] != 0) && (n < 30U))           /* Copy letter by letter until the text ends (max 30 letters) */
    {
        StringBuffer[2U + 2U * n] = (uint8_t)s[n];   /* USB wants 16-bit letters: first byte is the letter ... */
        StringBuffer[3U + 2U * n] = 0;               /* ... second byte is 0 */
        n++;                                         /* Next letter */
    }
    StringBuffer[0] = (uint8_t)(2U + 2U * n);  /* First byte of the descriptor = its total length */
    StringBuffer[1] = 0x03;                    /* Second byte = type 3 = STRING */
    return (uint16_t)(2U + 2U * n);            /* Tell the caller how many bytes to send */
}

/* ============================================================================ */
/* 4. ENDPOINT 0: control transfers (the PC asks, we answer)                      */
/* ============================================================================ */
static const uint8_t *ep0_tx_ptr;              /*  Pointer to the data we still have to send on EP0 */
static uint16_t ep0_tx_left;                   /*  How many bytes of it are still waiting */
static uint8_t  new_address;                   /*  The address the PC gave us (used after the answer is sent) */
static uint8_t  address_pending;               /*  1 = we must apply new_address soon */
static uint8_t  expect_line_coding;            /*  1 = the next EP0 packet from the PC holds 7 bytes of line coding */
static uint8_t  configured_value;              /*  0 = not configured yet, 1 = the PC finished configuring us */
static volatile uint8_t tx_busy;               /*  1 = a packet is waiting in the EP1 send buffer, do not overwrite it */

/* The PC tells us the serial settings. We store them but we ignore them: USB does not use a baud rate. */
static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };   /*  115200 baud (0x0001C200) speed in hex, 1 stop bit, no parity, 8 data bits */

static void EP0_SendChunk(void)                /*  Send the next piece (up to 64 bytes) of the data waiting on EP0 */
{
    uint16_t n = (ep0_tx_left > EP0_SIZE) ? (uint16_t)EP0_SIZE : ep0_tx_left;   /* This piece is 64 bytes or less */
    PMA_Write(EP0_TX_ADDR, ep0_tx_ptr, n);     /* Copy the piece into the EP0 send buffer */
    *BT_COUNT_TX(0) = n;                       /* Tell the hardware how many bytes to send */
    ep0_tx_ptr += n;                           /* Move our pointer past the piece */
    ep0_tx_left -= n;                          /* That many fewer bytes waiting */
    EP_SetTxStatus(0, STAT_VALID);             /* the hardware sends the piece when the PC asks for it, valid is like the traffic green light*/
}

static void EP0_SendData(const uint8_t *data, uint16_t len, uint16_t wlength)   /*  Answer a request with data */
{
    if (len > wlength)                         /* The PC says how much it accepts (wlength) */
    {
        len = wlength;                         /* Never send more than the PC asked for */
    }
    ep0_tx_ptr = data;                         /* Remember where the data is */
    ep0_tx_left = len;                         /* Remember how long it is */
    EP0_SendChunk();                           /* Send the first piece now (more pieces follow later if needed) */
	//Hardware sets the STAT_RX bits to NAK("Busy, don't talk to me") when a correct transfer has occurred (CTR_RX=1)
	/* Control Transfer (like Windows asking for your descriptors) is a 3-step handshake—and the final step is always 
	an empty "Thank you, got it!" packet sent from the PC back to your STM32.*/
    EP_SetRxStatus(0, STAT_VALID);             /* The PC will end with an empty packet: be ready to receive it */
}

static void EP0_SendZLP(void)                  /*  Answer with an empty packet (ZLP = zero length packet) = "OK, done" */
{
	//it is a new start and new address, forget any uncompleted operations
    ep0_tx_left = 0;                           /* Nothing else is waiting */
    *BT_COUNT_TX(0) = 0;                       /* The packet has 0 bytes */
    EP_SetTxStatus(0, STAT_VALID);             /* Open the endpoint so the packet goes out */
    EP_SetRxStatus(0, STAT_VALID);             /* Be ready for the next request from the PC */
}

static void EP0_Stall(void)                    /*  Answer "I do not support this request" */
{
    EP_SetTxStatus(0, STAT_STALL);             /* The next answer will be STALL (refuse) */
    EP_SetRxStatus(0, STAT_VALID);             /* But keep listening for the next request */
}

static void HandleGetDescriptor(uint16_t value, uint16_t wlength)   /*  The PC asks for one of our descriptors */
{
    uint8_t type = (uint8_t)(value >> 8);      /* The high byte of value says WHICH descriptor type */
    uint8_t index = (uint8_t)(value & 0xFFU);  /* The low byte says which one of that type */

    switch (type)                              /* Choose by type */
    {
    case 0x01:                                 /* Type 1 = device descriptor */
        EP0_SendData(DeviceDescriptor, sizeof(DeviceDescriptor), wlength);   /* Send our 18-byte ID card */
        break;
    case 0x02:                                 /* Type 2 = configuration descriptor */
        EP0_SendData(ConfigDescriptor, sizeof(ConfigDescriptor), wlength);   /* Send the 75 bytes (in 2 pieces if the PC asks for all) */
        break;
    /* ----  START: strings ---- */
    case 0x03:                                 /* Type 3 = string (text) descriptor */
        if (index == 0U)                       /* Text 0 = the language list */
        {
            EP0_SendData(LanguageDescriptor, sizeof(LanguageDescriptor), wlength);   /* Say "we speak English" */
        }
        else if (index < 3U)                   /* Text 1 or 2 = maker or product name */
        {
            uint16_t len = BuildString(StringTable[index]);   /* Build the descriptor in StringBuffer */
            EP0_SendData(StringBuffer, len, wlength);         /* Send it */
        }
        else                                   /* Any other text number does not exist */
        {
            EP0_Stall();                       /* Refuse */
        }
        break;
    /* ----  END ---- */
    default:                                   /* Anything else (device qualifier, BOS ...) */
        EP0_Stall();                           /* We do not have it: refuse */
        break;
    }
}

static void HandleSetup(const uint8_t *p)      /*  A SETUP packet (8 bytes) arrived: work out what the PC wants */
{
    uint8_t  bm    = p[0];                     /* Byte 0: request type (direction 1 bit, standard or class 2 bits , address 5 bits) */
    uint8_t  req   = p[1];                     /* Byte 1: the request number */
    uint16_t value = (uint16_t)(p[2] | (p[3] << 8));   /* Bytes 2-3: a parameter, low byte first */
    uint16_t wlen  = (uint16_t)(p[6] | (p[7] << 8));   /* Bytes 6-7: how many bytes the PC allows us to send back */

    ep0_tx_left = 0;                           /* A new request cancels anything we were still sending */
	//when the device send it waits the pc to ask for the coming packet and the pc can take control and send new request and ignore the rest of the reply
    expect_line_coding = 0;                    /* And cancels any waiting line-coding data */

    switch (bm & 0x60U)                        /* Bits 6-5 of the request type: 0 = standard, 1 = class (CDC) */
    {
    case 0x00:                                 /* ---- Standard requests (every USB device has them) as there are requests special for classes */
        switch (req)                           /* Choose by request number */
        {
        case 0x06:                             /* GET_DESCRIPTOR: "tell me about yourself" */
            HandleGetDescriptor(value, wlen);  /* Go and send the right descriptor */
            break;
        case 0x05:                             /* SET_ADDRESS: "your address is now N" */
		// Address 0 is (the default "waiting room" address for all new USB devices 
		/*You cannot change your address immediately when you receive the command. Because Windows sent the command to Address 0, so Windows is still 
		listening for your "OK, got it!" reply (the 0-byte Status ZLP) to come back from Address 0. If you changed USB->DADDR to 5 right away, your 
		STM32 would send its reply from Address 5 while Windows is waiting on Address 0, causing the handshake to fail! this design makes sense
		, assume the host is waiting to listen from the new address but the device addressing failed and the host have to go back listen to 0, so waiting 
		from device confirmation is understood*/
            new_address = (uint8_t)(value & 0x7FU);   /* Remember N (7 bits). Do NOT use it yet: our answer must go out at the OLD address. */
            address_pending = 1;               /* We will apply it after the answer is delivered */
            EP0_SendZLP();                     /* Answer "OK" with an empty packet */
            break;
        case 0x09:                             /* SET_CONFIGURATION: "start working" */
		    // casting to uint8_t will already take the low byte but it is more readable now and to avoid any compiler warning
            configured_value = (uint8_t)(value & 0xFFU);   /* Remember the configuration number. */
            if (configured_value != 0U)        /* A real configuration was selected, you can make more than one configuration and assign ID for them*/
            {
				/*USB uses alternating DATA0 / DATA1 packet tags to detect lost or duplicate packets. The USB rulebook requires both Windows and your 
				STM32 to start fresh at DATA0 the moment SET_CONFIGURATION runs. magine your PC sends a command to your STM32 and due to
				noise the nak didn't reach the host it will send the command again(duplication) then the device will detect a problem*/
                EP_ClearToggles(1);            /* EP1 data toggles start from 0 */
                EP_ClearToggles(2);            /* EP2 data toggles start from 0 */
                EP_SetRxStatus(1, STAT_VALID); /* EP1 may now receive bytes from the PC */
                EP_SetTxStatus(1, STAT_NAK);   /* EP1 has nothing to send yet: answer "not ready" */
                EP_SetTxStatus(2, STAT_NAK);   /* EP2 has nothing to send: answer "not ready" */
            }
            EP0_SendZLP();                     /* Answer "OK" */
            break;
        case 0x08:                             /* GET_CONFIGURATION: "which configuration is active?" */
            EP0_SendData(&configured_value, 1, wlen);   /* Send the 1-byte number */
            break;
        case 0x00: {                           /* GET_STATUS: "are you self-powered?" */
            static const uint8_t status[2] = { 0, 0 };  /* Answer 0,0 = nothing special */
            EP0_SendData(status, 2, wlen);     /* Send the 2 bytes */
            break;
        }
        case 0x01:                             /* CLEAR_FEATURE */
        case 0x03:                             /* SET_FEATURE */
        case 0x0B:                             /* SET_INTERFACE */
            EP0_SendZLP();                     /* We accept them and do nothing: answer "OK". you have only one configuration mode*/
			/*magine a USB Webcam plugged into your PC. Its Video Interface (Interface 1) has 3 modes (Alternate Settings):
              • Mode 0 (Alternate Setting 0): Camera Off (Uses 0 USB bandwidth so other devices have plenty of room).
              • Mode 1 (Alternate Setting 1): 720p Standard Video (Uses medium USB bandwidth).
			  usbser.sys (Serial COM Port): Always picks Mode 0—no thinking, no checking no matter other modes you put say with different max size.*/
            break;
        default:                               /* Unknown standard request */
            EP0_Stall();                       /* Refuse */
            break;
        }
        break;

    case 0x20:                                 /* ---- Class requests (the serial port requests) ---- */
        switch (req)                           /* Choose by request number */
        {
        case 0x20:                             /* SET_LINE_CODING: "here are the baud rate settings" (7 bytes follow) */
            expect_line_coding = 1;            /* The next packet from the PC holds the 7 bytes */
            EP_SetRxStatus(0, STAT_VALID);     /* Open the receiver to get them */
            break;
        case 0x21:                             /* GET_LINE_CODING: "tell me your settings" */
            EP0_SendData(line_coding, 7, wlen);   /* Send the stored 7 bytes */
            break;
        case 0x22:                             /* SET_CONTROL_LINE_STATE: DTR(Data Terminal Ready)/RTS(Request to Send) lines (PuTTY opening the port) */
		/*• Right now (Driver Initialization): Nobody has opened the COM port yet. Windows is simply initializing the virtual serial lines to a safe idle/off state (DTR = 0, RTS = 0).
            Later ( When you open the COM port in a terminal or Python script): Windows sends this exact same 0x22 command again, but with Value: 3 (0b11 = DTR = 1, RTS = 1) to signal 
	    	"A PC program has connected to the serial port!"*/
			/* DTR and RTS are pins in the rs232 pinout and usb must imulate them. 1. When a PC program (like PuTTY, or Arduino IDE) calls Windows' standard serial API
			(CreateFile("COM3")), Windows needs a way to pass that signal down to your USB device. Instead of toggling a physical pin on a DB9 connector, usbser.sys sends 
			a 0x22 USB packet with Bit 0 = DTR and Bit 1 = RTS. in this code we don't care about them*/
            EP0_SendZLP();                     /* Answer "OK" */
            break;
        default:                               /* Unknown class request */
            EP0_Stall();                       /* Refuse */
            break;
        }
        break;

    default:                                   /* ---- Vendor requests: we have none ---- */
        EP0_Stall();                           /* Refuse */
        break;
    }
}

static void EP0_Service(void)                  /*  Endpoint 0 finished a packet: handle it */
{
    uint32_t r = USB->EPR[0];                  /* Read the EP0 register once to see what happened */

    if ((r & USB_EPR_CTR_TX) != 0U)            /* A packet we sent was delivered to the PC */
    {
        EP_ClearCtrTx(0);                      /* Clear the flag */
        if (address_pending != 0U)             /* We were waiting to apply a new address */
        {
			/* Now the answer is delivered: start using the new address and make sure to keep the USB_DADDR_EF(usb enable) */
            USB->DADDR = USB_DADDR_EF | new_address;   
            address_pending = 0;               /* Done */
        }
        else if (ep0_tx_left != 0U)            /* More data is waiting (descriptor longer than 64 bytes) */
        {
            EP0_SendChunk();                   /* Send the next piece */
        }
    }

    if ((r & USB_EPR_CTR_RX) != 0U)            /* A packet arrived from the PC */
    {
        uint16_t n = (uint16_t)(*BT_COUNT_RX(0) & 0x3FFU);   /* How many bytes arrived (low 10 bits of the table entry) */
		//BT_COUNT_RX, when this register is used to decide the max size at the begining of the operation it uses different numbering method
		//but here just normal number say 11 is 3 and the biggest packet a full-speed USB device can ever send is 1023 bytes for isochronous.
		//in normal control, bulk and interrupt the largest is 64.
		//The largest case is BL_SIZE = 1 and NUM_BLOCK = 31, which gives 32 blocks of 32 bytes = 1024.
		//your buffer is only 512-byte buffer
        if ((r & USB_EPR_SETUP) != 0U)         /* It is a SETUP packet = a new request */
        {
            uint8_t pkt[8];                    /* Room for the 8 request bytes */
            PMA_Read(EP0_RX_ADDR, pkt, 8);     /* Copy them out of packet memory */
            EP_ClearCtrRx(0);                  /* Clear the "received" flag */
            HandleSetup(pkt);                  /* Work out what to do */
        }
        else                                   /* It is a normal data packet on EP0 */
        {
            if (expect_line_coding != 0U)      /* We were waiting for the line-coding bytes */
            {
                PMA_Read(EP0_RX_ADDR, line_coding, (n > 7U) ? 7U : n);   /* Store them (at most 7 bytes), change the line coding config */
                expect_line_coding = 0;        /* Got them */
                EP_ClearCtrRx(0);              /* Clear the "received" flag */
                EP0_SendZLP();                 /* Answer "OK" */
            }
            else                               /* It is just the empty packet that ends a data transfer */
            {
                EP_ClearCtrRx(0);              /* Clear the "received" flag */
                EP_SetRxStatus(0, STAT_VALID); /* Stay ready for the next request */
            }
        }
    }
}

/* ============================================================================ */
/* 5. ENDPOINT 1: the real serial data                                            */
/* ============================================================================ */
int USB_CDC_Send(const uint8_t *data, uint16_t len)    /*  Send bytes to the PC (up to 64) */
{
    if ((configured_value == 0U) || (tx_busy != 0U) || (len > EP1_SIZE))   /* Not configured, still busy, or too long? */
    {
        return 0;                              /* Refuse. The caller may try again later. */
    }
    PMA_Write(EP1_TX_ADDR, data, len);         /* 1) Copy the bytes into the EP1 send buffer */
    *BT_COUNT_TX(1) = len;                     /* 2) Tell the hardware how many bytes to send */
    tx_busy = 1;                               /* Mark the buffer as in use. it is application flag not hardware flag to prevent other parts of code from sending */
	// USB_EPR_STAT_TX automatically changes from VALID (11) to NAK (10) the exact instant the hardware finishes transmitting the packet but tx_busy faster and easier
    EP_SetTxStatus(1, STAT_VALID);             /* 3) LAST: open the endpoint. The hardware sends on the PC's next request. */
    return 1;                                  /* Accepted */
}

static void EP1_Service(void)                  /*  Endpoint 1 finished a packet: handle it */
{
    uint32_t r = USB->EPR[1];                  /* Read the EP1 register once to see what happened */

    if ((r & USB_EPR_CTR_TX) != 0U)            /* Our bytes reached the PC */
    {
        EP_ClearCtrTx(1);                      /* Clear the flag */
        tx_busy = 0;                           /* The send buffer is free again */
    }

    if ((r & USB_EPR_CTR_RX) != 0U)            /* The PC sent us bytes */
    {
        uint8_t buf[EP1_SIZE];                 /* Room for up to 64 bytes in normal RAM */
        uint16_t n = (uint16_t)(*BT_COUNT_RX(1) & 0x3FFU);   /* How many bytes arrived */
        if (n > EP1_SIZE)                      /* Safety: never copy more than the buffer holds */
        {
            n = EP1_SIZE;                      /* Cut it to 64 */
        }
        PMA_Read(EP1_RX_ADDR, buf, n);         /* 1) Copy the bytes out of packet memory FIRST */
        EP_ClearCtrRx(1);                      /* 2) Clear the "received" flag */
        EP_SetRxStatus(1, STAT_VALID);         /* 3) Only now allow the next packet (the hardware set the status to NAK by itself) */
        USB_CDC_OnReceive(buf, n);             /* Give the bytes to the application (written in Bootloader.c) */
    }
}

void USB_CDC_Flush(void)                       /* Wait until the byte we queued has really gone to the PC */
{
    uint32_t timeout = 2000000U;               /* A time limit, so we never wait forever if the PC stopped reading */
    while ((tx_busy != 0U) && (timeout != 0U)) /* While the send buffer is still in use and time is left */
    {
        USB_Poll();                            /* keep serving USB, so the PC can collect the byte */
        timeout--;                             /* One step of the time limit is used */
    }
}

/* ============================================================================ */
/* 6. BUS RESET, INIT, POLL                                                       */
/* ============================================================================ */
static void DelayRough(uint32_t ms)            /*  A rough wait. About 1 ms per count at 72 MHz. */
{
    while (ms != 0U)                           /* Repeat for every millisecond */
    {
        volatile uint32_t i;                   /* volatile = the compiler must not remove the loop */
        for (i = 0; i < 9000U; i++) { }        /* Do nothing 9000 times to burn time */
        ms--;                                  /* One millisecond done */
    }
}

static void USB_BusReset(void)                 /*  The PC reset the bus: rebuild everything from zero */
{
    USB->BTABLE = 0;                           /* The buffer table starts at byte 0 of packet memory */
	//This buffer table describes each endpoint buffer location and size and it must be aligned to an 8 byte boundary

//endpoint 0 is used at the begining of connection such as enumeration when there is nothing defined yet and it is the control endpoint from pc to device.
    *BT_ADDR_TX(0)  = EP0_TX_ADDR;             /* EP0: where its send buffer is */
    *BT_COUNT_TX(0) = 0;                       /* EP0: nothing to send yet */
    *BT_ADDR_RX(0)  = EP0_RX_ADDR;             /* EP0: where its receive buffer is */
    *BT_COUNT_RX(0) = RXCNT_64;                /* EP0: the receive buffer is 64 bytes */
	//during initialization, it configures the maximum buffer capacity (64 bytes) so the USB hardware knows how much memory 
	//is available to store incoming packets.

    *BT_ADDR_TX(1)  = EP1_TX_ADDR;             /* EP1: where its send buffer is */
    *BT_COUNT_TX(1) = 0;                       /* EP1: nothing to send yet */
    *BT_ADDR_RX(1)  = EP1_RX_ADDR;             /* EP1: where its receive buffer is */
    *BT_COUNT_RX(1) = RXCNT_64;                /* EP1: the receive buffer is 64 bytes */

    *BT_ADDR_TX(2)  = EP2_TX_ADDR;             /* EP2: where its send buffer is */
    *BT_COUNT_TX(2) = 0;                       /* EP2: nothing to send */
    *BT_ADDR_RX(2)  = 0;                       /* EP2: it never receives, so no receive buffer it is interrupt endpoint */
    *BT_COUNT_RX(2) = 0;                       /* EP2: no receive size */
	//interrupt endpoint is different from control endpoint the first is polled every specified time and can not receive.
	//the pc can talk any time it is the master it can send directly to ep0, interrupt don't need to receive anything.
	//why interrupt and control were made as different types. i think as the control is already sending commands and interrupt need to be fast.

    EP_Init(0, USB_EPR_TYPE_CONTROL);          /* Endpoint 0 is a control endpoint */
    EP_Init(1, USB_EPR_TYPE_BULK);             /* Endpoint 1 is a bulk endpoint (our serial data) */
    EP_Init(2, USB_EPR_TYPE_INTERRUPT);        /* Endpoint 2 is an interrupt endpoint (notifications, unused) */

    EP_SetRxStatus(0, STAT_VALID);             /* EP0 must listen: the first request is coming */
    EP_SetTxStatus(0, STAT_NAK);               /* EP0 has nothing to say yet */

    ep0_tx_left = 0;                           /* Forget any half-sent data */
    address_pending = 0;                       /* Forget any waiting address change */
    expect_line_coding = 0;                    /* Forget any waiting line coding */
    configured_value = 0;                      /* We are not configured any more */
    tx_busy = 0;                               /* The EP1 send buffer is free */

    USB->DADDR = USB_DADDR_EF;                 /* Enable the USB function with address 0 (the PC will give us a new one) */
}

void USB_ForceReconnect(void)                  /*  Fake unplug, then plug in: the PC then starts talking to us */
{
    GPIO_USB_DP_PullLow();                     /* Pull D+ to 0 V: the PC thinks the cable was removed */
    DelayRough(20);                           /* Stay unplugged for about 250 ms. Some USB host controllers
                                                 * and hubs need a longer gap than a few milliseconds to be sure this is a
                                                 * real detach and not electrical noise on the line. */
    GPIO_USB_DP_Release();                     /* Let go: the board's resistor lifts D+ to 3.3 V = "a device was plugged in" */
    DelayRough(10);                            // You need a tiny delay just to let the voltage on D+ rise cleanly through the 1.5 kΩ resistor before USB_Init() clears FRES
}

void USB_Init(void)                            /*  Power up the USB block. The USB clock switch must already be on. */
{
    USB->CNTR = USB_CNTR_FRES;                 /* Power on the analog part (PDWN = 0) but keep the block in reset (FRES = 1) */
    DelayRough(1);                             /* Wait for the analog part to start (it needs about 1 microsecond) */
    USB->CNTR = 0;                             /* Leave reset */
    USB->ISTR = 0;                             /* Clear all old events (writing 0 clears them) */
    USB->CNTR = USB_CNTR_CTRM | USB_CNTR_RESETM;   /* We want to see two events: "bus reset" and "packet finished". We never enable the interrupt line, we just read ISTR. */
}

void USB_Deinit(void)                          /* Switch USB off, so the application starts with a quiet chip */
{
    GPIO_USB_DP_PullLow();                     /* D+ low: the PC sees "unplugged" */
    USB->CNTR = USB_CNTR_FRES | USB_CNTR_PDWN; /* Hold the USB block in reset and power down its analog part */
    USB->ISTR = 0;                             /* Clear all events */
}

/*assume there is two EPs that need resolving say first one is setup to get describtor and we sent the response then both tx and rx status are cleared
 but the host will send empty packet after that so the code will resolve other endpoint during this time*/
void USB_Poll(void)                            /*  Call this again and again. It looks for USB events and handles them. */
{
    uint32_t istr = USB->ISTR;                 /* Read the event list */

    if ((istr & USB_ISTR_RESET) != 0U)         /* The PC reset the bus */
    {
        USB->ISTR = (~USB_ISTR_RESET) & 0xFFFFUL;   /* Clear that event: 0 on the RESET bit clears it, 1 on all other bits leaves them alone */
        USB_BusReset();                        /* Rebuild everything */
        return;                                /* Leave now. Packets are checked on the next call. */
    }

    if ((istr & USB_ISTR_CTR) != 0U)           /* A packet finished correctly */
    {
        uint8_t ep = (uint8_t)(istr & USB_ISTR_EP_ID);   /* Which endpoint was it? */
        if (ep == 0U)                          /* Endpoint 0 */
        {
            EP0_Service();                     /* Handle control traffic */
        }
        else if (ep == 1U)                     /* Endpoint 1 */
        {
            EP1_Service();                     /* Handle serial data */
        }
        else                                   /* Any other endpoint (we never expect it) */
        {
            USB->EPR[ep] = USB->EPR[ep] & EP_RW_MASK;   /* Write 0 on both flags = clear them, so we do not get stuck */
        }
    }
}
