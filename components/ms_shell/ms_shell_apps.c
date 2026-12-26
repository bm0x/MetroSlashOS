#include "ms_shell.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * 1. NATIVE CALCULATOR LOGIC (Core 0, zero heap)
 * ============================================================================ */

static void calc_format_double(double v, char *out, size_t out_sz)
{
    if (!isfinite(v)) {
        snprintf(out, out_sz, "%s", "ERROR");
        return;
    }
    if (fabs(v) < 1e-12) v = 0.0;
    if (fabs(v) >= 1e11 || (fabs(v) > 0.0 && fabs(v) < 1e-6)) {
        snprintf(out, out_sz, "%.4e", v);
        return;
    }
    snprintf(out, out_sz, "%.6f", v);
    char *dot = strchr(out, '.');
    if (dot) {
        char *end = out + strlen(out) - 1;
        while (end > dot && *end == '0') *end-- = '\0';
        if (end == dot) *end = '\0';
    }
}

void ms_calc_init(ms_calc_state_t *c)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->display, sizeof(c->display), "%s", "0");
    c->fresh_entry = true;
}

static void calc_apply_pending(ms_calc_state_t *c, double rhs)
{
    switch (c->pending_op) {
        case '+': c->acc += rhs; break;
        case '-': c->acc -= rhs; break;
        case '*': c->acc *= rhs; break;
        case '/':
            if (fabs(rhs) < 1e-12) {
                c->error = true;
                snprintf(c->display, sizeof(c->display), "%s", "DIV/0 ERR");
                return;
            }
            c->acc /= rhs;
            break;
        default:
            c->acc = rhs;
            break;
    }
    calc_format_double(c->acc, c->display, sizeof(c->display));
}

void ms_calc_press(ms_calc_state_t *c, char key)
{
    if (!c) return;
    if (key == 'C') { ms_calc_init(c); return; }
    if (c->error) ms_calc_init(c);

    if (key >= '0' && key <= '9') {
        if (c->fresh_entry || strcmp(c->display, "0") == 0) {
            c->display[0] = key;
            c->display[1] = '\0';
            c->fresh_entry = false;
        } else {
            size_t len = strlen(c->display);
            if (len < 14) {
                c->display[len]     = key;
                c->display[len + 1] = '\0';
            }
        }
        return;
    }

    if (key == '.') {
        if (c->fresh_entry) {
            snprintf(c->display, sizeof(c->display), "%s", "0.");
            c->fresh_entry = false;
        } else if (!strchr(c->display, '.')) {
            size_t len = strlen(c->display);
            if (len < 14) {
                c->display[len]     = '.';
                c->display[len + 1] = '\0';
            }
        }
        return;
    }

    if (key == '<') {
        size_t len = strlen(c->display);
        if (c->fresh_entry || len <= 1 || (len == 2 && c->display[0] == '-')) {
            snprintf(c->display, sizeof(c->display), "%s", "0");
            c->fresh_entry = true;
        } else {
            c->display[len - 1] = '\0';
        }
        return;
    }

    if (key == 'S') {
        double cur = -strtod(c->display, NULL);
        calc_format_double(cur, c->display, sizeof(c->display));
        return;
    }

    if (key == '%') {
        double cur = strtod(c->display, NULL) * 0.01;
        calc_format_double(cur, c->display, sizeof(c->display));
        c->fresh_entry = true;
        return;
    }

    if (key == '+' || key == '-' || key == '*' || key == '/') {
        double cur = strtod(c->display, NULL);
        if (c->pending_op != 0 && !c->fresh_entry) {
            calc_apply_pending(c, cur);
            if (c->error) return;
        } else {
            c->acc = cur;
        }
        c->pending_op  = key;
        c->fresh_entry = true;
        char num_buf[20];
        calc_format_double(c->acc, num_buf, sizeof(num_buf));
        snprintf(c->expr, sizeof(c->expr), "%s %c", num_buf, key);
        return;
    }

    if (key == '=' && c->pending_op != 0) {
        double rhs = strtod(c->display, NULL);
        char lhs_buf[12], rhs_buf[12];
        calc_format_double(c->acc, lhs_buf, sizeof(lhs_buf));
        calc_format_double(rhs, rhs_buf, sizeof(rhs_buf));
        char op = c->pending_op;
        calc_apply_pending(c, rhs);
        if (!c->error) {
            snprintf(c->expr, sizeof(c->expr), "%s %c %s =", lhs_buf, op, rhs_buf);
        }
        c->pending_op  = 0;
        c->fresh_entry = true;
    }
}

/* ============================================================================
 * 2. NATIVE CALENDAR MATH & SPANISH HOME DATE FORMATTER (Core 0)
 * ============================================================================ */

static const char *s_wday_es[7] = {
    "LUNES", "MARTES", "MIERCOLES", "JUEVES", "VIERNES", "SABADO", "DOMINGO"
};
static const char *s_mon_es[12] = {
    "ENE", "FEB", "MAR", "ABR", "MAY", "JUN", "JUL", "AGO", "SEP", "OCT", "NOV", "DIC"
};

static bool is_leap_year(int y)
{
    return ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
}

static uint8_t month_days(int y, int m)
{
    static const uint8_t dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    if (m == 2 && is_leap_year(y)) return 29;
    return dm[m - 1];
}

static uint8_t day_of_week_mon0(int y, int m, int d)
{
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    int sun0 = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    return (uint8_t)((sun0 + 6) % 7);
}

static void format_home_date(ms_cal_state_t *cal)
{
    uint8_t wd = day_of_week_mon0(cal->today_year, cal->today_month, cal->today_day);
    cal->today_wday = wd;
    uint8_t mi = (cal->today_month >= 1 && cal->today_month <= 12) ? (uint8_t)(cal->today_month - 1) : 0;
    snprintf(cal->home_date, sizeof(cal->home_date), "%s %u %s",
             s_wday_es[wd % 7], (unsigned)cal->today_day, s_mon_es[mi]);
}

void ms_cal_set_view(ms_cal_state_t *cal, int year, int month)
{
    if (!cal) return;
    if (year < 2000) year = 2000;
    if (year > 2099) year = 2099;
    if (month < 1)   month = 1;
    if (month > 12)  month = 12;
    cal->view_year     = (int16_t)year;
    cal->view_month    = (uint8_t)month;
    cal->first_wday    = day_of_week_mon0(year, month, 1);
    cal->days_in_month = month_days(year, month);
}

void ms_cal_init(ms_cal_state_t *cal, int year, int month, int day)
{
    memset(cal, 0, sizeof(*cal));
    cal->today_year  = (int16_t)year;
    cal->today_month = (uint8_t)month;
    cal->today_day   = (uint8_t)day;
    format_home_date(cal);
    ms_cal_set_view(cal, year, month);
}

void ms_cal_step_month(ms_cal_state_t *cal, int delta)
{
    if (!cal) return;
    int y = cal->view_year;
    int m = (int)cal->view_month + delta;
    while (m < 1)  { m += 12; y--; }
    while (m > 12) { m -= 12; y++; }
    ms_cal_set_view(cal, y, m);
}

void ms_cal_sync_now(ms_cal_state_t *cal, int year, int month, int day, int hh, int mm, int ss, bool valid)
{
    if (!cal) return;
    bool first_sync = (!cal->time_valid && valid);
    cal->clock_hh   = (uint8_t)(hh % 24);
    cal->clock_mm   = (uint8_t)(mm % 60);
    cal->clock_ss   = (uint8_t)(ss % 60);
    cal->time_valid = valid;
    if (valid) {
        bool date_changed = (cal->today_day != (uint8_t)day ||
                             cal->today_month != (uint8_t)month ||
                             cal->today_year != (int16_t)year);
        cal->today_year  = (int16_t)year;
        cal->today_month = (uint8_t)month;
        cal->today_day   = (uint8_t)day;
        if (date_changed || first_sync) {
            format_home_date(cal);
        }
        if (first_sync) {
            ms_cal_set_view(cal, year, month);
        }
    }
}

/* ============================================================================
 * 3. NATIVE ON-SCREEN TOUCH KEYBOARD LOGIC (Core 0)
 * ============================================================================ */

static const char KBD_R0_NUM[11]  = "1234567890";
static const char KBD_R1_LOW[11]  = "qwertyuiop";
static const char KBD_R1_UP[11]   = "QWERTYUIOP";
static const char KBD_R1_SYM[11]  = "!@#$%^&*()";
static const char KBD_R2_LOW[10]  = "asdfghjkl";
static const char KBD_R2_UP[10]   = "ASDFGHJKL";
static const char KBD_R2_SYM[10]  = "-_=+[]{}:";
static const char KBD_R3_LOW[8]   = "zxcvbnm";
static const char KBD_R3_UP[8]    = "ZXCVBNM";
static const char KBD_R3_SYM[8]   = ".,?/;<>";

void ms_kbd_open(ms_kbd_state_t *k, ms_kbd_mode_t mode, const char *target, const char *initial_text)
{
    memset(k, 0, sizeof(*k));
    k->active = true;
    k->mode   = mode;
    if (mode == MS_KBD_NOTE_TITLE) {
        k->max_len = MS_NOTE_TITLE_MAX - 1;
    } else if (mode == MS_KBD_NOTE_BODY) {
        k->max_len = MS_NOTE_BODY_MAX - 1;
    } else {
        k->max_len = 47;
    }
    snprintf(k->target_ssid, sizeof(k->target_ssid), "%s", target ? target : "");
    if (initial_text && initial_text[0] != '\0') {
        snprintf(k->text, (size_t)k->max_len + 1U, "%s", initial_text);
        k->len = (uint8_t)strlen(k->text);
    }
}

static void kbd_append(ms_kbd_state_t *k, char ch)
{
    uint8_t lim = (k->max_len > 0 && k->max_len < sizeof(k->text)) ? k->max_len : (uint8_t)(sizeof(k->text) - 1);
    if (k->len < lim) {
        k->text[k->len++] = ch;
        k->text[k->len]   = '\0';
    }
}

int ms_kbd_handle_touch(ms_kbd_state_t *k, uint16_t x, uint16_t y)
{
    if (!k || !k->active) return 0;

    if (y >= 170 && y < 220) {
        int col = ((int)x - 16) / 77;
        if (col >= 0 && col < 10) kbd_append(k, KBD_R0_NUM[col]);
        return 0;
    }
    if (y >= 226 && y < 276) {
        int col = ((int)x - 16) / 77;
        if (col >= 0 && col < 10) {
            const char *row = k->symbols ? KBD_R1_SYM : (k->shift ? KBD_R1_UP : KBD_R1_LOW);
            kbd_append(k, row[col]);
            if (k->shift) k->shift = false;
        }
        return 0;
    }
    if (y >= 282 && y < 332) {
        int col = ((int)x - 54) / 77;
        if (col >= 0 && col < 9) {
            const char *row = k->symbols ? KBD_R2_SYM : (k->shift ? KBD_R2_UP : KBD_R2_LOW);
            kbd_append(k, row[col]);
            if (k->shift) k->shift = false;
        }
        return 0;
    }
    if (y >= 338 && y < 388) {
        if (x >= 16 && x < 118) { k->shift = !k->shift; return 0; }
        if (x >= 665 && x <= 784) {
            if (k->len > 0) k->text[--k->len] = '\0';
            return 0;
        }
        int col = ((int)x - 126) / 77;
        if (col >= 0 && col < 7) {
            const char *row = k->symbols ? KBD_R3_SYM : (k->shift ? KBD_R3_UP : KBD_R3_LOW);
            kbd_append(k, row[col]);
            if (k->shift) k->shift = false;
        }
        return 0;
    }
    if (y >= 396 && y <= 454) {
        if (x >= 16 && x < 146)   { k->symbols = !k->symbols; return 0; }
        if (x >= 154 && x < 468)  { kbd_append(k, ' '); return 0; }
        if (x >= 476 && x < 618)  { k->active = false; return -1; }
        if (x >= 626 && x <= 784) { k->active = false; return 1; }
    }
    return 0;
}

/* ============================================================================
 * 4. NOTIFICATIONS & NATIVE TERMINAL LOG BUFFER (Core 0)
 * ============================================================================ */

void ms_notif_push(ms_shell_state_t *st, uint8_t level, const char *msg)
{
    if (!st || !msg || msg[0] == '\0') return;
    int keep = (st->notif_count >= MS_NOTIF_MAX) ? (MS_NOTIF_MAX - 1) : st->notif_count;
    for (int i = keep; i > 0; i--) {
        st->notifs[i] = st->notifs[i - 1];
    }
    uint32_t hh = (st->cal.time_valid ? st->cal.clock_hh : (st->uptime_sec / 3600U)) % 24U;
    uint32_t mm = (st->cal.time_valid ? st->cal.clock_mm : (st->uptime_sec / 60U)) % 60U;
    snprintf(st->notifs[0].time_str, sizeof(st->notifs[0].time_str), "%02lu:%02lu",
             (unsigned long)hh, (unsigned long)mm);
    snprintf(st->notifs[0].text, sizeof(st->notifs[0].text), "%s", msg);
    st->notifs[0].level = level;
    if (st->notif_count < MS_NOTIF_MAX) st->notif_count++;
}

void ms_notif_clear(ms_shell_state_t *st)
{
    if (!st) return;
    st->notif_count = 0;
    memset(st->notifs, 0, sizeof(st->notifs));
}

void ms_term_push(ms_shell_state_t *st, const char *line)
{
    if (!st || !line) return;
    if (st->term_count >= MS_TERM_MAX) {
        for (int i = 0; i < MS_TERM_MAX - 1; i++) {
            memcpy(st->term_lines[i], st->term_lines[i + 1], sizeof(st->term_lines[0]));
        }
        snprintf(st->term_lines[MS_TERM_MAX - 1], sizeof(st->term_lines[0]), "%s", line);
    } else {
        snprintf(st->term_lines[st->term_count], sizeof(st->term_lines[0]), "%s", line);
        st->term_count++;
    }
}

void ms_term_clear(ms_shell_state_t *st)
{
    if (!st) return;
    st->term_count = 0;
    memset(st->term_lines, 0, sizeof(st->term_lines));
}
