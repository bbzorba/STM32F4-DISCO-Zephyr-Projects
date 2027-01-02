#include "usb_console.h"

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/usb/usb_device.h>

#include "ap_boot.h"

static const struct device *const cdc = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
static char line[16];
static size_t len;

int usb_console_init(void)
{
	if (!device_is_ready(cdc)) {
		return -ENODEV;
	}
#ifdef CONFIG_USB_DEVICE_STACK
	return usb_enable(NULL);
#else
	return 0; /* simulation: console on a normal UART */
#endif
}

char usb_console_poll(void)
{
	unsigned char c;

	while (uart_poll_in(cdc, &c) == 0) {
		if (c == '\r' || c == '\n') {
			const size_t n = len;

			line[len] = '\0';
			len = 0;
			if (strcmp(line, "reboot -b") == 0) {
				ap_boot_restart(true);
			} else if (strcmp(line, "reboot") == 0) {
				ap_boot_restart(false);
			} else if (n == 1U) {
				return line[0];
			}
		} else if (len < sizeof(line) - 1U) {
			line[len++] = (char)c;
		} else {
			len = 0; /* not one of our commands */
		}
	}
	return 0;
}
