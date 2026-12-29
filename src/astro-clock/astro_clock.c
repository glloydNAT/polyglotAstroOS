/*
 * astro-clock -- Direct /dev/fb0 Astrological Wheel & Ephemeris Clock
 * Uses pure C99/musl + ephemera (eph-1as.bin) with zero X11/SDL/FreeType.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ephemeris/ephemeris.h"
#include "font8x8.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RAD2DEG (180.0 / M_PI)
#define DEG2RAD (M_PI / 180.0)

/* Palette (0x00RRGGBB for simplefb a8r8g8b8) */
#define COL_BG         0x080C18
#define COL_PANEL      0x0F1526
#define COL_BORDER     0x283556
#define COL_WHEEL_BG   0x0B1020
#define COL_RING       0x3C4D75
#define COL_RING_HI    0x6C82B5
#define COL_TEXT       0xE6ECFF
#define COL_MUTED      0x8A99BF
#define COL_GOLD       0xFFD166
#define COL_CYAN       0x4CC9F0
#define COL_GREEN      0x06D6A0
#define COL_RED        0xFF5A5F
#define COL_MAGENTA    0xD96BFF
#define COL_BLUE       0x5B9BFF
#define COL_FIRE       0xFF7B54
#define COL_EARTH      0x6BCB77
#define COL_AIR        0xFFD93D
#define COL_WATER      0x4D96FF
#define COL_MOON_DARK  0x1A2238
#define COL_MOON_LIT   0xEAEFF7

static const char *SIGN_ABBR[12] = {
    "ARI","TAU","GEM","CAN","LEO","VIR",
    "LIB","SCO","SAG","CAP","AQU","PIS"
};

static const uint32_t SIGN_COL[12] = {
    COL_FIRE, COL_EARTH, COL_AIR, COL_WATER,
    COL_FIRE, COL_EARTH, COL_AIR, COL_WATER,
    COL_FIRE, COL_EARTH, COL_AIR, COL_WATER
};

typedef struct {
    int eph_id;
    const char *abbr;
    uint32_t color;
} BodyDef;

static const BodyDef BODIES[] = {
    { EPH_SUN,       "Su", 0xFFD166 },
    { EPH_MOON,      "Mo", 0xE6EEFF },
    { EPH_MERCURY,   "Me", 0x80ED99 },
    { EPH_VENUS,     "Ve", 0xFFAFCC },
    { EPH_MARS,      "Ma", 0xFF5A5F },
    { EPH_JUPITER,   "Ju", 0xF4A261 },
    { EPH_SATURN,    "Sa", 0xBDB2FF },
    { EPH_URANUS,    "Ur", 0x4CC9F0 },
    { EPH_NEPTUNE,   "Ne", 0x5B9BFF },
    { EPH_PLUTO,     "Pl", 0xC77DFF },
    { EPH_MEAN_NODE, "NN", 0x90E0EF },
};
#define NUM_BODIES ((int)(sizeof(BODIES) / sizeof(BODIES[0])))

typedef struct {
    int width;
    int height;
    int stride_px;
    int bpp;
    uint32_t *back;
    uint8_t *fb_map;
    size_t fb_size;
    size_t line_len;
} Framebuf;

#define CONFIG_PATH "/run/astro-clock.conf"

typedef struct {
    int64_t base_epoch;
    int tz_offset_min; /* JS getTimezoneOffset(): UTC - local in minutes */
    double lat_deg;
    double lon_deg;
    struct timespec mono_start;
    int cfg_has_file;
    struct timespec cfg_mtime;
    off_t cfg_size;
    ino_t cfg_ino;
} BootConfig;

static volatile sig_atomic_t g_running = 1;
static volatile sig_atomic_t g_reload = 0;
static void on_sig(int sig) { (void)sig; g_running = 0; }
static void on_hup(int sig) { (void)sig; g_reload = 1; }

/* ---- low-level drawing primitives ---- */

static inline void put_px(Framebuf *fb, int x, int y, uint32_t col) {
    if ((unsigned)x < (unsigned)fb->width && (unsigned)y < (unsigned)fb->height)
        fb->back[y * fb->stride_px + x] = col;
}

static void fill_rect(Framebuf *fb, int x, int y, int w, int h, uint32_t col) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > fb->width ? fb->width : x + w;
    int y1 = y + h > fb->height ? fb->height : y + h;
    for (int j = y0; j < y1; j++) {
        uint32_t *row = fb->back + j * fb->stride_px;
        for (int i = x0; i < x1; i++) row[i] = col;
    }
}

static void draw_rect(Framebuf *fb, int x, int y, int w, int h, uint32_t col) {
    fill_rect(fb, x, y, w, 1, col);
    fill_rect(fb, x, y + h - 1, w, 1, col);
    fill_rect(fb, x, y, 1, h, col);
    fill_rect(fb, x + w - 1, y, 1, h, col);
}

static void draw_line(Framebuf *fb, int x0, int y0, int x1, int y1, uint32_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_px(fb, x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_circle(Framebuf *fb, int cx, int cy, int r, uint32_t col) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        put_px(fb, cx + x, cy + y, col); put_px(fb, cx + y, cy + x, col);
        put_px(fb, cx - y, cy + x, col); put_px(fb, cx - x, cy + y, col);
        put_px(fb, cx - x, cy - y, col); put_px(fb, cx - y, cy - x, col);
        put_px(fb, cx + y, cy - x, col); put_px(fb, cx + x, cy - y, col);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

static void fill_circle(Framebuf *fb, int cx, int cy, int r, uint32_t col) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) put_px(fb, cx + dx, cy + dy, col);
        }
    }
}

static void draw_char(Framebuf *fb, int x, int y, unsigned char c, uint32_t col) {
    const uint8_t *glyph;
    if (c == 0xB0 || c == 127) glyph = font8x8_deg;
    else if (c >= 32 && c <= 126) glyph = font8x8_basic[c - 32];
    else return;
    for (int row = 0; row < 8; row++) {
        uint8_t bits = glyph[row];
        for (int col_i = 0; col_i < 8; col_i++) {
            if (bits & (1u << col_i)) put_px(fb, x + col_i, y + row, col);
        }
    }
}

static void draw_str(Framebuf *fb, int x, int y, const char *s, uint32_t col) {
    int cx = x;
    while (*s) {
        draw_char(fb, cx, y, (unsigned char)*s, col);
        cx += 8;
        s++;
    }
}

/* ---- angle / time helpers ---- */

static double norm_rad(double a) {
    double two_pi = 2.0 * M_PI;
    a = fmod(a, two_pi);
    if (a < 0.0) a += two_pi;
    return a;
}

static double ang_diff_deg(double a_deg, double b_deg) {
    double d = fabs(fmod(a_deg - b_deg + 360.0, 360.0));
    return d > 180.0 ? 360.0 - d : d;
}

/* Convert ecliptic longitude to screen angle:
 * ASC sits at 9 o'clock (pi), signs increase counter-clockwise on screen. */
static double lon_to_screen(double lon_rad, double asc_rad) {
    return M_PI - (lon_rad - asc_rad);
}

static void format_dms_short(double lon_rad, char *buf, size_t sz) {
    int sign, deg, min;
    double sec;
    eph_split_longitude(norm_rad(lon_rad), &sign, &deg, &min, &sec);
    int s = (int)(sec + 0.5);
    if (s >= 60) { s = 0; min++; }
    if (min >= 60) { min = 0; deg++; }
    if (deg >= 30) { deg = 0; sign = (sign + 1) % 12; }
    snprintf(buf, sz, "%02d\x7f%02d'%02d\"", deg, min, s);
}

static void civil_from_epoch(int64_t epoch_sec, int *yr, int *mo, int *da,
                             int *hr, int *mi, int *sc) {
    time_t t = (time_t)epoch_sec;
    struct tm tm_buf;
    gmtime_r(&t, &tm_buf);
    *yr = tm_buf.tm_year + 1900;
    *mo = tm_buf.tm_mon + 1;
    *da = tm_buf.tm_mday;
    *hr = tm_buf.tm_hour;
    *mi = tm_buf.tm_min;
    *sc = tm_buf.tm_sec;
}

static void parse_cmdline(BootConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->base_epoch = (int64_t)time(NULL);
    cfg->tz_offset_min = 0;
    cfg->lat_deg = 40.7128;   /* fallback: NYC */
    cfg->lon_deg = -74.0060;
    clock_gettime(CLOCK_MONOTONIC, &cfg->mono_start);

    FILE *f = fopen("/proc/cmdline", "r");
    if (!f) return;
    char line[1024];
    if (fgets(line, sizeof(line), f)) {
        char *p;
        if ((p = strstr(line, "astro_epoch="))) cfg->base_epoch = strtoll(p + 12, NULL, 10);
        if ((p = strstr(line, "astro_tz=")))    cfg->tz_offset_min = (int)strtol(p + 9, NULL, 10);
        if ((p = strstr(line, "astro_lat=")))   cfg->lat_deg = strtod(p + 10, NULL);
        if ((p = strstr(line, "astro_lon=")))   cfg->lon_deg = strtod(p + 10, NULL);
    }
    fclose(f);
}

static char *trim_ws(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

static int parse_config_file(BootConfig *cfg, const char *path, int force) {
    struct stat st;
    if (stat(path, &st) != 0) {
        cfg->cfg_has_file = 0;
        return 0;
    }

    if (!force && cfg->cfg_has_file &&
        st.st_mtim.tv_sec == cfg->cfg_mtime.tv_sec &&
        st.st_mtim.tv_nsec == cfg->cfg_mtime.tv_nsec &&
        st.st_size == cfg->cfg_size &&
        st.st_ino == cfg->cfg_ino) {
        return 0;
    }

    FILE *f = fopen(path, "r");
    if (!f) return 0;

    char line[256];
    int updated = 0;
    while (fgets(line, sizeof(line), f)) {
        char *s = trim_ws(line);
        if (*s == '\0' || *s == '#') continue;

        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim_ws(s);
        char *val = trim_ws(eq + 1);
        if (*val == '\0') continue;

        if (strcmp(key, "lat") == 0 || strcmp(key, "astro_lat") == 0) {
            errno = 0;
            char *end = NULL;
            double v = strtod(val, &end);
            if (errno == 0 && end && *end == '\0' && isfinite(v) && v >= -90.0 && v <= 90.0) {
                cfg->lat_deg = v;
                updated = 1;
            }
        } else if (strcmp(key, "lon") == 0 || strcmp(key, "astro_lon") == 0) {
            errno = 0;
            char *end = NULL;
            double v = strtod(val, &end);
            if (errno == 0 && end && *end == '\0' && isfinite(v) && v >= -180.0 && v <= 180.0) {
                cfg->lon_deg = v;
                updated = 1;
            }
        } else if (strcmp(key, "tz") == 0 || strcmp(key, "astro_tz") == 0) {
            errno = 0;
            char *end = NULL;
            long v = strtol(val, &end, 10);
            if (errno == 0 && end && *end == '\0') {
                cfg->tz_offset_min = (int)v;
                updated = 1;
            }
        } else if (strcmp(key, "epoch") == 0 || strcmp(key, "astro_epoch") == 0) {
            errno = 0;
            char *end = NULL;
            long long v = strtoll(val, &end, 10);
            if (errno == 0 && end && *end == '\0') {
                cfg->base_epoch = (int64_t)v;
                clock_gettime(CLOCK_MONOTONIC, &cfg->mono_start);
                updated = 1;
            }
        }
    }
    fclose(f);

    cfg->cfg_has_file = 1;
    cfg->cfg_mtime = st.st_mtim;
    cfg->cfg_size = st.st_size;
    cfg->cfg_ino = st.st_ino;
    return updated;
}

static int64_t current_epoch(const BootConfig *cfg) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t elapsed = (int64_t)(now.tv_sec - cfg->mono_start.tv_sec);
    if (elapsed < 0) elapsed = 0;
    return cfg->base_epoch + elapsed;
}

static const char *moon_phase_name(double elong_deg) {
    if (elong_deg < 22.5 || elong_deg >= 337.5) return "New Moon";
    if (elong_deg < 67.5)  return "Waxing Crescent";
    if (elong_deg < 112.5) return "First Quarter";
    if (elong_deg < 157.5) return "Waxing Gibbous";
    if (elong_deg < 202.5) return "Full Moon";
    if (elong_deg < 247.5) return "Waning Gibbous";
    if (elong_deg < 292.5) return "Last Quarter";
    return "Waning Crescent";
}

/* ---- main frame render ---- */

static void render_frame(Framebuf *fb, const BootConfig *cfg, int eph_ok,
                         double *cached_ecl_jd, char *cached_ecl_str, size_t ecl_sz) {
    int64_t now_utc = current_epoch(cfg);
    int64_t now_loc = now_utc - (int64_t)cfg->tz_offset_min * 60;

    int uyr, umo, uda, uhr, umi, usc;
    int lyr, lmo, lda, lhr, lmi, lsc;
    civil_from_epoch(now_utc, &uyr, &umo, &uda, &uhr, &umi, &usc);
    civil_from_epoch(now_loc, &lyr, &lmo, &lda, &lhr, &lmi, &lsc);

    double day_frac = uda + (uhr + (umi + usc / 60.0) / 60.0) / 24.0;
    double jd_ut = eph_julian_date(uyr, umo, day_frac);

    eph_observer obs;
    obs.latitude = cfg->lat_deg * DEG2RAD;
    obs.longitude = cfg->lon_deg * DEG2RAD;
    obs.elevation = 0.0;

    double cusps[12] = {0};
    double asc = 0.0, mc = 0.0;
    int hret = eph_houses(jd_ut, &obs, EPH_HOUSES_PLACIDUS, cusps);
    const char *hname = (hret == 1) ? "Porphyry*" : "Placidus";
    eph_asc_mc(jd_ut, &obs, &asc, &mc);

    double lst_rad = norm_rad(eph_sidereal_time(jd_ut) + obs.longitude);
    double lst_hrs = lst_rad * RAD2DEG / 15.0;
    int lst_h = (int)lst_hrs;
    int lst_m = (int)((lst_hrs - lst_h) * 60.0);
    int lst_s = (int)(((lst_hrs - lst_h) * 60.0 - lst_m) * 60.0);

    /* Clear screen */
    fill_rect(fb, 0, 0, fb->width, fb->height, COL_BG);

    /* Header panel */
    fill_rect(fb, 4, 4, fb->width - 8, 36, COL_PANEL);
    draw_rect(fb, 4, 4, fb->width - 8, 36, COL_BORDER);

    char hdr1[96], hdr2[96];
    int tz_sign = cfg->tz_offset_min <= 0 ? '+' : '-';
    int tz_abs = abs(cfg->tz_offset_min);
    snprintf(hdr1, sizeof(hdr1),
             "LOC %04d-%02d-%02d %02d:%02d:%02d UTC%c%02d:%02d  UTC %02d:%02d:%02d  JD %.5f",
             lyr, lmo, lda, lhr, lmi, lsc, tz_sign, tz_abs / 60, tz_abs % 60,
             uhr, umi, usc, jd_ut);
    snprintf(hdr2, sizeof(hdr2),
             "LST %02d:%02d:%02d  LAT %+6.2f LON %+7.2f  %-9s [TROPICAL]",
             lst_h, lst_m, lst_s, cfg->lat_deg, cfg->lon_deg, hname);
    draw_str(fb, 12, 11, hdr1, COL_TEXT);
    draw_str(fb, 12, 24, hdr2, COL_CYAN);

    /* Left pane: circular zodiac wheel */
    fill_rect(fb, 4, 44, 314, 380, COL_PANEL);
    draw_rect(fb, 4, 44, 314, 380, COL_BORDER);

    const int cx = 161, cy = 234;
    const int r_outer = 148;
    const int r_sign  = 124;
    const int r_house = 104;
    const int r_body  = 86;
    const int r_asp   = 68;

    fill_circle(fb, cx, cy, r_outer, COL_WHEEL_BG);
    draw_circle(fb, cx, cy, r_outer, COL_RING_HI);
    draw_circle(fb, cx, cy, r_sign,  COL_RING);
    draw_circle(fb, cx, cy, r_house, COL_RING);
    draw_circle(fb, cx, cy, r_asp,   0x232F4D);

    /* 12 Zodiac sign sectors + tick marks */
    for (int i = 0; i < 12; i++) {
        double a = lon_to_screen((double)i * 30.0 * DEG2RAD, asc);
        int x0 = cx + (int)lround(cos(a) * r_sign);
        int y0 = cy + (int)lround(sin(a) * r_sign);
        int x1 = cx + (int)lround(cos(a) * r_outer);
        int y1 = cy + (int)lround(sin(a) * r_outer);
        draw_line(fb, x0, y0, x1, y1, COL_RING);

        /* Degree ticks at 10° and 20° */
        for (int t = 10; t <= 20; t += 10) {
            double ta = lon_to_screen(((double)i * 30.0 + t) * DEG2RAD, asc);
            draw_line(fb,
                      cx + (int)lround(cos(ta) * (r_sign)),
                      cy + (int)lround(sin(ta) * (r_sign)),
                      cx + (int)lround(cos(ta) * (r_sign + 5)),
                      cy + (int)lround(sin(ta) * (r_sign + 5)),
                      0x314063);
        }

        double amid = lon_to_screen(((double)i * 30.0 + 15.0) * DEG2RAD, asc);
        int lx = cx + (int)lround(cos(amid) * ((r_outer + r_sign) / 2)) - 12;
        int ly = cy + (int)lround(sin(amid) * ((r_outer + r_sign) / 2)) - 4;
        draw_str(fb, lx, ly, SIGN_ABBR[i], SIGN_COL[i]);
    }

    /* 12 House cusps */
    for (int h = 0; h < 12; h++) {
        double ca = lon_to_screen(cusps[h], asc);
        int is_angle = (h == 0 || h == 3 || h == 6 || h == 9);
        uint32_t col = is_angle ? COL_GOLD : 0x35466C;
        int x0 = cx + (int)lround(cos(ca) * r_asp);
        int y0 = cy + (int)lround(sin(ca) * r_asp);
        int x1 = cx + (int)lround(cos(ca) * r_sign);
        int y1 = cy + (int)lround(sin(ca) * r_sign);
        draw_line(fb, x0, y0, x1, y1, col);
        if (is_angle) {
            draw_line(fb, x0 + 1, y0, x1 + 1, y1, col);
        }

        double next_c = cusps[(h + 1) % 12];
        double span = fmod(next_c - cusps[h] + 2.0 * M_PI, 2.0 * M_PI);
        double hmid = lon_to_screen(cusps[h] + span * 0.5, asc);
        int hx = cx + (int)lround(cos(hmid) * ((r_sign + r_house) / 2)) - 4;
        int hy = cy + (int)lround(sin(hmid) * ((r_sign + r_house) / 2)) - 4;
        char hbuf[4];
        snprintf(hbuf, sizeof(hbuf), "%d", h + 1);
        draw_str(fb, hx - (h >= 9 ? 4 : 0), hy, hbuf, is_angle ? COL_GOLD : COL_MUTED);
    }

    /* Horizon / Meridian labels */
    draw_str(fb, cx - r_outer - 8, cy - 12, "AC", COL_GOLD);
    draw_str(fb, cx + r_outer - 8, cy - 12, "DC", COL_MUTED);
    draw_str(fb, cx - 8, cy - r_outer - 12, "MC", COL_GOLD);
    draw_str(fb, cx - 8, cy + r_outer + 4,  "IC", COL_MUTED);

    /* Compute planetary positions */
    double lons[NUM_BODIES] = {0};
    double spds[NUM_BODIES] = {0};
    int valid[NUM_BODIES] = {0};
    for (int i = 0; i < NUM_BODIES; i++) {
        eph_position pos;
        if (eph_ok && eph_position_apparent_ut(BODIES[i].eph_id, jd_ut, &pos) == 0) {
            lons[i] = norm_rad(pos.longitude);
            spds[i] = pos.longitude_speed * RAD2DEG;
            valid[i] = 1;
        }
    }

    /* Thin aspect lines across center (inner circle) */
    for (int i = 0; i < NUM_BODIES; i++) {
        if (!valid[i]) continue;
        for (int j = i + 1; j < NUM_BODIES; j++) {
            if (!valid[j]) continue;
            if (BODIES[i].eph_id == EPH_MEAN_NODE || BODIES[j].eph_id == EPH_MEAN_NODE) continue;
            double d = ang_diff_deg(lons[i] * RAD2DEG, lons[j] * RAD2DEG);
            uint32_t acol = 0;
            if (fabs(d - 0.0) <= 6.0)        acol = 0x997D33; /* conjunction */
            else if (fabs(d - 60.0) <= 4.0)  acol = 0x266A80; /* sextile */
            else if (fabs(d - 90.0) <= 6.0)  acol = 0x8F2D36; /* square */
            else if (fabs(d - 120.0) <= 6.0) acol = 0x1B7A58; /* trine */
            else if (fabs(d - 180.0) <= 6.0) acol = 0x7A3899; /* opposition */
            if (acol) {
                double a1 = lon_to_screen(lons[i], asc);
                double a2 = lon_to_screen(lons[j], asc);
                draw_line(fb,
                          cx + (int)lround(cos(a1) * r_asp),
                          cy + (int)lround(sin(a1) * r_asp),
                          cx + (int)lround(cos(a2) * r_asp),
                          cy + (int)lround(sin(a2) * r_asp),
                          acol);
            }
        }
    }

    /* Plot planets on wheel with slight radial staggering for close conjunctions */
    int placed_r[NUM_BODIES];
    for (int i = 0; i < NUM_BODIES; i++) {
        if (!valid[i]) continue;
        int rr = r_body;
        for (int j = 0; j < i; j++) {
            if (!valid[j]) continue;
            if (ang_diff_deg(lons[i] * RAD2DEG, lons[j] * RAD2DEG) < 10.0) {
                if (placed_r[j] == rr) rr = (rr == r_body) ? r_body - 13 : r_body + 8;
            }
        }
        placed_r[i] = rr;
        double a = lon_to_screen(lons[i], asc);
        int tx = cx + (int)lround(cos(a) * r_house);
        int ty = cy + (int)lround(sin(a) * r_house);
        draw_line(fb,
                  tx, ty,
                  cx + (int)lround(cos(a) * r_asp),
                  cy + (int)lround(sin(a) * r_asp),
                  0x2E3D60);
        fill_circle(fb,
                    cx + (int)lround(cos(a) * r_asp),
                    cy + (int)lround(sin(a) * r_asp),
                    2, BODIES[i].color);

        int px = cx + (int)lround(cos(a) * rr) - 8;
        int py = cy + (int)lround(sin(a) * rr) - 4;
        draw_str(fb, px, py, BODIES[i].abbr, BODIES[i].color);
    }

    /* Right pane: planetary data table */
    fill_rect(fb, 322, 44, 314, 380, COL_PANEL);
    draw_rect(fb, 322, 44, 314, 380, COL_BORDER);
    draw_str(fb, 330, 54, "BD SGN DEG'MIN\"  HS  SPD(d)  R", COL_GOLD);
    fill_rect(fb, 328, 66, 302, 1, COL_BORDER);

    for (int i = 0; i < NUM_BODIES; i++) {
        int ry = 76 + i * 28;
        if (i % 2 == 1) fill_rect(fb, 326, ry - 5, 306, 22, 0x131B30);
        if (!valid[i]) {
            char line[48];
            snprintf(line, sizeof(line), "%-2s  -- no ephemeris data --", BODIES[i].abbr);
            draw_str(fb, 330, ry, line, COL_MUTED);
            continue;
        }
        int sign;
        eph_split_longitude(lons[i], &sign, NULL, NULL, NULL);
        char dms[24];
        format_dms_short(lons[i], dms, sizeof(dms));
        double hpos = eph_house_position(cusps, lons[i]);
        int hnum = (int)floor(hpos);
        if (hnum < 1) hnum = 1;
        if (hnum > 12) hnum = 12;
        int retro = spds[i] < 0.0;

        char row_main[64];
        snprintf(row_main, sizeof(row_main), "%-2s %s %-9s %02d %+7.3f",
                 BODIES[i].abbr, SIGN_ABBR[sign], dms, hnum, spds[i]);
        draw_str(fb, 330, ry, row_main, COL_TEXT);
        draw_str(fb, 330, ry, BODIES[i].abbr, BODIES[i].color);
        draw_str(fb, 330 + 3 * 8, ry, SIGN_ABBR[sign], SIGN_COL[sign]);
        if (retro) draw_str(fb, 330 + 31 * 8, ry, "[R]", COL_RED);
    }

    /* Footer info inside right pane bottom */
    fill_rect(fb, 328, 386, 302, 1, COL_BORDER);
    char ang_line[64];
    int asign, msign;
    char adms[24], mdms[24];
    eph_split_longitude(norm_rad(asc), &asign, NULL, NULL, NULL);
    eph_split_longitude(norm_rad(mc), &msign, NULL, NULL, NULL);
    format_dms_short(asc, adms, sizeof(adms));
    format_dms_short(mc, mdms, sizeof(mdms));
    snprintf(ang_line, sizeof(ang_line), "ASC %s %s  MC %s %s",
             SIGN_ABBR[asign], adms, SIGN_ABBR[msign], mdms);
    draw_str(fb, 330, 396, ang_line, COL_GOLD);

    /* Footer bar: lunar phase + next eclipse */
    fill_rect(fb, 4, 428, fb->width - 8, 48, COL_PANEL);
    draw_rect(fb, 4, 428, fb->width - 8, 48, COL_BORDER);

    double illum = 0.0, elong_deg = 0.0;
    if (eph_ok) {
        eph_phenomena mp;
        if (eph_phenomena_ut(EPH_MOON, jd_ut, &mp) == 0) {
            illum = mp.phase;
        }
        if (valid[0] && valid[1]) {
            elong_deg = fmod((lons[1] - lons[0]) * RAD2DEG + 360.0, 360.0);
        }
    }

    char mstr[80];
    snprintf(mstr, sizeof(mstr), "MOON: %-15s  ILLUM %5.1f%%  ELONG %5.1f\x7f",
             moon_phase_name(elong_deg), illum * 100.0, elong_deg);
    draw_str(fb, 12, 435, mstr, COL_TEXT);

    /* Lunar phase progress bar */
    const int bx = 12, by = 450, bw = 200, bh = 14;
    fill_rect(fb, bx, by, bw, bh, COL_MOON_DARK);
    draw_rect(fb, bx, by, bw, bh, COL_BORDER);
    int fillw = (int)lround((elong_deg / 360.0) * (bw - 2));
    if (fillw > 0) fill_rect(fb, bx + 1, by + 1, fillw, bh - 2, COL_MOON_LIT);

    /* Cache next eclipse (recompute only once per day) */
    if (eph_ok && (fabs(jd_ut - *cached_ecl_jd) > 0.5 || cached_ecl_str[0] == '\0')) {
        *cached_ecl_jd = jd_ut;
        eph_solar_eclipse se;
        eph_lunar_eclipse le;
        int sr = eph_solar_eclipse_next_ut(jd_ut, 1, &se);
        int lr = eph_lunar_eclipse_next_ut(jd_ut, 1, &le);
        if (sr == 0 && (lr != 0 || se.maximum <= le.maximum)) {
            int ey, em; double ed;
            eph_calendar_date(se.maximum, &ey, &em, &ed);
            const char *t = (se.type & EPH_ECLIPSE_TOTAL) ? "Total" :
                            (se.type & EPH_ECLIPSE_ANNULAR) ? "Annular" :
                            (se.type & EPH_ECLIPSE_HYBRID) ? "Hybrid" : "Partial";
            snprintf(cached_ecl_str, ecl_sz, "NEXT ECLIPSE: %s Solar %04d-%02d-%02d",
                     t, ey, em, (int)ed);
        } else if (lr == 0) {
            int ey, em; double ed;
            eph_calendar_date(le.maximum, &ey, &em, &ed);
            const char *t = (le.type & EPH_ECLIPSE_TOTAL) ? "Total" :
                            (le.type & EPH_ECLIPSE_PARTIAL) ? "Partial" : "Penumbral";
            snprintf(cached_ecl_str, ecl_sz, "NEXT ECLIPSE: %s Lunar %04d-%02d-%02d",
                     t, ey, em, (int)ed);
        } else {
            snprintf(cached_ecl_str, ecl_sz, "NEXT ECLIPSE: unavailable");
        }
    }
    draw_str(fb, 226, 453, cached_ecl_str[0] ? cached_ecl_str : "NEXT ECLIPSE: --", COL_CYAN);

    /* Present back buffer -> /dev/fb0 */
    if (fb->fb_map) {
        size_t copy_bytes = (size_t)fb->width * 4;
        for (int y = 0; y < fb->height; y++) {
            memcpy(fb->fb_map + (size_t)y * fb->line_len,
                   fb->back + (size_t)y * fb->stride_px,
                   copy_bytes);
        }
    }
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGHUP, on_hup);

    BootConfig cfg;
    parse_cmdline(&cfg);
    parse_config_file(&cfg, CONFIG_PATH, 1);

    const char *eph_path = "/usr/share/ephemera/eph-1as.bin";
    int eph_ok = (eph_load_file(eph_path) == 0);
    if (!eph_ok) {
        fprintf(stderr, "astro-clock: warning: failed to load %s\n", eph_path);
    }

    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "astro-clock: failed to open /dev/fb0: %s\n", strerror(errno));
        return 1;
    }

    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) < 0 ||
        ioctl(fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
        fprintf(stderr, "astro-clock: fb ioctl failed: %s\n", strerror(errno));
        close(fd);
        return 1;
    }

    Framebuf fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = (int)vinfo.xres;
    fb.height = (int)vinfo.yres;
    fb.bpp = (int)vinfo.bits_per_pixel;
    fb.line_len = finfo.line_length;
    fb.stride_px = fb.width;
    fb.fb_size = finfo.smem_len;
    fb.fb_map = mmap(NULL, fb.fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb.fb_map == MAP_FAILED) {
        fprintf(stderr, "astro-clock: mmap failed: %s\n", strerror(errno));
        close(fd);
        return 1;
    }

    fb.back = calloc((size_t)fb.width * (size_t)fb.height, sizeof(uint32_t));
    if (!fb.back) {
        munmap(fb.fb_map, fb.fb_size);
        close(fd);
        return 1;
    }

    double cached_ecl_jd = -1.0;
    char cached_ecl_str[64] = {0};

    while (g_running) {
        int force = 0;
        if (g_reload) {
            g_reload = 0;
            force = 1;
        }
        parse_config_file(&cfg, CONFIG_PATH, force);
        render_frame(&fb, &cfg, eph_ok, &cached_ecl_jd, cached_ecl_str, sizeof(cached_ecl_str));
        sleep(1);
    }

    free(fb.back);
    munmap(fb.fb_map, fb.fb_size);
    close(fd);
    return 0;
}
