/*
 * GPS test on ChibiOS, the operating system under ArduPilot, for the dotted sensor board of the STM32F407G-DISC1.
 * GPS TX -> PD9 (USART3 RX), GPS RX <- PD8 (USART3 TX). The report goes to gps_log in RAM, read it over the ST-LINK.
 * Green LED blinks = data, blue = position fix, red = fault.
 */
#include <string.h>
#include "ch.h"
#include "hal.h"
#include "chprintf.h"
#include "gps_parse.h"

#define LOG_SIZE 6144
char gps_log[LOG_SIZE];
static size_t log_n;
static struct gps_state gps;

static void say(const char *fmt, ...) {
  char b[200];
  va_list ap;

  va_start(ap, fmt);
  const int n = chvsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  const size_t len = strlen(b);
  (void)n;
  if (log_n + len + 1U > LOG_SIZE) { /* full: start again at the top */
    memset(gps_log, 0, sizeof gps_log);
    log_n = 0;
  }
  memcpy(gps_log + log_n, b, len);
  log_n += len;
}

struct probe {
  int up_us;   /* time to high with only the pull-up, -1 = stays low */
  int down_us; /* time to low with only the pull-down, -1 = stays high */
  int high;    /* percent high in 1.3 s, pull-down on */
  int edges;
};

static int wait_level(ioportid_t port, uint32_t pad, uint32_t level) {
  for (int us = 0; us < 20000; us += 2) {
    if (palReadPad(port, pad) == level) {
      return us;
    }
    chSysPolledDelayX(US2RTC(STM32_HCLK, 2));
  }
  return -1;
}

/*
 * Open wire: follows both pulls within microseconds. GPS with power: stays high against the pull-down.
 * Connected, but no power or a short to GND: stays low or rises slowly against the pull-up.
 */
static struct probe probe_pad(ioportid_t port, uint32_t pad) {
  struct probe p = {0, 0, 0, 0};
  uint32_t last;
  int total = 0;

  palSetPadMode(port, pad, PAL_MODE_INPUT_PULLDOWN);
  chThdSleepMilliseconds(50);
  palSetPadMode(port, pad, PAL_MODE_INPUT_PULLUP);
  p.up_us = wait_level(port, pad, PAL_HIGH);
  chThdSleepMilliseconds(50);
  palSetPadMode(port, pad, PAL_MODE_INPUT_PULLDOWN);
  p.down_us = wait_level(port, pad, PAL_LOW);
  last = palReadPad(port, pad);
  const systime_t start = chVTGetSystemTime();
  while (chVTTimeElapsedSinceX(start) < TIME_MS2I(1300)) {
    const uint32_t v = palReadPad(port, pad);
    p.high += (int)v;
    p.edges += (v != last);
    last = v;
    total++;
    chSysPolledDelayX(US2RTC(STM32_HCLK, 20));
  }
  p.high = (int)((int64_t)p.high * 100 / total);
  return p;
}

static const char *verdict(const struct probe *p) {
  if (p->edges > 20) {
    return "SIGNAL";
  }
  if (p->high > 90) {
    return "held high (GPS has power)";
  }
  if (p->up_us >= 0 && p->up_us < 50) {
    return "OPEN: nothing connected";
  }
  return "LOADED: GPS connected but without power, or short to GND";
}

/*
 * Listens on all pins of the ports A to E with the pull-down on: finds a GPS that is connected to the wrong pin.
 * If the sensor board is mounted from the other side, P1 and P2 change places and GPS TX is on PA13 (debug pin SWDIO).
 * All pins get their old mode back, so the ST-LINK works again after 3 seconds.
 */
static void find_signal(void) {
  static stm32_gpio_t *const port[5] = {GPIOA, GPIOB, GPIOC, GPIOD, GPIOE};
  static uint16_t edges[5][16], highs[5][16];
  uint32_t moder[5], pupdr[5], last[5];
  int total = 0, found = 0;

  memset(edges, 0, sizeof edges);
  memset(highs, 0, sizeof highs);
  for (int i = 0; i < 5; i++) {
    moder[i] = port[i]->MODER;
    pupdr[i] = port[i]->PUPDR;
    port[i]->PUPDR = 0xAAAAAAAAU;
    port[i]->MODER = 0U;
  }
  chThdSleepMilliseconds(20);
  for (int i = 0; i < 5; i++) {
    last[i] = port[i]->IDR;
  }
  const systime_t start = chVTGetSystemTime();
  while (chVTTimeElapsedSinceX(start) < TIME_MS2I(2500)) {
    for (int i = 0; i < 5; i++) {
      const uint32_t now = port[i]->IDR, diff = now ^ last[i];
      last[i] = now;
      for (int b = 0; b < 16; b++) {
        highs[i][b] += (now >> b) & 1U;
        edges[i][b] += (diff >> b) & 1U;
      }
    }
    total++;
    chSysPolledDelayX(US2RTC(STM32_HCLK, 40));
  }
  for (int i = 0; i < 5; i++) {
    port[i]->PUPDR = pupdr[i];
    port[i]->MODER = moder[i];
  }
  say("All pins, pull-down on, %d samples. Not low:", total);
  for (int i = 0; i < 5; i++) {
    for (int b = 0; b < 16; b++) {
      if (highs[i][b] > 0U) {
        say(" P%c%d=%d%%/%d", 'A' + i, b, highs[i][b] * 100 / total, edges[i][b]);
        found++;
      }
    }
  }
  say("%s\n", found ? " (percent high/edges)" : " none");
}

static void run(int ms) {
  const systime_t start = chVTGetSystemTime();

  while (chVTTimeElapsedSinceX(start) < TIME_MS2I(ms)) {
    const msg_t c = sdGetTimeout(&SD3, TIME_MS2I(20));
    if (c >= 0) {
      gps_feed(&gps, (uint8_t)c);
    }
  }
}

static uint32_t find_baud(void) {
  static const uint32_t bauds[] = {9600, 38400, 57600, 115200, 4800, 19200};

  palSetPadMode(GPIOD, 8, PAL_MODE_ALTERNATE(7));
  palSetPadMode(GPIOD, 9, PAL_MODE_ALTERNATE(7) | PAL_STM32_PUPDR_PULLUP);
  for (size_t i = 0; i < sizeof bauds / sizeof bauds[0]; i++) {
    const SerialConfig cfg = {bauds[i], 0, USART_CR2_STOP1_BITS, 0, NULL, NULL};

    sdStop(&SD3);
    sdStart(&SD3, &cfg);
    gps_init(&gps);
    run(2300);
    if (gps.nmea_ok >= 2U) {
      return bauds[i];
    }
  }
  sdStop(&SD3);
  return 0;
}

int main(void) {
  static const uint8_t ask_ubx[] = {0xB5, 0x62, 0x0A, 0x04, 0x00, 0x00, 0x0E, 0x34};
  static const char ask_pubx[] = "$PUBX,00*33\r\n";

  memset(gps_log, 0, sizeof gps_log); /* RAM keeps the old report over a reset */
  halInit();
  chSysInit();
  for (int round = 1;; round++) {
    say("=== GPS test on ChibiOS %s, round %d ===\n", CH_KERNEL_VERSION, round);
    const struct probe p9 = probe_pad(GPIOD, 9), p8 = probe_pad(GPIOD, 8);
    say("PD9 (GPS TX): up %d us, down %d us, %d %% high, %d edges -> %s\n", p9.up_us, p9.down_us, p9.high, p9.edges, verdict(&p9));
    say("PD8 (GPS RX): up %d us, down %d us, %d %% high, %d edges -> %s\n", p8.up_us, p8.down_us, p8.high, p8.edges, verdict(&p8));
    if (p8.edges > 20 && p9.edges <= 20) {
      say("-> RX and TX are SWAPPED\n");
    }
    if (p9.edges <= 20) {
      find_signal();
    }
    const uint32_t baud = find_baud();
    if (baud == 0U) {
      palSetPad(GPIOD, GPIOD_LED5);
      palClearPad(GPIOD, GPIOD_LED4);
      palClearPad(GPIOD, GPIOD_LED6);
      say("RESULT: FAIL, no GPS text at any baud rate\n\n");
      continue;
    }
    palClearPad(GPIOD, GPIOD_LED5);
    gps.nmea_bad = 0;
    for (int silent = 0, asked = 0; silent < 3;) {
      const uint32_t ok = gps.nmea_ok, bytes = gps.bytes;

      if (gps.replies == 0U) {
        sdWrite(&SD3, ask_ubx, sizeof ask_ubx);
        sdWrite(&SD3, (const uint8_t *)ask_pubx, sizeof ask_pubx - 1U);
        asked++;
      }
      run(2000);
      silent = (gps.nmea_ok == ok) ? silent + 1 : 0;
      palTogglePad(GPIOD, GPIOD_LED4);
      palWritePad(GPIOD, GPIOD_LED6, gps.fix ? PAL_HIGH : PAL_LOW);
      say("%u baud, %u bytes/s, %u good, %u bad | answers %u (asked %d) %s | UTC %s | %d in view, best %d dBHz | fix %d, %d used\n",
          baud, (gps.bytes - bytes) / 2U, gps.nmea_ok, gps.nmea_bad, gps.replies, asked, gps.version,
          gps.utc[0] ? gps.utc : "-", gps.sats_view, gps.snr_max, gps.fix, gps.sats_used);
      say("RESULT: GPS TX %s, GPS RX %s, position %s\n", silent ? "SILENT" : "PASS",
          gps.replies ? "PASS" : (asked < 4 ? "checking" : "no answer"), gps.fix ? "PASS" : "waiting for satellites");
    }
    say("The GPS stopped talking\n\n");
  }
}
