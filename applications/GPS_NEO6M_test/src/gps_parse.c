#include "gps_parse.h"

#include <stdlib.h>
#include <string.h>

#define MAX_FIELDS 26

void gps_init(struct gps_state *g)
{
	memset(g, 0, sizeof(*g));
}

static int hex(char c)
{
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	return -1;
}

/* "12.34" with 3 digits -> 12340. The Zephyr minimal libc has no strtod. */
static int64_t scaled(const char *v, int digits)
{
	int64_t x = 0;

	for (; *v >= '0' && *v <= '9'; v++) {
		x = x * 10 + (*v - '0');
	}
	if (*v == '.') {
		v++;
	}
	while (digits-- > 0) {
		x *= 10;
		if (*v >= '0' && *v <= '9') {
			x += *v++ - '0';
		}
	}
	return x;
}

/* ddmm.mmmm -> degrees x 100000 */
static int32_t degrees_e5(const char *v, const char *hemi)
{
	const int64_t x = scaled(v, 5); /* ddmm x 100000 */
	const int64_t d = x / 10000000;
	const int32_t r = (int32_t)(d * 100000 + (x - d * 10000000 + 30) / 60);

	return (*hemi == 'S' || *hemi == 'W') ? -r : r;
}

static void set_time(struct gps_state *g, const char *t)
{
	if (strlen(t) < 6U) {
		g->utc[0] = '\0';
		return;
	}
	const char s[9] = {t[0], t[1], ':', t[2], t[3], ':', t[4], t[5], '\0'};

	memcpy(g->utc, s, sizeof(s));
}

/* s: sentence without '$' and checksum, is changed */
static void sentence(struct gps_state *g, char *s)
{
	char *f[MAX_FIELDS];
	int n = 0;

	f[n++] = s;
	for (; *s != '\0'; s++) {
		if (*s == ',') {
			*s = '\0';
			if (n == MAX_FIELDS) {
				break;
			}
			f[n++] = s + 1;
		}
	}
	if (strcmp(f[0], "PUBX") == 0) {
		/* the question itself has only 2 fields: not an answer if PD8 touches PD9 */
		if (n > 10 && strcmp(f[1], "00") == 0) {
			g->replies++;
		}
		return;
	}
	if (strlen(f[0]) != 5U) {
		return;
	}
	const char *type = f[0] + 2;

	if (strcmp(type, "GGA") == 0 && n >= 9) {
		set_time(g, f[1]);
		g->fix = atoi(f[6]) > 0;
		g->sats_used = atoi(f[7]);
		g->hdop_x10 = (int)scaled(f[8], 1);
		if (g->fix) {
			g->lat_e5 = degrees_e5(f[2], f[3]);
			g->lon_e5 = degrees_e5(f[4], f[5]);
		}
	} else if (strcmp(type, "GSV") == 0 && n >= 4) {
		if (atoi(f[2]) == 1) {
			g->snr_round = 0;
		}
		for (int i = 7; i < n; i += 4) {
			const int snr = atoi(f[i]);

			if (snr > g->snr_round) {
				g->snr_round = snr;
			}
		}
		if (strcmp(f[1], f[2]) == 0) { /* last sentence of the round */
			g->sats_view = atoi(f[3]);
			g->snr_max = g->snr_round;
		}
	}
}

static void line_done(struct gps_state *g)
{
	size_t n = g->n;
	uint8_t x = 0;

	if (n > 0 && g->line[n - 1] == '\r') {
		n--;
	}
	g->in_line = false;
	if (n < 4U || g->line[n - 3] != '*') {
		g->nmea_bad++;
		return;
	}
	for (size_t i = 0; i < n - 3U; i++) {
		x ^= (uint8_t)g->line[i];
	}
	const int h = hex(g->line[n - 2]), l = hex(g->line[n - 1]);

	if (h < 0 || l < 0 || (h * 16 + l) != x) {
		g->nmea_bad++;
		return;
	}
	g->line[n - 3] = '\0';
	g->nmea_ok++;
	sentence(g, g->line);
}

static void ubx_sum(struct gps_state *g, uint8_t c)
{
	g->ck_a = (uint8_t)(g->ck_a + c);
	g->ck_b = (uint8_t)(g->ck_b + g->ck_a);
}

static void ubx(struct gps_state *g, uint8_t c)
{
	switch (g->ubx_pos) {
	case 1:
		if (c != 0x62U) {
			g->ubx_pos = (c == 0xB5U) ? 1 : 0;
			return;
		}
		g->ck_a = g->ck_b = 0;
		break;
	case 2:
		g->cls = c;
		ubx_sum(g, c);
		break;
	case 3:
		g->id = c;
		ubx_sum(g, c);
		break;
	case 4:
		g->ubx_len = c;
		ubx_sum(g, c);
		break;
	case 5:
		g->ubx_len |= (uint16_t)(c << 8);
		ubx_sum(g, c);
		if (g->ubx_len > GPS_UBX_MAX) {
			g->ubx_pos = 0;
			return;
		}
		g->ubx_n = 0;
		memset(g->ubx_text, 0, sizeof(g->ubx_text));
		if (g->ubx_len == 0U) {
			g->ubx_pos = 7;
			return;
		}
		break;
	case 6:
		ubx_sum(g, c);
		if (g->ubx_n < sizeof(g->ubx_text)) {
			g->ubx_text[g->ubx_n] = (char)c;
		}
		if (++g->ubx_n < g->ubx_len) {
			return;
		}
		break;
	case 7:
		g->ck_ok = (c == g->ck_a);
		break;
	default:
		if (g->ck_ok && c == g->ck_b && g->cls == 0x0AU && g->id == 0x04U && g->ubx_len >= 40U) {
			g->replies++;
			for (size_t i = 0; i < sizeof(g->ubx_text); i++) {
				const char t = g->ubx_text[i];

				g->version[i] = (t == '\0' || (t >= ' ' && t <= '~')) ? t : '?';
			}
		}
		g->ubx_pos = 0;
		return;
	}
	g->ubx_pos++;
}

void gps_feed(struct gps_state *g, uint8_t c)
{
	g->bytes++;
	if (g->ubx_pos > 0U) {
		ubx(g, c);
		return;
	}
	if (c == 0xB5U) {
		g->in_line = false;
		g->ubx_pos = 1;
		return;
	}
	if (c == '$') {
		if (g->in_line) {
			g->nmea_bad++;
		}
		g->in_line = true;
		g->n = 0;
		return;
	}
	if (!g->in_line) {
		return;
	}
	if (c == '\n') {
		line_done(g);
		return;
	}
	if ((c < ' ' && c != '\r') || c > '~' || g->n >= sizeof(g->line) - 1U) {
		g->nmea_bad++;
		g->in_line = false;
		return;
	}
	g->line[g->n++] = (char)c;
}
