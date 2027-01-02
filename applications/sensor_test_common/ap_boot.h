/* Return to the ArduPilot bootloader, so that the next test can be uploaded over USB. */
#ifndef AP_BOOT_H
#define AP_BOOT_H

#include <stdbool.h>

/* Restart. stay = true: the bootloader waits for an upload. stay = false: it starts the app again. */
void ap_boot_restart(bool stay);

#endif
