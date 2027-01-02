/* Runs on the PC: gcc -Wall -Wextra -fsanitize=address,undefined -I../src test_gps_parse.c ../src/gps_parse.c -o t && ./t */
#include "gps_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad, count;
#define CHECK(x) do { count++; if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static void text(struct gps_state *g, const char *s)
{
	while (*s) {
		gps_feed(g, (uint8_t)*s++);
	}
}

/* adds the checksum */
static void nmea(struct gps_state *g, const char *body)
{
	char b[300];
	unsigned x = 0;

	for (const char *p = body; *p; p++) {
		x ^= (unsigned char)*p;
	}
	snprintf(b, sizeof(b), "$%s*%02X\r\n", body, x);
	text(g, b);
}

static size_t ubx_ver(uint8_t *f, const char *ver)
{
	size_t n = 0;
	uint8_t a = 0, b = 0;

	memset(f, 0, 48);
	f[n++] = 0xB5; f[n++] = 0x62; f[n++] = 0x0A; f[n++] = 0x04; f[n++] = 40; f[n++] = 0;
	memcpy(f + n, ver, strlen(ver));
	n += 40;
	for (size_t i = 2; i < n; i++) {
		a = (uint8_t)(a + f[i]);
		b = (uint8_t)(b + a);
	}
	f[n++] = a; f[n++] = b;
	return n;
}

int main(void)
{
	struct gps_state g;
	uint8_t f[64];

	/* example sentence with its published checksum, so the checksum rule is not only tested against itself */
	gps_init(&g);
	text(&g, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n");
	CHECK(g.nmea_ok == 1 && g.nmea_bad == 0 && g.fix && g.sats_used == 8 && g.hdop_x10 == 9);
	CHECK(strcmp(g.utc, "12:35:19") == 0);
	CHECK(g.lat_e5 == 4811730 && g.lon_e5 == 1151667);
	nmea(&g, "GPGGA,123520.00,3351.00000,S,15112.60000,W,1,05,2.35,1.0,M,0,M,,");
	CHECK(g.lat_e5 == -3385000 && g.lon_e5 == -15121000 && g.hdop_x10 == 23);

	/* no fix, cold start: empty fields */
	nmea(&g, "GPGGA,,,,,,0,00,99.99,,,,,,");
	CHECK(!g.fix && g.utc[0] == '\0' && g.sats_used == 0 && g.hdop_x10 == 999);

	/* errors */
	gps_init(&g);
	text(&g, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*48\r\n");
	CHECK(g.nmea_ok == 0 && g.nmea_bad == 1 && !g.fix);
	text(&g, "$GPTXT,cut of$GPTXT,x\r\n$\r\n$*\r\n");
	CHECK(g.nmea_ok == 0 && g.nmea_bad == 5);
	text(&g, "\xff\x80garbage without start\r\n");
	CHECK(g.nmea_bad == 5);

	/* satellites: three sentences, empty signal fields */
	gps_init(&g);
	nmea(&g, "GPGSV,2,1,06,01,40,083,21,02,17,308,,03,07,344,39,04,22,228,45");
	CHECK(g.sats_view == 0);
	nmea(&g, "GPGSV,2,2,06,05,40,083,12,06,17,308,");
	CHECK(g.sats_view == 6 && g.snr_max == 45);
	nmea(&g, "GPGSV,1,1,01,01,40,083,");
	CHECK(g.sats_view == 1 && g.snr_max == 0);

	/* answers */
	gps_init(&g);
	nmea(&g, "PUBX,00,081350.00,4717.113210,N,00833.915187,E,546.589,G3,2.1,2.0,0.007,77.52,0.007,,0.92,1.19,0.77,9,0,0");
	CHECK(g.replies == 1 && g.nmea_bad == 0);
	nmea(&g, "GPTXT,01,01,02,u-blox ag - www.u-blox.com");
	CHECK(g.replies == 1);
	size_t n = ubx_ver(f, "7.03 (45969)");
	for (size_t i = 0; i < n; i++) {
		gps_feed(&g, f[i]);
	}
	CHECK(g.replies == 2 && strcmp(g.version, "7.03 (45969)") == 0);
	f[10] ^= 1;
	for (size_t i = 0; i < n; i++) {
		gps_feed(&g, f[i]);
	}
	CHECK(g.replies == 2);
	nmea(&g, "GPGGA,,,,,,0,00,99.99,,,,,,"); /* text after a frame is still read */
	CHECK(g.nmea_bad == 0 && g.nmea_ok == 3);

	/* our own questions, looped back (PD8 touching PD9), are no answer */
	gps_init(&g);
	const uint8_t q[] = {0xB5, 0x62, 0x0A, 0x04, 0x00, 0x00, 0x0E, 0x34};
	for (size_t i = 0; i < sizeof(q); i++) {
		gps_feed(&g, q[i]);
	}
	text(&g, "$PUBX,00*33\r\n");
	CHECK(g.replies == 0);

	/* random bytes: no crash (sanitizer) and no false answer */
	srand(1);
	gps_init(&g);
	for (int i = 0; i < 3000000; i++) {
		gps_feed(&g, (uint8_t)((i & 1) ? rand() : "$*,\r\n\xB5\x62GPGSV,0123"[rand() % 17]));
	}
	CHECK(g.replies == 0);
	printf("%d checks, %d failed\n", count, bad);
	return bad != 0;
}
