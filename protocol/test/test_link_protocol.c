#include "link_protocol.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define ASSERT_TRUE(cond)                                                     \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
            g_tests_failed++;                                                 \
            return;                                                           \
        }                                                                     \
    } while (0)

#define ASSERT_EQ_INT(expected, actual)                                       \
    do {                                                                      \
        long long _e = (long long)(expected);                                 \
        long long _a = (long long)(actual);                                   \
        if (_e != _a) {                                                       \
            fprintf(stderr, "FAIL [%s:%d]: expected %lld, got %lld (%s)\n",   \
                    __FILE__, __LINE__, _e, _a, #actual);                     \
            g_tests_failed++;                                                 \
            return;                                                           \
        }                                                                     \
    } while (0)

#define ASSERT_EQ_STR(expected, actual)                                       \
    do {                                                                      \
        const char *_e = (expected);                                          \
        const char *_a = (actual);                                            \
        if (_e == NULL || _a == NULL || strcmp(_e, _a) != 0) {                \
            fprintf(stderr, "FAIL [%s:%d]: expected \"%s\", got \"%s\"\n",    \
                    __FILE__, __LINE__, _e ? _e : "(null)",                   \
                    _a ? _a : "(null)");                                      \
            g_tests_failed++;                                                 \
            return;                                                           \
        }                                                                     \
    } while (0)

#define RUN_TEST(fn)                                                          \
    do {                                                                      \
        int _before = g_tests_failed;                                         \
        g_tests_run++;                                                        \
        fn();                                                                 \
        if (g_tests_failed == _before) {                                      \
            printf("PASS %s\n", #fn);                                         \
        }                                                                     \
    } while (0)

/* Build a valid frame with computed XOR checksum from raw payload (no $/star). */
static size_t build_raw_frame(char *out, size_t cap, const char *payload, const char *eol) {
    size_t plen = strlen(payload);
    uint8_t cs = 0U;
    for (size_t i = 0; i < plen; i++) {
        cs ^= (uint8_t)payload[i];
    }
    int n = snprintf(out, cap, "$%s*%02X%s", payload, (unsigned)cs, eol ? eol : "\n");
    return (n > 0) ? (size_t)n : 0U;
}

static void assert_roundtrip(const link_msg_t *in, const char *expected_payload) {
    char buf[LINK_MAX_FRAME_LEN];
    size_t len = 0U;
    ASSERT_EQ_INT(LINK_OK, link_encode(in, buf, sizeof(buf), &len));
    ASSERT_EQ_INT(strlen(buf), len);
    ASSERT_TRUE(len >= 7U && buf[0] == '$' && buf[len - 1U] == '\n');

    char expected[LINK_MAX_FRAME_LEN];
    build_raw_frame(expected, sizeof(expected), expected_payload, "\n");
    ASSERT_EQ_STR(expected, buf);

    link_msg_t out;
    ASSERT_EQ_INT(LINK_OK, link_decode(buf, len, &out));
    ASSERT_EQ_INT(in->cmd, out.cmd);
    ASSERT_EQ_INT(0, memcmp(in, &out, sizeof(link_msg_t)));
}

/* ---- Round-trip tests for every command -------------------------------- */

static void test_roundtrip_esp_commands(void) {
    link_msg_t msg;

    /* TIM: standard + leap year Feb 29 */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_TIM;
    msg.data.tim.year = 26;
    msg.data.tim.month = 12;
    msg.data.tim.day = 3;
    msg.data.tim.hour = 9;
    msg.data.tim.min = 5;
    msg.data.tim.sec = 7;
    msg.data.tim.weekday = 4;
    assert_roundtrip(&msg, "TIM,261203090507,4");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_TIM;
    msg.data.tim.year = 24;
    msg.data.tim.month = 2;
    msg.data.tim.day = 29;
    msg.data.tim.hour = 23;
    msg.data.tim.min = 59;
    msg.data.tim.sec = 59;
    msg.data.tim.weekday = 7;
    assert_roundtrip(&msg, "TIM,240229235959,7");

    /* ALM: repeating Mon-Fri (0x1F), one-shot (0x00), all days (0x7F) */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_ALM;
    msg.data.alm.slot = 0;
    msg.data.alm.hour = 7;
    msg.data.alm.min = 0;
    msg.data.alm.sec = 0;
    msg.data.alm.waves = 5;
    msg.data.alm.days = 0x1FU;
    assert_roundtrip(&msg, "ALM,0,070000,5,1F");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_ALM;
    msg.data.alm.slot = 3;
    msg.data.alm.hour = 23;
    msg.data.alm.min = 59;
    msg.data.alm.sec = 59;
    msg.data.alm.waves = 20;
    msg.data.alm.days = 0x00U;
    assert_roundtrip(&msg, "ALM,3,235959,20,00");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_ALM;
    msg.data.alm.slot = 1;
    msg.data.alm.hour = 0;
    msg.data.alm.min = 5;
    msg.data.alm.sec = 9;
    msg.data.alm.waves = 1;
    msg.data.alm.days = 0x7FU;
    assert_roundtrip(&msg, "ALM,1,000509,1,7F");

    /* CAN: slots 0..3 and test ring T */
    for (int8_t s = 0; s < LINK_ALARM_SLOTS; s++) {
        char exp[16];
        snprintf(exp, sizeof(exp), "CAN,%d", (int)s);
        memset(&msg, 0, sizeof(msg));
        msg.cmd = LINK_CMD_CAN;
        msg.data.can.slot = s;
        assert_roundtrip(&msg, exp);
    }
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_CAN;
    msg.data.can.slot = LINK_SLOT_TEST;
    assert_roundtrip(&msg, "CAN,T");

    /* CLR */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_CLR;
    assert_roundtrip(&msg, "CLR");

    /* TST */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_TST;
    msg.data.tst.waves = 1;
    assert_roundtrip(&msg, "TST,1");
    msg.data.tst.waves = 20;
    assert_roundtrip(&msg, "TST,20");

    /* PNG */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_PNG;
    assert_roundtrip(&msg, "PNG");
}

static void test_roundtrip_stm_commands(void) {
    link_msg_t msg;

    /* ACK for every ESP command */
    const link_cmd_t ack_cmds[] = {
        LINK_CMD_TIM, LINK_CMD_ALM, LINK_CMD_CAN,
        LINK_CMD_CLR, LINK_CMD_TST, LINK_CMD_PNG
    };
    const char *ack_strs[] = {
        "ACK,TIM", "ACK,ALM", "ACK,CAN",
        "ACK,CLR", "ACK,TST", "ACK,PNG"
    };
    for (size_t i = 0; i < sizeof(ack_cmds) / sizeof(ack_cmds[0]); i++) {
        memset(&msg, 0, sizeof(msg));
        msg.cmd = LINK_CMD_ACK;
        msg.data.ack.cmd = ack_cmds[i];
        assert_roundtrip(&msg, ack_strs[i]);
    }

    /* NAK without error code */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_NAK;
    msg.data.nak.cmd = LINK_CMD_ALM;
    msg.data.nak.err = LINK_ERR_NONE;
    assert_roundtrip(&msg, "NAK,ALM");

    /* NAK with each error code */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_NAK;
    msg.data.nak.cmd = LINK_CMD_ALM;
    msg.data.nak.err = LINK_ERR_SLOT;
    assert_roundtrip(&msg, "NAK,ALM,SLOT");

    msg.data.nak.cmd = LINK_CMD_TIM;
    msg.data.nak.err = LINK_ERR_ARG;
    assert_roundtrip(&msg, "NAK,TIM,ARG");

    msg.data.nak.cmd = LINK_CMD_CLR;
    msg.data.nak.err = LINK_ERR_BUSY;
    assert_roundtrip(&msg, "NAK,CLR,BUSY");

    /* STA: IDLE with '-', ARMED with '-', RINGING with slot 2, RINGING with 'T', DISMISSED with '-' */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_STA;
    msg.data.sta.state = LINK_STATE_IDLE;
    msg.data.sta.hour = 6;
    msg.data.sta.min = 30;
    msg.data.sta.sec = 0;
    msg.data.sta.ring_slot = LINK_SLOT_NONE;
    msg.data.sta.cnt = 0;
    msg.data.sta.waves = 0;
    assert_roundtrip(&msg, "STA,IDLE,063000,-,0,0");

    msg.data.sta.state = LINK_STATE_ARMED;
    assert_roundtrip(&msg, "STA,ARMED,063000,-,0,0");

    msg.data.sta.state = LINK_STATE_RINGING;
    msg.data.sta.ring_slot = 2;
    msg.data.sta.cnt = 3;
    msg.data.sta.waves = 5;
    assert_roundtrip(&msg, "STA,RINGING,063000,2,3,5");

    msg.data.sta.ring_slot = LINK_SLOT_TEST;
    msg.data.sta.cnt = 4;
    msg.data.sta.waves = 10;
    assert_roundtrip(&msg, "STA,RINGING,063000,T,4,10");

    msg.data.sta.state = LINK_STATE_DISMISSED;
    msg.data.sta.ring_slot = LINK_SLOT_NONE;
    msg.data.sta.cnt = 5;
    msg.data.sta.waves = 5;
    assert_roundtrip(&msg, "STA,DISMISSED,063000,-,5,5");

    /* EVT: all 4 subtypes */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_EVT;
    msg.data.evt.type = LINK_EVT_RINGING;
    msg.data.evt.slot = 0;
    assert_roundtrip(&msg, "EVT,RINGING,0");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_EVT;
    msg.data.evt.type = LINK_EVT_DISMISSED;
    msg.data.evt.slot = 1;
    msg.data.evt.sec = 42;
    assert_roundtrip(&msg, "EVT,DISMISSED,1,42");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_EVT;
    msg.data.evt.type = LINK_EVT_DISMISSED;
    msg.data.evt.slot = 3;
    msg.data.evt.sec = 0;
    assert_roundtrip(&msg, "EVT,DISMISSED,3,0");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_EVT;
    msg.data.evt.type = LINK_EVT_DISMISSED;
    msg.data.evt.slot = 2;
    msg.data.evt.sec = UINT32_MAX;
    assert_roundtrip(&msg, "EVT,DISMISSED,2,4294967295");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_EVT;
    msg.data.evt.type = LINK_EVT_SKIPPED;
    msg.data.evt.slot = 2;
    assert_roundtrip(&msg, "EVT,SKIPPED,2");

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_EVT;
    msg.data.evt.type = LINK_EVT_DISARMED;
    msg.data.evt.slot = 3;
    assert_roundtrip(&msg, "EVT,DISARMED,3");

    /* WAV */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_WAV;
    msg.data.wav.slot = 0;
    msg.data.wav.cnt = 3;
    msg.data.wav.waves = 5;
    assert_roundtrip(&msg, "WAV,0,3,5");
}

/* ---- Negative validation tests ----------------------------------------- */

static void test_invalid_checksums_and_syntax(void) {
    link_msg_t out;
    char raw[LINK_MAX_FRAME_LEN];
    size_t len;

    /* Valid CRLF and no-EOL decoding */
    len = build_raw_frame(raw, sizeof(raw), "PNG", "\r\n");
    ASSERT_EQ_INT(LINK_OK, link_decode(raw, len, &out));
    ASSERT_EQ_INT(LINK_CMD_PNG, out.cmd);

    len = build_raw_frame(raw, sizeof(raw), "CLR", "");
    ASSERT_EQ_INT(LINK_OK, link_decode(raw, len, &out));
    ASSERT_EQ_INT(LINK_CMD_CLR, out.cmd);

    /* Corrupted checksum (flip last hex digit) */
    len = build_raw_frame(raw, sizeof(raw), "PNG", "\n");
    raw[len - 2U] = (raw[len - 2U] == '0') ? '1' : '0';
    ASSERT_EQ_INT(LINK_ERR_CHECKSUM, link_decode(raw, len, &out));

    /* Non-hex checksum */
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$PNG*ZZ\n", 8U, &out));

    /* Truncated / bad checksum lengths */
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$PNG*4\n", 7U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$PNG*4A1\n", 9U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$PNG*\n", 6U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$PNG\n", 5U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("PNG*4A\n", 7U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$*00\n", 5U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("$ALM,0,07", 9U, &out));
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode("", 0U, &out));

    /* Trailing CR without LF or garbage after checksum */
    len = build_raw_frame(raw, sizeof(raw), "PNG", "\r");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "PNG", "\nx");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    /* Stray '$' or '\r' inside payload */
    len = build_raw_frame(raw, sizeof(raw), "CLR$PNG", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    /* Wrong arg counts / trailing commas */
    len = build_raw_frame(raw, sizeof(raw), "CLR,", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "PNG,1", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "ACK,ALM,SLOT", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "NAK,ALM,", "\n");
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "ALM,0,070000,5", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "EVT,RINGING,0,1", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "EVT,DISMISSED,0", "\n");
    ASSERT_EQ_INT(LINK_ERR_SYNTAX, link_decode(raw, len, &out));

    /* Unknown commands / subtypes */
    len = build_raw_frame(raw, sizeof(raw), "FOO,1", "\n");
    ASSERT_EQ_INT(LINK_ERR_UNKNOWN_CMD, link_decode(raw, len, &out));

    len = build_raw_frame(raw, sizeof(raw), "EVT,BOGUS,0", "\n");
    ASSERT_EQ_INT(LINK_ERR_UNKNOWN_CMD, link_decode(raw, len, &out));
}

static void test_out_of_range_fields(void) {
    link_msg_t msg, out;
    char raw[LINK_MAX_FRAME_LEN];
    char enc[LINK_MAX_FRAME_LEN];
    size_t len;

    const char *bad_range_payloads[] = {
        /* Slot >= 4 or invalid slot */
        "ALM,4,070000,5,1F",
        "ALM,9,070000,5,1F",
        "ALM,-1,070000,5,1F",
        "CAN,4",
        "CAN,-",
        "CAN,TT",
        "STA,RINGING,070000,4,0,5",
        "STA,RINGING,070000,X,0,5",
        "EVT,RINGING,4",
        "EVT,DISMISSED,4,10",
        "EVT,SKIPPED,4",
        "EVT,DISARMED,4",
        "EVT,DISMISSED,0,4294967296", /* uint32 overflow */
        "WAV,4,1,5",
        "WAV,T,1,5",
        /* Invalid time / calendar date / weekday */
        "TIM,261203240000,1",
        "TIM,261203126000,1",
        "TIM,261203120060,1",
        "TIM,260003120000,1",
        "TIM,261303120000,1",
        "TIM,261200120000,1",
        "TIM,250229120000,1", /* 2025 is not a leap year */
        "TIM,260431120000,1", /* April has 30 days */
        "TIM,261203120000,0", /* weekday 1..7 */
        "TIM,261203120000,8",
        "TIM,2612031200,1",   /* short timestamp */
        "ALM,0,240000,5,1F",
        "ALM,0,076000,5,1F",
        "ALM,0,070060,5,1F",
        "ALM,0,07000,5,1F",   /* short hhmmss */
        "STA,IDLE,240000,-,0,0",
        /* Invalid N / cnt */
        "ALM,0,070000,0,1F",
        "ALM,0,070000,21,1F",
        "ALM,0,070000,-1,1F",
        "TST,0",
        "TST,21",
        "TST,abc",
        "WAV,0,0,0",
        "WAV,0,0,21",
        "WAV,0,21,5",
        "STA,RINGING,070000,0,21,5",
        "STA,RINGING,070000,0,1,21",
        /* Invalid DD mask */
        "ALM,0,070000,5,80",
        "ALM,0,070000,5,FF",
        "ALM,0,070000,5,F",
        "ALM,0,070000,5,01F",
        "ALM,0,070000,5,1G",
        /* Invalid ACK/NAK cmd or err or STA state */
        "ACK,STA",
        "NAK,STA,ARG",
        "NAK,ALM,UNKNOWN",
        "STA,SLEEPING,070000,-,0,0"
    };

    for (size_t i = 0; i < sizeof(bad_range_payloads) / sizeof(bad_range_payloads[0]); i++) {
        len = build_raw_frame(raw, sizeof(raw), bad_range_payloads[i], "\n");
        link_status_t st = link_decode(raw, len, &out);
        if (st != LINK_ERR_RANGE) {
            fprintf(stderr, "FAIL [%s:%d]: payload \"%s\" expected LINK_ERR_RANGE, got %s\n",
                    __FILE__, __LINE__, bad_range_payloads[i], link_status_str(st));
            g_tests_failed++;
            return;
        }
    }

    /* Encoder validation checks too */
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_ALM;
    msg.data.alm.slot = 4;
    msg.data.alm.waves = 5;
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_encode(&msg, enc, sizeof(enc), NULL));

    msg.data.alm.slot = 0;
    msg.data.alm.days = 0x80U;
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_encode(&msg, enc, sizeof(enc), NULL));

    msg.data.alm.days = 0x1FU;
    msg.data.alm.waves = 21;
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_encode(&msg, enc, sizeof(enc), NULL));

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_CAN;
    msg.data.can.slot = LINK_SLOT_NONE; /* -1 is invalid for CAN */
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_encode(&msg, enc, sizeof(enc), NULL));

    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_ACK;
    msg.data.ack.cmd = LINK_CMD_EVT;
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_encode(&msg, enc, sizeof(enc), NULL));
}

static void test_buffer_too_small_and_params(void) {
    link_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.cmd = LINK_CMD_PNG;

    char full[LINK_MAX_FRAME_LEN];
    size_t exact_len = 0U;
    ASSERT_EQ_INT(LINK_OK, link_encode(&msg, full, sizeof(full), &exact_len));
    ASSERT_EQ_INT(8U, exact_len); /* "$PNG*XX\n" */

    /* Exact size without room for NUL must fail cleanly */
    char small[8];
    small[0] = 'X';
    ASSERT_EQ_INT(LINK_ERR_BUF_SMALL, link_encode(&msg, small, sizeof(small), NULL));
    ASSERT_EQ_INT('\0', small[0]);

    /* Size 0 must fail without touching buffer */
    ASSERT_EQ_INT(LINK_ERR_BUF_SMALL, link_encode(&msg, small, 0U, NULL));

    /* Exact size + 1 succeeds */
    char exact_buf[9];
    size_t out_len = 0U;
    ASSERT_EQ_INT(LINK_OK, link_encode(&msg, exact_buf, sizeof(exact_buf), &out_len));
    ASSERT_EQ_INT(8U, out_len);
    ASSERT_EQ_STR(full, exact_buf);

    /* NULL arguments */
    ASSERT_EQ_INT(LINK_ERR_PARAM, link_encode(NULL, full, sizeof(full), NULL));
    ASSERT_EQ_INT(LINK_ERR_PARAM, link_encode(&msg, NULL, sizeof(full), NULL));
    ASSERT_EQ_INT(LINK_ERR_PARAM, link_decode(NULL, 8U, &msg));
    ASSERT_EQ_INT(LINK_ERR_PARAM, link_decode(full, 8U, NULL));
}

/* ---- Stream parser tests ----------------------------------------------- */

static void test_stream_parser(void) {
    link_parser_t parser;
    link_parser_init(&parser);

    link_msg_t msg;
    link_status_t err = LINK_OK;

    char f1[LINK_MAX_FRAME_LEN];
    char f2[LINK_MAX_FRAME_LEN];
    build_raw_frame(f1, sizeof(f1), "STA,ARMED,070000,-,0,0", "\r\n");
    build_raw_frame(f2, sizeof(f2), "EVT,RINGING,1", "\n");

    /* Noise + truncated frame + back-to-back valid frames */
    char stream[256];
    snprintf(stream, sizeof(stream),
             "boot log noise\r\n\x01\x02garbage$ALM,0,07%s%s",
             f1, f2);

    int decoded_count = 0;
    for (size_t i = 0; stream[i] != '\0'; i++) {
        if (link_parser_feed(&parser, (uint8_t)stream[i], &msg, &err)) {
            decoded_count++;
            if (decoded_count == 1) {
                ASSERT_EQ_INT(LINK_CMD_STA, msg.cmd);
                ASSERT_EQ_INT(LINK_STATE_ARMED, msg.data.sta.state);
                ASSERT_EQ_INT(LINK_SLOT_NONE, msg.data.sta.ring_slot);
            } else if (decoded_count == 2) {
                ASSERT_EQ_INT(LINK_CMD_EVT, msg.cmd);
                ASSERT_EQ_INT(LINK_EVT_RINGING, msg.data.evt.type);
                ASSERT_EQ_INT(1, msg.data.evt.slot);
            }
            ASSERT_EQ_INT(LINK_OK, err);
        } else {
            ASSERT_EQ_INT(LINK_OK, err);
        }
    }
    ASSERT_EQ_INT(2, decoded_count);

    /* Overflow protection (> LINK_MAX_FRAME_LEN without '\n') + recovery */
    ASSERT_TRUE(!link_parser_feed(&parser, (uint8_t)'$', &msg, &err));
    for (size_t i = 0; i < LINK_MAX_FRAME_LEN + 20U; i++) {
        ASSERT_TRUE(!link_parser_feed(&parser, (uint8_t)'A', &msg, &err));
        ASSERT_EQ_INT(LINK_OK, err);
    }
    ASSERT_TRUE(!link_parser_feed(&parser, (uint8_t)'\n', &msg, &err));
    ASSERT_EQ_INT(LINK_ERR_BUF_SMALL, err);

    /* Next valid frame after overflow still decodes cleanly */
    char f3[LINK_MAX_FRAME_LEN];
    size_t f3_len = build_raw_frame(f3, sizeof(f3), "PNG", "\n");
    bool got = false;
    for (size_t i = 0; i < f3_len; i++) {
        got = link_parser_feed(&parser, (uint8_t)f3[i], &msg, &err);
    }
    ASSERT_TRUE(got);
    ASSERT_EQ_INT(LINK_OK, err);
    ASSERT_EQ_INT(LINK_CMD_PNG, msg.cmd);

    /* Bad checksum line yields LINK_ERR_CHECKSUM on newline */
    f3[f3_len - 2U] = (f3[f3_len - 2U] == '0') ? '1' : '0';
    for (size_t i = 0; i < f3_len - 1U; i++) {
        ASSERT_TRUE(!link_parser_feed(&parser, (uint8_t)f3[i], &msg, &err));
        ASSERT_EQ_INT(LINK_OK, err);
    }
    ASSERT_TRUE(!link_parser_feed(&parser, (uint8_t)f3[f3_len - 1U], &msg, &err));
    ASSERT_EQ_INT(LINK_ERR_CHECKSUM, err);
}

/* ---- ACK / Retry state machine tests ----------------------------------- */

static void test_tx_normal_ack(void) {
    link_tx_ctx_t tx;
    link_tx_init(&tx);
    ASSERT_EQ_INT(LINK_TX_IDLE, link_tx_state(&tx));
    ASSERT_TRUE(!link_tx_is_busy(&tx));

    link_msg_t alm;
    memset(&alm, 0, sizeof(alm));
    alm.cmd = LINK_CMD_ALM;
    alm.data.alm.slot = 0;
    alm.data.alm.hour = 7;
    alm.data.alm.min = 0;
    alm.data.alm.sec = 0;
    alm.data.alm.waves = 5;
    alm.data.alm.days = 0x1FU;

    ASSERT_EQ_INT(LINK_OK, link_tx_start(&tx, &alm, 1000U));
    ASSERT_EQ_INT(LINK_TX_WAIT_ACK, link_tx_state(&tx));
    ASSERT_TRUE(link_tx_is_busy(&tx));
    ASSERT_EQ_INT(LINK_CMD_ALM, link_tx_pending_cmd(&tx));

    size_t flen = 0U;
    const char *frame = link_tx_frame(&tx, &flen);
    ASSERT_TRUE(frame != NULL && flen > 0U);
    link_msg_t decoded;
    ASSERT_EQ_INT(LINK_OK, link_decode(frame, flen, &decoded));
    ASSERT_EQ_INT(LINK_CMD_ALM, decoded.cmd);

    /* Starting another command while in flight must return LINK_ERR_TX_BUSY */
    link_msg_t png;
    memset(&png, 0, sizeof(png));
    png.cmd = LINK_CMD_PNG;
    ASSERT_EQ_INT(LINK_ERR_TX_BUSY, link_tx_start(&tx, &png, 1050U));

    /* Unrelated messages (STA, EVT, ACK for PNG) do not resolve pending ALM */
    link_msg_t rx;
    memset(&rx, 0, sizeof(rx));
    rx.cmd = LINK_CMD_STA;
    ASSERT_TRUE(!link_tx_handle_rx(&tx, &rx));
    ASSERT_EQ_INT(LINK_TX_WAIT_ACK, link_tx_state(&tx));

    memset(&rx, 0, sizeof(rx));
    rx.cmd = LINK_CMD_ACK;
    rx.data.ack.cmd = LINK_CMD_PNG;
    ASSERT_TRUE(!link_tx_handle_rx(&tx, &rx));
    ASSERT_EQ_INT(LINK_TX_WAIT_ACK, link_tx_state(&tx));

    /* Matching ACK resolves to ACKED */
    rx.data.ack.cmd = LINK_CMD_ALM;
    ASSERT_TRUE(link_tx_handle_rx(&tx, &rx));
    ASSERT_EQ_INT(LINK_TX_ACKED, link_tx_state(&tx));
    ASSERT_TRUE(!link_tx_is_busy(&tx));
    ASSERT_EQ_INT(0U, link_tx_retries(&tx));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 2000U));

    /* Next command can start immediately */
    ASSERT_EQ_INT(LINK_OK, link_tx_start(&tx, &png, 2000U));
    ASSERT_EQ_INT(LINK_TX_WAIT_ACK, link_tx_state(&tx));
}

static void test_tx_nak_handling(void) {
    link_tx_ctx_t tx;
    link_tx_init(&tx);

    link_msg_t clr;
    memset(&clr, 0, sizeof(clr));
    clr.cmd = LINK_CMD_CLR;
    ASSERT_EQ_INT(LINK_OK, link_tx_start(&tx, &clr, 100U));

    link_msg_t nak;
    memset(&nak, 0, sizeof(nak));
    nak.cmd = LINK_CMD_NAK;
    nak.data.nak.cmd = LINK_CMD_CLR;
    nak.data.nak.err = LINK_ERR_BUSY;

    ASSERT_TRUE(link_tx_handle_rx(&tx, &nak));
    ASSERT_EQ_INT(LINK_TX_NAKED, link_tx_state(&tx));
    ASSERT_EQ_INT(LINK_ERR_BUSY, link_tx_nak_err(&tx));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 500U));

    /* NAK without err code */
    link_msg_t tst;
    memset(&tst, 0, sizeof(tst));
    tst.cmd = LINK_CMD_TST;
    tst.data.tst.waves = 5;
    ASSERT_EQ_INT(LINK_OK, link_tx_start(&tx, &tst, 600U));

    memset(&nak, 0, sizeof(nak));
    nak.cmd = LINK_CMD_NAK;
    nak.data.nak.cmd = LINK_CMD_TST;
    nak.data.nak.err = LINK_ERR_NONE;
    ASSERT_TRUE(link_tx_handle_rx(&tx, &nak));
    ASSERT_EQ_INT(LINK_TX_NAKED, link_tx_state(&tx));
    ASSERT_EQ_INT(LINK_ERR_NONE, link_tx_nak_err(&tx));
}

static void test_tx_retries_and_timeout(void) {
    link_tx_ctx_t tx;
    link_tx_init(&tx);

    link_msg_t png;
    memset(&png, 0, sizeof(png));
    png.cmd = LINK_CMD_PNG;

    /* Initial TX at t=0 */
    ASSERT_EQ_INT(LINK_OK, link_tx_start(&tx, &png, 0U));
    ASSERT_EQ_INT(0U, link_tx_retries(&tx));

    /* Before 200 ms -> no retry */
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 199U));
    ASSERT_EQ_INT(0U, link_tx_retries(&tx));

    /* t=200 -> Retry 1 */
    ASSERT_EQ_INT(LINK_TX_EVENT_SEND, link_tx_tick(&tx, 200U));
    ASSERT_EQ_INT(1U, link_tx_retries(&tx));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 200U)); /* idempotent at same ms */
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 399U));

    /* t=400 -> Retry 2 */
    ASSERT_EQ_INT(LINK_TX_EVENT_SEND, link_tx_tick(&tx, 400U));
    ASSERT_EQ_INT(2U, link_tx_retries(&tx));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 599U));

    /* t=600 -> Retry 3 */
    ASSERT_EQ_INT(LINK_TX_EVENT_SEND, link_tx_tick(&tx, 600U));
    ASSERT_EQ_INT(3U, link_tx_retries(&tx));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 799U));

    /* t=800 -> Final timeout failure after 3 retries */
    ASSERT_EQ_INT(LINK_TX_EVENT_TIMEOUT, link_tx_tick(&tx, 800U));
    ASSERT_EQ_INT(LINK_TX_TIMEOUT, link_tx_state(&tx));
    ASSERT_EQ_INT(3U, link_tx_retries(&tx));
    ASSERT_TRUE(!link_tx_is_busy(&tx));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, 1000U));

    /* Also test ACK succeeding after retry #2 + uint32 wrap-around */
    uint32_t t0 = UINT32_MAX - 50U;
    ASSERT_EQ_INT(LINK_OK, link_tx_start(&tx, &png, t0));
    ASSERT_EQ_INT(LINK_TX_EVENT_NONE, link_tx_tick(&tx, t0 + 199U));
    ASSERT_EQ_INT(LINK_TX_EVENT_SEND, link_tx_tick(&tx, t0 + 200U)); /* wrapped across 0 */
    ASSERT_EQ_INT(1U, link_tx_retries(&tx));

    link_msg_t ack;
    memset(&ack, 0, sizeof(ack));
    ack.cmd = LINK_CMD_ACK;
    ack.data.ack.cmd = LINK_CMD_PNG;
    ASSERT_TRUE(link_tx_handle_rx(&tx, &ack));
    ASSERT_EQ_INT(LINK_TX_ACKED, link_tx_state(&tx));

    /* Cannot start STM->ESP command on TX state machine */
    link_msg_t sta;
    memset(&sta, 0, sizeof(sta));
    sta.cmd = LINK_CMD_STA;
    ASSERT_EQ_INT(LINK_ERR_RANGE, link_tx_start(&tx, &sta, 100U));
}

static void test_diagnostic_strings(void) {
    ASSERT_EQ_STR("ALM", link_cmd_str(LINK_CMD_ALM));
    ASSERT_EQ_STR("BUSY", link_err_str(LINK_ERR_BUSY));
    ASSERT_EQ_STR("RINGING", link_state_str(LINK_STATE_RINGING));
    ASSERT_EQ_STR("DISARMED", link_evt_str(LINK_EVT_DISARMED));
    ASSERT_EQ_STR("CHECKSUM", link_status_str(LINK_ERR_CHECKSUM));
    ASSERT_EQ_STR("TX_BUSY", link_status_str(LINK_ERR_TX_BUSY));
}

int main(void) {
    RUN_TEST(test_roundtrip_esp_commands);
    RUN_TEST(test_roundtrip_stm_commands);
    RUN_TEST(test_invalid_checksums_and_syntax);
    RUN_TEST(test_out_of_range_fields);
    RUN_TEST(test_buffer_too_small_and_params);
    RUN_TEST(test_stream_parser);
    RUN_TEST(test_tx_normal_ack);
    RUN_TEST(test_tx_nak_handling);
    RUN_TEST(test_tx_retries_and_timeout);
    RUN_TEST(test_diagnostic_strings);

    printf("\nTests run: %d, failed: %d\n", g_tests_run, g_tests_failed);
    return (g_tests_failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
