/* Text over the micro-USB port (CN5). Output is dropped while no terminal is open. */
#ifndef USB_CONSOLE_H
#define USB_CONSOLE_H

int usb_console_init(void);

/* Handles "reboot -b" (sent by uploader.py) and "reboot". Returns any other single key, or 0. */
char usb_console_poll(void);

#endif
