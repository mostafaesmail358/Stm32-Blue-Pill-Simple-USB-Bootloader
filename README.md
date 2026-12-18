# Stm32-Blue-Pill-Simple-USB-Bootloader
This repo is a simple bootloader for stm32 blue pill board. the code uses BOOT1 jumper on the board to decide whether jumping to the app or starting the bootloader.
the usb.c driver file was made by claude code to be as simple as possible to understand the communication procedures between the pc and the board.
please make sure to make the app name app.bin and write the right com port from device manager.

notice that the LED Blink App(app.bin) linker script file start address is not the flash start address as this is the place of the bootloader code and we have to shift the application start address to new address via its linker script file.

the file "toggle with 'a' capture is a wire shark file to show a simple enumeration and sending data between the pc and the blue pill board. 
