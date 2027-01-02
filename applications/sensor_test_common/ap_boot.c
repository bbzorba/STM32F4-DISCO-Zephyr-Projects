#include "ap_boot.h"

#include <soc.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

/* values of ArduPilot, libraries/AP_HAL_ChibiOS/hwdef/common/stm32_util.h */
#define RTC_BOOT_HOLD 0xb0070001U
#define RTC_BOOT_FAST 0xb0070002U

void ap_boot_restart(bool stay)
{
	RCC->APB1ENR |= RCC_APB1ENR_PWREN;
	(void)RCC->APB1ENR;
	PWR->CR |= PWR_CR_DBP;
	while ((PWR->CR & PWR_CR_DBP) == 0U) {
	}
	if ((RCC->BDCR & RCC_BDCR_RTCEN) == 0U) {
		if ((RCC->BDCR & RCC_BDCR_RTCSEL) == 0U) {
			RCC->BDCR |= RCC_BDCR_RTCSEL_1; /* LSI */
		}
		RCC->BDCR |= RCC_BDCR_RTCEN;
	}
	RTC->BKP0R = stay ? RTC_BOOT_HOLD : RTC_BOOT_FAST;
	(void)RTC->BKP0R;
	k_msleep(100);
	sys_reboot(SYS_REBOOT_COLD);
}
