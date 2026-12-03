#include "link_protocol.h"

#include <string.h>

#define LINK_MAX_TOKENS 7U

typedef struct {
    const char *ptr;
    size_t      len;
} link_slice_t;

/* ---- Internal helpers -------------------------------------------------- */

static bool is_esp_cmd(link_cmd_t cmd) {
    return cmd == LINK_CMD_TIM || cmd == LINK_CMD_ALM || cmd == LINK_CMD_CAN ||
           cmd == LINK_CMD_CLR || cmd == LINK_CMD_TST || cmd == LINK_CMD_PNG;
}

static bool slice_eq(link_slice_t s, const char *lit) {
    size_t lit_len = strlen(lit);
    return s.len == lit_len && memcmp(s.ptr, lit, lit_len) == 0;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    return -1;
}

static bool parse_hex_u8_exact(const char *s, size_t len, uint8_t *out) {
    if (len != 2U) {
        return false;
    }
    int hi = hex_val(s[0]);
    int lo = hex_val(s[1]);
    if (hi < 0 || lo < 0) {
        return false;
    }
    *out = (uint8_t)((hi << 4) | lo);
    return true;
}

static bool parse_u8_fixed(const char *s, size_t digits, uint8_t min_v, uint8_t max_v, uint8_t *out) {
    uint32_t val = 0U;
    for (size_t i = 0; i < digits; i++) {
        char c = s[i];
        if (c < '0' || c > '9') {
            return false;
        }
        val = val * 10U + (uint32_t)(c - '0');
    }
    if (val < min_v || val > max_v) {
        return false;
    }
    *out = (uint8_t)val;
    return true;
}

static bool parse_u32_dec(const char *s, size_t len, uint32_t *out) {
    if (len == 0U || len > 10U) {
        return false;
    }
    uint32_t val = 0U;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c < '0' || c > '9') {
            return false;
        }
        uint32_t d = (uint32_t)(c - '0');
        if (val > (UINT32_MAX - d) / 10U) {
            return false;
        }
        val = val * 10U + d;
    }
    *out = val;
    return true;
}

static bool parse_u8_dec(const char *s, size_t len, uint8_t min_v, uint8_t max_v, uint8_t *out) {
    uint32_t val = 0U;
    if (!parse_u32_dec(s, len, &val)) {
        return false;
    }
    if (val < min_v || val > max_v) {
        return false;
    }
    *out = (uint8_t)val;
    return true;
}

static bool is_valid_date(uint8_t yy, uint8_t mm, uint8_t dd) {
    static const uint8_t days_in_month[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (yy > 99U || mm < 1U || mm > 12U) {
        return false;
    }
    uint8_t max_d = days_in_month[mm - 1U];
    /* Years 2000..2099: all multiples of 4 (including 2000) are leap years. */
    if (mm == 2U && (yy % 4U) == 0U) {
        max_d = 29U;
    }
    return dd >= 1U && dd <= max_d;
}

static bool is_valid_time(uint8_t hh, uint8_t mm, uint8_t ss) {
    return hh <= 23U && mm <= 59U && ss <= 59U;
}

static bool parse_slot_0_3(link_slice_t s, uint8_t *out) {
    if (s.len != 1U || s.ptr[0] < '0' || s.ptr[0] >= ('0' + LINK_ALARM_SLOTS)) {
        return false;
    }
    *out = (uint8_t)(s.ptr[0] - '0');
    return true;
}

static link_cmd_t parse_esp_cmd_slice(link_slice_t s) {
    if (slice_eq(s, "TIM")) { return LINK_CMD_TIM; }
    if (slice_eq(s, "ALM")) { return LINK_CMD_ALM; }
    if (slice_eq(s, "CAN")) { return LINK_CMD_CAN; }
    if (slice_eq(s, "CLR")) { return LINK_CMD_CLR; }
    if (slice_eq(s, "TST")) { return LINK_CMD_TST; }
    if (slice_eq(s, "PNG")) { return LINK_CMD_PNG; }
    return LINK_CMD_NONE;
}

static bool parse_err_slice(link_slice_t s, link_err_t *out) {
    if (slice_eq(s, "SLOT")) { *out = LINK_ERR_SLOT; return true; }
    if (slice_eq(s, "ARG"))  { *out = LINK_ERR_ARG;  return true; }
    if (slice_eq(s, "BUSY")) { *out = LINK_ERR_BUSY; return true; }
    return false;
}

static bool parse_state_slice(link_slice_t s, link_state_t *out) {
    if (slice_eq(s, "IDLE"))      { *out = LINK_STATE_IDLE;      return true; }
    if (slice_eq(s, "ARMED"))     { *out = LINK_STATE_ARMED;     return true; }
    if (slice_eq(s, "RINGING"))   { *out = LINK_STATE_RINGING;   return true; }
    if (slice_eq(s, "DISMISSED")) { *out = LINK_STATE_DISMISSED; return true; }
    return false;
}

static bool parse_hhmmss(link_slice_t s, uint8_t *hh, uint8_t *mm, uint8_t *ss) {
    if (s.len != 6U) {
        return false;
    }
    return parse_u8_fixed(s.ptr + 0, 2U, 0U, 23U, hh) &&
           parse_u8_fixed(s.ptr + 2, 2U, 0U, 59U, mm) &&
           parse_u8_fixed(s.ptr + 4, 2U, 0U, 59U, ss);
}

/* ---- Small writer helpers (zero printf/stdio dependency) --------------- */

typedef struct {
    char   *buf;
    size_t  cap;
    size_t  pos;
    bool    ok;
} link_writer_t;

static void w_char(link_writer_t *w, char c) {
    if (!w->ok || w->pos >= w->cap) {
        w->ok = false;
        return;
    }
    w->buf[w->pos++] = c;
}

static void w_str(link_writer_t *w, const char *s) {
    while (*s != '\0') {
        w_char(w, *s++);
    }
}

static void w_u8_2d(link_writer_t *w, uint8_t v) {
    w_char(w, (char)('0' + (v / 10U) % 10U));
    w_char(w, (char)('0' + (v % 10U)));
}

static void w_hex_u8(link_writer_t *w, uint8_t v) {
    static const char hex[] = "0123456789ABCDEF";
    w_char(w, hex[(v >> 4) & 0x0FU]);
    w_char(w, hex[v & 0x0FU]);
}

static void w_u32(link_writer_t *w, uint32_t v) {
    char tmp[10];
    size_t n = 0U;
    do {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v > 0U);
    while (n > 0U) {
        w_char(w, tmp[--n]);
    }
}

/* ---- Public API -------------------------------------------------------- */

uint8_t link_xor_checksum(const char *data, size_t len) {
    uint8_t cs = 0U;
    if (data == NULL) {
        return 0U;
    }
    for (size_t i = 0; i < len; i++) {
        cs ^= (uint8_t)data[i];
    }
    return cs;
}

link_status_t link_encode(const link_msg_t *msg,
                          char *out_buf,
                          size_t buf_size,
                          size_t *out_len) {
    if (msg == NULL || out_buf == NULL) {
        return LINK_ERR_PARAM;
    }

    char tmp[LINK_MAX_FRAME_LEN];
    link_writer_t w = { tmp, sizeof(tmp), 0U, true };
    w_char(&w, '$');

    switch (msg->cmd) {
        case LINK_CMD_TIM: {
            if (!is_valid_date(msg->data.tim.year, msg->data.tim.month, msg->data.tim.day) ||
                !is_valid_time(msg->data.tim.hour, msg->data.tim.min, msg->data.tim.sec) ||
                msg->data.tim.weekday < 1U || msg->data.tim.weekday > 7U) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "TIM,");
            w_u8_2d(&w, msg->data.tim.year);
            w_u8_2d(&w, msg->data.tim.month);
            w_u8_2d(&w, msg->data.tim.day);
            w_u8_2d(&w, msg->data.tim.hour);
            w_u8_2d(&w, msg->data.tim.min);
            w_u8_2d(&w, msg->data.tim.sec);
            w_char(&w, ',');
            w_char(&w, (char)('0' + msg->data.tim.weekday));
            break;
        }

        case LINK_CMD_ALM: {
            if (msg->data.alm.slot >= LINK_ALARM_SLOTS ||
                !is_valid_time(msg->data.alm.hour, msg->data.alm.min, msg->data.alm.sec) ||
                msg->data.alm.waves < LINK_MIN_WAVES || msg->data.alm.waves > LINK_MAX_WAVES ||
                msg->data.alm.days > 0x7FU) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "ALM,");
            w_char(&w, (char)('0' + msg->data.alm.slot));
            w_char(&w, ',');
            w_u8_2d(&w, msg->data.alm.hour);
            w_u8_2d(&w, msg->data.alm.min);
            w_u8_2d(&w, msg->data.alm.sec);
            w_char(&w, ',');
            w_u32(&w, msg->data.alm.waves);
            w_char(&w, ',');
            w_hex_u8(&w, msg->data.alm.days);
            break;
        }

        case LINK_CMD_CAN: {
            w_str(&w, "CAN,");
            if (msg->data.can.slot >= 0 && msg->data.can.slot < LINK_ALARM_SLOTS) {
                w_char(&w, (char)('0' + msg->data.can.slot));
            } else if (msg->data.can.slot == LINK_SLOT_TEST) {
                w_char(&w, 'T');
            } else {
                return LINK_ERR_RANGE;
            }
            break;
        }

        case LINK_CMD_CLR:
            w_str(&w, "CLR");
            break;

        case LINK_CMD_TST:
            if (msg->data.tst.waves < LINK_MIN_WAVES || msg->data.tst.waves > LINK_MAX_WAVES) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "TST,");
            w_u32(&w, msg->data.tst.waves);
            break;

        case LINK_CMD_PNG:
            w_str(&w, "PNG");
            break;

        case LINK_CMD_ACK:
            if (!is_esp_cmd(msg->data.ack.cmd)) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "ACK,");
            w_str(&w, link_cmd_str(msg->data.ack.cmd));
            break;

        case LINK_CMD_NAK:
            if (!is_esp_cmd(msg->data.nak.cmd)) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "NAK,");
            w_str(&w, link_cmd_str(msg->data.nak.cmd));
            if (msg->data.nak.err != LINK_ERR_NONE) {
                if (msg->data.nak.err != LINK_ERR_SLOT &&
                    msg->data.nak.err != LINK_ERR_ARG &&
                    msg->data.nak.err != LINK_ERR_BUSY) {
                    return LINK_ERR_RANGE;
                }
                w_char(&w, ',');
                w_str(&w, link_err_str(msg->data.nak.err));
            }
            break;

        case LINK_CMD_STA: {
            if (msg->data.sta.state > LINK_STATE_DISMISSED ||
                !is_valid_time(msg->data.sta.hour, msg->data.sta.min, msg->data.sta.sec) ||
                msg->data.sta.cnt > LINK_MAX_WAVES ||
                msg->data.sta.waves > LINK_MAX_WAVES) {
                return LINK_ERR_RANGE;
            }
            char rs_char;
            if (msg->data.sta.ring_slot >= 0 && msg->data.sta.ring_slot < LINK_ALARM_SLOTS) {
                rs_char = (char)('0' + msg->data.sta.ring_slot);
            } else if (msg->data.sta.ring_slot == LINK_SLOT_NONE) {
                rs_char = '-';
            } else if (msg->data.sta.ring_slot == LINK_SLOT_TEST) {
                rs_char = 'T';
            } else {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "STA,");
            w_str(&w, link_state_str(msg->data.sta.state));
            w_char(&w, ',');
            w_u8_2d(&w, msg->data.sta.hour);
            w_u8_2d(&w, msg->data.sta.min);
            w_u8_2d(&w, msg->data.sta.sec);
            w_char(&w, ',');
            w_char(&w, rs_char);
            w_char(&w, ',');
            w_u32(&w, msg->data.sta.cnt);
            w_char(&w, ',');
            w_u32(&w, msg->data.sta.waves);
            break;
        }

        case LINK_CMD_EVT:
            if (msg->data.evt.slot >= LINK_ALARM_SLOTS ||
                msg->data.evt.type > LINK_EVT_DISARMED) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "EVT,");
            w_str(&w, link_evt_str(msg->data.evt.type));
            w_char(&w, ',');
            w_char(&w, (char)('0' + msg->data.evt.slot));
            if (msg->data.evt.type == LINK_EVT_DISMISSED) {
                w_char(&w, ',');
                w_u32(&w, msg->data.evt.sec);
            }
            break;

        case LINK_CMD_WAV:
            if (msg->data.wav.slot >= LINK_ALARM_SLOTS ||
                msg->data.wav.cnt > LINK_MAX_WAVES ||
                msg->data.wav.waves < LINK_MIN_WAVES || msg->data.wav.waves > LINK_MAX_WAVES) {
                return LINK_ERR_RANGE;
            }
            w_str(&w, "WAV,");
            w_char(&w, (char)('0' + msg->data.wav.slot));
            w_char(&w, ',');
            w_u32(&w, msg->data.wav.cnt);
            w_char(&w, ',');
            w_u32(&w, msg->data.wav.waves);
            break;

        default:
            return LINK_ERR_UNKNOWN_CMD;
    }

    if (!w.ok || w.pos <= 1U) {
        return LINK_ERR_BUF_SMALL;
    }

    uint8_t cs = link_xor_checksum(tmp + 1, w.pos - 1U);
    w_char(&w, '*');
    w_hex_u8(&w, cs);
    w_char(&w, '\n');

    size_t frame_len = w.pos;
    w_char(&w, '\0');

    if (!w.ok) {
        return LINK_ERR_BUF_SMALL;
    }

    if (buf_size < frame_len + 1U) {
        if (buf_size > 0U) {
            out_buf[0] = '\0';
        }
        return LINK_ERR_BUF_SMALL;
    }

    memcpy(out_buf, tmp, frame_len + 1U);
    if (out_len != NULL) {
        *out_len = frame_len;
    }
    return LINK_OK;
}

link_status_t link_decode(const char *frame, size_t frame_len, link_msg_t *out) {
    if (frame == NULL || out == NULL) {
        return LINK_ERR_PARAM;
    }

    memset(out, 0, sizeof(*out));

    if (frame_len < 5U || frame[0] != '$') {
        return LINK_ERR_SYNTAX;
    }

    /* Locate '*' and ensure no stray delimiters or control chars inside payload. */
    size_t star_idx = 0U;
    for (size_t i = 1U; i < frame_len; i++) {
        char c = frame[i];
        if (c == '*') {
            star_idx = i;
            break;
        }
        if (c == '$' || c == '\r' || c == '\n' || c == '\0') {
            return LINK_ERR_SYNTAX;
        }
    }

    if (star_idx <= 1U) {
        return LINK_ERR_SYNTAX;
    }

    /* Validate checksum suffix: *XX, *XX\n, or *XX\r\n only. */
    size_t rem = frame_len - (star_idx + 1U);
    if (rem == 2U) {
        /* Exact *XX */
    } else if (rem == 3U && frame[star_idx + 3U] == '\n') {
        /* *XX\n */
    } else if (rem == 4U && frame[star_idx + 3U] == '\r' && frame[star_idx + 4U] == '\n') {
        /* *XX\r\n */
    } else {
        return LINK_ERR_SYNTAX;
    }

    uint8_t rx_cs = 0U;
    if (!parse_hex_u8_exact(frame + star_idx + 1U, 2U, &rx_cs)) {
        return LINK_ERR_SYNTAX;
    }

    uint8_t calc_cs = link_xor_checksum(frame + 1U, star_idx - 1U);
    if (rx_cs != calc_cs) {
        return LINK_ERR_CHECKSUM;
    }

    /* Tokenize payload on ',' without mutating caller buffer. */
    link_slice_t tok[LINK_MAX_TOKENS];
    size_t ntok = 0U;
    size_t tok_start = 1U;
    for (size_t i = 1U; i <= star_idx; i++) {
        if (i == star_idx || frame[i] == ',') {
            if (ntok >= LINK_MAX_TOKENS) {
                return LINK_ERR_SYNTAX;
            }
            tok[ntok].ptr = frame + tok_start;
            tok[ntok].len = i - tok_start;
            ntok++;
            tok_start = i + 1U;
        }
    }

    if (ntok == 0U || tok[0].len == 0U) {
        return LINK_ERR_SYNTAX;
    }

    /* Dispatch by command name. */
    if (slice_eq(tok[0], "TIM")) {
        if (ntok != 3U) { return LINK_ERR_SYNTAX; }
        if (tok[1].len != 12U || tok[2].len != 1U) { return LINK_ERR_RANGE; }

        uint8_t yy, mo, dd, hh, mi, ss, wd;
        if (!parse_u8_fixed(tok[1].ptr + 0,  2U, 0U, 99U, &yy) ||
            !parse_u8_fixed(tok[1].ptr + 2,  2U, 1U, 12U, &mo) ||
            !parse_u8_fixed(tok[1].ptr + 4,  2U, 1U, 31U, &dd) ||
            !parse_u8_fixed(tok[1].ptr + 6,  2U, 0U, 23U, &hh) ||
            !parse_u8_fixed(tok[1].ptr + 8,  2U, 0U, 59U, &mi) ||
            !parse_u8_fixed(tok[1].ptr + 10, 2U, 0U, 59U, &ss) ||
            !is_valid_date(yy, mo, dd) ||
            !parse_u8_fixed(tok[2].ptr, 1U, 1U, 7U, &wd)) {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_TIM;
        out->data.tim.year = yy;
        out->data.tim.month = mo;
        out->data.tim.day = dd;
        out->data.tim.hour = hh;
        out->data.tim.min = mi;
        out->data.tim.sec = ss;
        out->data.tim.weekday = wd;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "ALM")) {
        if (ntok != 5U) { return LINK_ERR_SYNTAX; }

        uint8_t slot, hh, mi, ss, waves, days;
        if (!parse_slot_0_3(tok[1], &slot) ||
            !parse_hhmmss(tok[2], &hh, &mi, &ss) ||
            !parse_u8_dec(tok[3].ptr, tok[3].len, LINK_MIN_WAVES, LINK_MAX_WAVES, &waves) ||
            !parse_hex_u8_exact(tok[4].ptr, tok[4].len, &days) ||
            days > 0x7FU) {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_ALM;
        out->data.alm.slot = slot;
        out->data.alm.hour = hh;
        out->data.alm.min = mi;
        out->data.alm.sec = ss;
        out->data.alm.waves = waves;
        out->data.alm.days = days;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "CAN")) {
        if (ntok != 2U) { return LINK_ERR_SYNTAX; }

        uint8_t slot;
        if (parse_slot_0_3(tok[1], &slot)) {
            out->data.can.slot = (int8_t)slot;
        } else if (slice_eq(tok[1], "T")) {
            out->data.can.slot = LINK_SLOT_TEST;
        } else {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_CAN;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "CLR")) {
        if (ntok != 1U) { return LINK_ERR_SYNTAX; }
        out->cmd = LINK_CMD_CLR;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "TST")) {
        if (ntok != 2U) { return LINK_ERR_SYNTAX; }
        uint8_t waves;
        if (!parse_u8_dec(tok[1].ptr, tok[1].len, LINK_MIN_WAVES, LINK_MAX_WAVES, &waves)) {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_TST;
        out->data.tst.waves = waves;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "PNG")) {
        if (ntok != 1U) { return LINK_ERR_SYNTAX; }
        out->cmd = LINK_CMD_PNG;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "ACK")) {
        if (ntok != 2U) { return LINK_ERR_SYNTAX; }
        link_cmd_t acked = parse_esp_cmd_slice(tok[1]);
        if (acked == LINK_CMD_NONE) {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_ACK;
        out->data.ack.cmd = acked;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "NAK")) {
        if (ntok != 2U && ntok != 3U) { return LINK_ERR_SYNTAX; }
        link_cmd_t naked = parse_esp_cmd_slice(tok[1]);
        if (naked == LINK_CMD_NONE) {
            return LINK_ERR_RANGE;
        }
        link_err_t err = LINK_ERR_NONE;
        if (ntok == 3U && !parse_err_slice(tok[2], &err)) {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_NAK;
        out->data.nak.cmd = naked;
        out->data.nak.err = err;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "STA")) {
        if (ntok != 6U) { return LINK_ERR_SYNTAX; }

        link_state_t st;
        uint8_t hh, mi, ss, cnt, waves;
        int8_t ring_slot;
        uint8_t u_slot;

        if (!parse_state_slice(tok[1], &st) ||
            !parse_hhmmss(tok[2], &hh, &mi, &ss) ||
            !parse_u8_dec(tok[4].ptr, tok[4].len, 0U, LINK_MAX_WAVES, &cnt) ||
            !parse_u8_dec(tok[5].ptr, tok[5].len, 0U, LINK_MAX_WAVES, &waves)) {
            return LINK_ERR_RANGE;
        }

        if (parse_slot_0_3(tok[3], &u_slot)) {
            ring_slot = (int8_t)u_slot;
        } else if (slice_eq(tok[3], "-")) {
            ring_slot = LINK_SLOT_NONE;
        } else if (slice_eq(tok[3], "T")) {
            ring_slot = LINK_SLOT_TEST;
        } else {
            return LINK_ERR_RANGE;
        }

        out->cmd = LINK_CMD_STA;
        out->data.sta.state = st;
        out->data.sta.hour = hh;
        out->data.sta.min = mi;
        out->data.sta.sec = ss;
        out->data.sta.ring_slot = ring_slot;
        out->data.sta.cnt = cnt;
        out->data.sta.waves = waves;
        return LINK_OK;
    }

    if (slice_eq(tok[0], "EVT")) {
        if (ntok < 3U) { return LINK_ERR_SYNTAX; }

        if (slice_eq(tok[1], "RINGING")) {
            if (ntok != 3U) { return LINK_ERR_SYNTAX; }
            uint8_t slot;
            if (!parse_slot_0_3(tok[2], &slot)) { return LINK_ERR_RANGE; }
            out->cmd = LINK_CMD_EVT;
            out->data.evt.type = LINK_EVT_RINGING;
            out->data.evt.slot = slot;
            return LINK_OK;
        }
        if (slice_eq(tok[1], "DISMISSED")) {
            if (ntok != 4U) { return LINK_ERR_SYNTAX; }
            uint8_t slot;
            uint32_t sec;
            if (!parse_slot_0_3(tok[2], &slot) ||
                !parse_u32_dec(tok[3].ptr, tok[3].len, &sec)) {
                return LINK_ERR_RANGE;
            }
            out->cmd = LINK_CMD_EVT;
            out->data.evt.type = LINK_EVT_DISMISSED;
            out->data.evt.slot = slot;
            out->data.evt.sec = sec;
            return LINK_OK;
        }
        if (slice_eq(tok[1], "SKIPPED")) {
            if (ntok != 3U) { return LINK_ERR_SYNTAX; }
            uint8_t slot;
            if (!parse_slot_0_3(tok[2], &slot)) { return LINK_ERR_RANGE; }
            out->cmd = LINK_CMD_EVT;
            out->data.evt.type = LINK_EVT_SKIPPED;
            out->data.evt.slot = slot;
            return LINK_OK;
        }
        if (slice_eq(tok[1], "DISARMED")) {
            if (ntok != 3U) { return LINK_ERR_SYNTAX; }
            uint8_t slot;
            if (!parse_slot_0_3(tok[2], &slot)) { return LINK_ERR_RANGE; }
            out->cmd = LINK_CMD_EVT;
            out->data.evt.type = LINK_EVT_DISARMED;
            out->data.evt.slot = slot;
            return LINK_OK;
        }
        return LINK_ERR_UNKNOWN_CMD;
    }

    if (slice_eq(tok[0], "WAV")) {
        if (ntok != 4U) { return LINK_ERR_SYNTAX; }
        uint8_t slot, cnt, waves;
        if (!parse_slot_0_3(tok[1], &slot) ||
            !parse_u8_dec(tok[2].ptr, tok[2].len, 0U, LINK_MAX_WAVES, &cnt) ||
            !parse_u8_dec(tok[3].ptr, tok[3].len, LINK_MIN_WAVES, LINK_MAX_WAVES, &waves)) {
            return LINK_ERR_RANGE;
        }
        out->cmd = LINK_CMD_WAV;
        out->data.wav.slot = slot;
        out->data.wav.cnt = cnt;
        out->data.wav.waves = waves;
        return LINK_OK;
    }

    return LINK_ERR_UNKNOWN_CMD;
}

/* ---- Stream / line parser ---------------------------------------------- */

void link_parser_init(link_parser_t *parser) {
    if (parser == NULL) {
        return;
    }
    memset(parser, 0, sizeof(*parser));
}

bool link_parser_feed(link_parser_t *parser,
                      uint8_t byte,
                      link_msg_t *out,
                      link_status_t *err_out) {
    if (err_out != NULL) {
        *err_out = LINK_OK;
    }
    if (parser == NULL || out == NULL) {
        if (err_out != NULL) {
            *err_out = LINK_ERR_PARAM;
        }
        return false;
    }

    /* Start or resync immediately whenever '$' arrives. */
    if (byte == (uint8_t)'$') {
        parser->in_frame = true;
        parser->overflow = false;
        parser->buf[0] = '$';
        parser->len = 1U;
        return false;
    }

    if (!parser->in_frame) {
        return false;
    }

    if (byte == (uint8_t)'\n') {
        bool valid = false;
        link_status_t st = LINK_ERR_BUF_SMALL;

        if (!parser->overflow && parser->len < sizeof(parser->buf)) {
            parser->buf[parser->len++] = '\n';
            st = link_decode(parser->buf, parser->len, out);
            valid = (st == LINK_OK);
        }

        parser->in_frame = false;
        parser->overflow = false;
        parser->len = 0U;

        if (err_out != NULL) {
            *err_out = st;
        }
        return valid;
    }

    if (!parser->overflow) {
        /* Reserve 1 byte for the terminating '\n'. */
        if (parser->len + 1U < sizeof(parser->buf)) {
            parser->buf[parser->len++] = (char)byte;
        } else {
            parser->overflow = true;
        }
    }

    return false;
}

/* ---- ACK / Retry state machine ----------------------------------------- */

void link_tx_init(link_tx_ctx_t *ctx) {
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
}

link_status_t link_tx_start(link_tx_ctx_t *ctx,
                            const link_msg_t *msg,
                            uint32_t now_ms) {
    if (ctx == NULL || msg == NULL) {
        return LINK_ERR_PARAM;
    }
    if (ctx->state == LINK_TX_WAIT_ACK) {
        return LINK_ERR_TX_BUSY;
    }
    if (!is_esp_cmd(msg->cmd)) {
        return LINK_ERR_RANGE;
    }

    char frame[LINK_MAX_FRAME_LEN];
    size_t frame_len = 0U;
    link_status_t st = link_encode(msg, frame, sizeof(frame), &frame_len);
    if (st != LINK_OK) {
        return st;
    }

    memcpy(ctx->frame, frame, frame_len + 1U);
    ctx->frame_len = frame_len;
    ctx->pending_cmd = msg->cmd;
    ctx->nak_err = LINK_ERR_NONE;
    ctx->retries_used = 0U;
    ctx->last_tx_ms = now_ms;
    ctx->state = LINK_TX_WAIT_ACK;
    return LINK_OK;
}

const char *link_tx_frame(const link_tx_ctx_t *ctx, size_t *out_len) {
    if (ctx == NULL || ctx->frame_len == 0U) {
        if (out_len != NULL) {
            *out_len = 0U;
        }
        return NULL;
    }
    if (out_len != NULL) {
        *out_len = ctx->frame_len;
    }
    return ctx->frame;
}

bool link_tx_handle_rx(link_tx_ctx_t *ctx, const link_msg_t *rx_msg) {
    if (ctx == NULL || rx_msg == NULL || ctx->state != LINK_TX_WAIT_ACK) {
        return false;
    }

    if (rx_msg->cmd == LINK_CMD_ACK && rx_msg->data.ack.cmd == ctx->pending_cmd) {
        ctx->state = LINK_TX_ACKED;
        ctx->nak_err = LINK_ERR_NONE;
        return true;
    }

    if (rx_msg->cmd == LINK_CMD_NAK && rx_msg->data.nak.cmd == ctx->pending_cmd) {
        ctx->state = LINK_TX_NAKED;
        ctx->nak_err = rx_msg->data.nak.err;
        return true;
    }

    return false;
}

link_tx_event_t link_tx_tick(link_tx_ctx_t *ctx, uint32_t now_ms) {
    if (ctx == NULL || ctx->state != LINK_TX_WAIT_ACK) {
        return LINK_TX_EVENT_NONE;
    }

    if ((uint32_t)(now_ms - ctx->last_tx_ms) < LINK_ACK_TIMEOUT_MS) {
        return LINK_TX_EVENT_NONE;
    }

    if (ctx->retries_used < LINK_MAX_RETRIES) {
        ctx->retries_used++;
        ctx->last_tx_ms = now_ms;
        return LINK_TX_EVENT_SEND;
    }

    ctx->state = LINK_TX_TIMEOUT;
    return LINK_TX_EVENT_TIMEOUT;
}

link_tx_state_t link_tx_state(const link_tx_ctx_t *ctx) {
    return (ctx != NULL) ? ctx->state : LINK_TX_IDLE;
}

bool link_tx_is_busy(const link_tx_ctx_t *ctx) {
    return ctx != NULL && ctx->state == LINK_TX_WAIT_ACK;
}

uint8_t link_tx_retries(const link_tx_ctx_t *ctx) {
    return (ctx != NULL) ? ctx->retries_used : 0U;
}

link_err_t link_tx_nak_err(const link_tx_ctx_t *ctx) {
    return (ctx != NULL) ? ctx->nak_err : LINK_ERR_NONE;
}

link_cmd_t link_tx_pending_cmd(const link_tx_ctx_t *ctx) {
    return (ctx != NULL) ? ctx->pending_cmd : LINK_CMD_NONE;
}

/* ---- Diagnostic string helpers ----------------------------------------- */

const char *link_cmd_str(link_cmd_t cmd) {
    switch (cmd) {
        case LINK_CMD_TIM: return "TIM";
        case LINK_CMD_ALM: return "ALM";
        case LINK_CMD_CAN: return "CAN";
        case LINK_CMD_CLR: return "CLR";
        case LINK_CMD_TST: return "TST";
        case LINK_CMD_PNG: return "PNG";
        case LINK_CMD_ACK: return "ACK";
        case LINK_CMD_NAK: return "NAK";
        case LINK_CMD_STA: return "STA";
        case LINK_CMD_EVT: return "EVT";
        case LINK_CMD_WAV: return "WAV";
        default:           return "NONE";
    }
}

const char *link_err_str(link_err_t err) {
    switch (err) {
        case LINK_ERR_SLOT: return "SLOT";
        case LINK_ERR_ARG:  return "ARG";
        case LINK_ERR_BUSY: return "BUSY";
        default:            return "NONE";
    }
}

const char *link_state_str(link_state_t state) {
    switch (state) {
        case LINK_STATE_IDLE:      return "IDLE";
        case LINK_STATE_ARMED:     return "ARMED";
        case LINK_STATE_RINGING:   return "RINGING";
        case LINK_STATE_DISMISSED: return "DISMISSED";
        default:                   return "UNKNOWN";
    }
}

const char *link_evt_str(link_evt_type_t evt) {
    switch (evt) {
        case LINK_EVT_RINGING:   return "RINGING";
        case LINK_EVT_DISMISSED: return "DISMISSED";
        case LINK_EVT_SKIPPED:   return "SKIPPED";
        case LINK_EVT_DISARMED:  return "DISARMED";
        default:                 return "UNKNOWN";
    }
}

const char *link_status_str(link_status_t status) {
    switch (status) {
        case LINK_OK:              return "OK";
        case LINK_ERR_PARAM:       return "PARAM";
        case LINK_ERR_BUF_SMALL:   return "BUF_SMALL";
        case LINK_ERR_SYNTAX:      return "SYNTAX";
        case LINK_ERR_CHECKSUM:    return "CHECKSUM";
        case LINK_ERR_UNKNOWN_CMD: return "UNKNOWN_CMD";
        case LINK_ERR_RANGE:       return "RANGE";
        case LINK_ERR_TX_BUSY:     return "TX_BUSY";
        default:                   return "UNKNOWN";
    }
}
