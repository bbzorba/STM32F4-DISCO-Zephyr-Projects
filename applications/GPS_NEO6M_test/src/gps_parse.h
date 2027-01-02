/* Byte by byte parser for the output of a u-blox NEO-6M: NMEA sentences and UBX frames. No hardware access. */
#ifndef GPS_PARSE_H
#define GPS_PARSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GPS_LINE_MAX 128 /* NMEA 0183 allows 82, the answer PUBX,00 is longer */
#define GPS_UBX_MAX  512

struct gps_state {
	/* counters */
	uint32_t bytes;
	uint32_t nmea_ok;
	uint32_t nmea_bad; /* wrong checksum or broken sentence */
	uint32_t replies;  /* answers to our questions: UBX-MON-VER or PUBX,00 */
	/* content */
	char version[31]; /* software version from UBX-MON-VER */
	char utc[9];      /* hh:mm:ss, empty = unknown */
	bool fix;
	int sats_used;
	int sats_view;    /* all systems of the last GSV round */
	int snr_max;      /* dBHz */
	int hdop_x10;
	int32_t lat_e5, lon_e5; /* degrees x 100000, valid only with fix */
	/* parser */
	char line[GPS_LINE_MAX];
	size_t n;
	bool in_line;
	uint8_t ubx_pos; /* 0 = not in a frame */
	uint8_t cls, id, ck_a, ck_b;
	bool ck_ok;
	uint16_t ubx_len, ubx_n;
	char ubx_text[30];
	int snr_round;
};

void gps_init(struct gps_state *g);
void gps_feed(struct gps_state *g, uint8_t c);

#endif
