/*
 * Test of the NEO-6M GPS module on the dotted sensor board of the STM32F407G-DISC1.
 *
 * GPS TX -> PD9 (USART3 RX), GPS RX <- PD8 (USART3 TX). Report on the micro-USB port (CN5).
 * Keys (then Enter): p = show or hide the position, r = start again.
 */
#include <stdlib.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/ring_buffer.h>

#include "gps_parse.h"
#include "usb_console.h"

#define GPS_UART DT_NODELABEL(usart3)
PINCTRL_DT_DEFINE(GPS_UART);

static const struct device *const gps_uart = DEVICE_DT_GET(GPS_UART);
static const struct gpio_dt_spec pd8 = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), gps_rx_gpios);
static const struct gpio_dt_spec pd9 = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), gps_tx_gpios);
static const struct gpio_dt_spec green = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec red = GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios);
static const struct gpio_dt_spec blue = GPIO_DT_SPEC_GET(DT_ALIAS(led3), gpios);

RING_BUF_DECLARE(rx, 2048);
static atomic_t uart_errors, rx_lost;
static struct gps_state gps;
static bool show_position, restart;

static const uint32_t bauds[] = {9600, 38400, 57600, 115200, 4800, 19200};

/* UBX-MON-VER poll and PUBX,00 poll: a module answers at least one of them if PD8 reaches its RX pin */
static const uint8_t ask_ubx[] = {0xB5, 0x62, 0x0A, 0x04, 0x00, 0x00, 0x0E, 0x34};
static const uint8_t ask_pubx[] = "$PUBX,00*33\r\n";

static void on_uart(const struct device *dev, void *user)
{
	uint8_t b[16];

	ARG_UNUSED(user);
	(void)uart_irq_update(dev);
	/*
	 * Always first, also without a byte: on the STM32F4 a pending overrun flag keeps the interrupt active
	 * for ever. The error interrupt itself stays off, it would do the same while reception is disabled.
	 */
	if (uart_err_check(dev) > 0) {
		atomic_inc(&uart_errors);
	}
	if (uart_irq_rx_ready(dev)) {
		const int n = uart_fifo_read(dev, b, sizeof(b));

		if (n > 0 && ring_buf_put(&rx, b, n) < (uint32_t)n) {
			atomic_inc(&rx_lost);
		}
	}
}

/* Level (percent high) and edges of both pins as plain inputs, pull-down on: an idle serial line is high. */
struct line {
	int high, edges;
};

static void wire_check(struct line *l8, struct line *l9)
{
	const struct gpio_dt_spec *p[2] = {&pd8, &pd9};
	struct line *l[2] = {l8, l9};
	int last[2], total = 0;

	uart_irq_rx_disable(gps_uart);
	for (int i = 0; i < 2; i++) {
		(void)gpio_pin_configure_dt(p[i], GPIO_INPUT | GPIO_PULL_DOWN);
		*l[i] = (struct line){0, 0};
	}
	k_msleep(5);
	for (int i = 0; i < 2; i++) {
		last[i] = gpio_pin_get_dt(p[i]);
	}
	/* 1.3 s: the module talks once per second */
	for (const int64_t end = k_uptime_get() + 1300; k_uptime_get() < end; total++) {
		for (int i = 0; i < 2; i++) {
			const int v = gpio_pin_get_dt(p[i]);

			l[i]->high += v;
			l[i]->edges += (v != last[i]);
			last[i] = v;
		}
		k_busy_wait(20);
	}
	for (int i = 0; i < 2; i++) {
		l[i]->high = l[i]->high * 100 / total;
	}
	(void)pinctrl_apply_state(PINCTRL_DT_DEV_CONFIG_GET(GPS_UART), PINCTRL_STATE_DEFAULT);
}

static void feed(void)
{
	uint8_t b[64];
	uint32_t n;

	while ((n = ring_buf_get(&rx, b, sizeof(b))) > 0U) {
		for (uint32_t i = 0; i < n; i++) {
			gps_feed(&gps, b[i]);
		}
	}
}

static void keys(void)
{
	const char c = usb_console_poll();

	if (c == 'p') {
		show_position = !show_position;
	} else if (c == 'r') {
		restart = true;
	}
}

static void run(int ms)
{
	for (const int64_t end = k_uptime_get() + ms; k_uptime_get() < end && !restart; k_msleep(10)) {
		feed();
		keys();
	}
	feed();
}

static bool set_baud(uint32_t baud)
{
	const struct uart_config c = {
		.baudrate = baud,
		.parity = UART_CFG_PARITY_NONE,
		.stop_bits = UART_CFG_STOP_BITS_1,
		.data_bits = UART_CFG_DATA_BITS_8,
		.flow_ctrl = UART_CFG_FLOW_CTRL_NONE,
	};

	uart_irq_rx_disable(gps_uart);
	if (uart_configure(gps_uart, &c) != 0) {
		return false;
	}
	ring_buf_reset(&rx);
	gps_init(&gps);
	uart_irq_rx_enable(gps_uart);
	return true;
}

static uint32_t find_baud(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(bauds) && !restart; i++) {
		if (!set_baud(bauds[i])) {
			continue;
		}
		run(2300);
		if (gps.nmea_ok >= 2U) {
			return bauds[i];
		}
	}
	return 0;
}

static void ask(void)
{
	for (size_t i = 0; i < sizeof(ask_ubx); i++) {
		uart_poll_out(gps_uart, ask_ubx[i]);
	}
	for (size_t i = 0; i < sizeof(ask_pubx) - 1U; i++) {
		uart_poll_out(gps_uart, ask_pubx[i]);
	}
}

static void no_data_help(const struct line *l8, const struct line *l9)
{
	printk("[1] GPS data on PD9 ......... FAIL\n");
	printk("    PD9: %d %% high, %d edges.  PD8: %d %% high, %d edges.\n", l9->high, l9->edges, l8->high, l8->edges);
	if (l9->edges > 20) {
		printk("    -> PD9 gets a signal, but no valid text. Check GND, or unusual baud rate.\n");
	} else if (l8->edges > 20) {
		printk("    -> The GPS talks on PD8: the RX and TX wires are SWAPPED.\n");
	} else if (l9->high > 90) {
		printk("    -> PD9 is held high, but the GPS says nothing. Check that it is the TX pin of the GPS.\n");
	} else {
		printk("    -> PD9 is low: no power at the GPS (5V, GND), or the wire PD9 - GPS TX is open.\n");
	}
	printk("RESULT: FAIL, trying again\n\n");
}

static void report(uint32_t baud, uint32_t bytes, int asked)
{
	const bool rx_path = gps.replies > 0U;

	printk("[1] GPS data on PD9 ......... %s %u baud, %u bytes/s\n", bytes > 0U ? "OK   " : "FAIL ", baud, bytes);
	printk("[2] Text without errors ..... %s %u good, %u bad, %ld UART errors, %ld lost\n",
	       (gps.nmea_bad * 20U <= gps.nmea_ok) ? "OK   " : "FAIL ", gps.nmea_ok, gps.nmea_bad,
	       (long)atomic_get(&uart_errors), (long)atomic_get(&rx_lost));
	if (rx_path) {
		printk("[3] GPS answers on PD8 ...... OK    %u answers %s\n", gps.replies, gps.version);
	} else {
		printk("[3] GPS answers on PD8 ...... %s asked %d times\n", asked < 4 ? "WAIT " : "FAIL ", asked);
		if (asked >= 4) {
			printk("    -> Check the wire PD8 - GPS RX. Some copies of the module never answer.\n");
		}
	}
	printk("[4] Time .................... %s %s\n", gps.utc[0] ? "OK   " : "WAIT ", gps.utc[0] ? gps.utc : "-");
	printk("[5] Satellites .............. %s %d in view, best signal %d dBHz\n",
	       gps.snr_max > 0 ? "OK   " : "WAIT ", gps.sats_view, gps.snr_max);
	printk("[6] Position fix ............ %s %d satellites used, HDOP %d.%d\n", gps.fix ? "OK   " : "WAIT ",
	       gps.sats_used, gps.hdop_x10 / 10, gps.hdop_x10 % 10);
	if (show_position && gps.fix) {
		const int la = gps.lat_e5, lo = gps.lon_e5;

		printk("    %s%d.%05d %s%d.%05d\n", la < 0 ? "-" : "", abs(la) / 100000, abs(la) % 100000,
		       lo < 0 ? "-" : "", abs(lo) / 100000, abs(lo) % 100000);
	}
	if (bytes == 0U) {
		printk("RESULT: FAIL, the GPS is silent\n\n");
		return;
	}
	printk("RESULT: wires %s, %s\n\n", rx_path ? "PASS" : (asked < 4 ? "checking" : "PD9 good, PD8 not proven"),
	       gps.fix ? "position PASS" : "waiting for a fix (window or outside, a cold start takes minutes)");
}

int main(void)
{
	(void)gpio_pin_configure_dt(&green, GPIO_OUTPUT_INACTIVE);
	(void)gpio_pin_configure_dt(&red, GPIO_OUTPUT_INACTIVE);
	(void)gpio_pin_configure_dt(&blue, GPIO_OUTPUT_INACTIVE);
	if (usb_console_init() != 0 || !device_is_ready(gps_uart)) {
		(void)gpio_pin_set_dt(&red, 1);
		return 0;
	}
	(void)uart_irq_callback_user_data_set(gps_uart, on_uart, NULL);

	while (true) {
		struct line l8, l9;
		int asked = 0;
		int64_t last_good;

		restart = false;
		printk("\n=== GPS NEO-6M test ===  (keys: p position, r restart)\nChecking the wires and the baud rate ...\n");
		wire_check(&l8, &l9);
		const uint32_t baud = find_baud();

		if (baud == 0U) {
			(void)gpio_pin_set_dt(&green, 0);
			(void)gpio_pin_set_dt(&blue, 0);
			(void)gpio_pin_set_dt(&red, 1);
			if (!restart) {
				no_data_help(&l8, &l9);
			}
			continue;
		}
		(void)gpio_pin_set_dt(&red, 0);
		atomic_clear(&uart_errors); /* the baud search causes errors */
		atomic_clear(&rx_lost);
		gps.nmea_bad = 0;
		last_good = k_uptime_get();
		while (!restart) {
			const uint32_t ok = gps.nmea_ok, bytes = gps.bytes;

			if (gps.replies == 0U) {
				ask();
				asked++;
			}
			run(2000);
			if (gps.nmea_ok != ok) {
				last_good = k_uptime_get();
				(void)gpio_pin_toggle_dt(&green);
			} else if (k_uptime_get() - last_good > 5000) {
				printk("The GPS stopped talking: loose wire or power?\n");
				break;
			}
			(void)gpio_pin_set_dt(&blue, gps.fix);
			report(baud, (gps.bytes - bytes) / 2U, asked);
		}
	}
	return 0;
}
