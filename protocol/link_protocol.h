#ifndef LINK_PROTOCOL_H
#define LINK_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Number of alarm slots supported on STM32 (ids 0..3). */
#define LINK_ALARM_SLOTS     4

/** Special slot values used by STA (ring_slot) and CAN (cancel test ring). */
#define LINK_SLOT_NONE       ((int8_t)-1)
#define LINK_SLOT_TEST       ((int8_t)-2)

/** Wave target bounds (1..20 for active alarms / test ring). */
#define LINK_MIN_WAVES       1U
#define LINK_MAX_WAVES       20U

/** Maximum encoded frame buffer size (including trailing NUL). */
#define LINK_MAX_FRAME_LEN   64U

/** Sender retransmission parameters (Section 2.2). */
#define LINK_ACK_TIMEOUT_MS  200U
#define LINK_MAX_RETRIES     3U

typedef enum {
    LINK_OK = 0,
    LINK_ERR_PARAM,       /**< NULL pointer or invalid API parameter */
    LINK_ERR_BUF_SMALL,   /**< Output buffer too small or line overflow */
    LINK_ERR_SYNTAX,      /**< Malformed framing, delimiter, or arg count */
    LINK_ERR_CHECKSUM,    /**< XOR checksum mismatch */
    LINK_ERR_UNKNOWN_CMD, /**< Unrecognized command or event subtype */
    LINK_ERR_RANGE,       /**< Argument format or range violation */
    LINK_ERR_TX_BUSY      /**< Transmitter already waiting for ACK/NAK */
} link_status_t;

typedef enum {
    LINK_CMD_NONE = 0,
    /* ESP32 -> STM32 */
    LINK_CMD_TIM,
    LINK_CMD_ALM,
    LINK_CMD_CAN,
    LINK_CMD_CLR,
    LINK_CMD_TST,
    LINK_CMD_PNG,
    /* STM32 -> ESP32 */
    LINK_CMD_ACK,
    LINK_CMD_NAK,
    LINK_CMD_STA,
    LINK_CMD_EVT,
    LINK_CMD_WAV
} link_cmd_t;

typedef enum {
    LINK_ERR_NONE = 0,
    LINK_ERR_SLOT,
    LINK_ERR_ARG,
    LINK_ERR_BUSY
} link_err_t;

typedef enum {
    LINK_STATE_IDLE = 0,
    LINK_STATE_ARMED,
    LINK_STATE_RINGING,
    LINK_STATE_DISMISSED
} link_state_t;

typedef enum {
    LINK_EVT_RINGING = 0,
    LINK_EVT_DISMISSED,
    LINK_EVT_SKIPPED,
    LINK_EVT_DISARMED
} link_evt_type_t;

typedef struct {
    link_cmd_t cmd;
    union {
        /* LINK_CMD_TIM: TIM,YYMMDDhhmmss,w */
        struct {
            uint8_t year;    /**< 0..99 (2000..2099) */
            uint8_t month;   /**< 1..12 */
            uint8_t day;     /**< 1..31 (calendar-validated) */
            uint8_t hour;    /**< 0..23 */
            uint8_t min;     /**< 0..59 */
            uint8_t sec;     /**< 0..59 */
            uint8_t weekday; /**< 1..7 (Mon=1 .. Sun=7) */
        } tim;

        /* LINK_CMD_ALM: ALM,slot,hhmmss,N,DD */
        struct {
            uint8_t slot;    /**< 0..3 */
            uint8_t hour;    /**< 0..23 */
            uint8_t min;     /**< 0..59 */
            uint8_t sec;     /**< 0..59 */
            uint8_t waves;   /**< 1..20 */
            uint8_t days;    /**< 0x00..0x7F (bit0=Mon .. bit6=Sun, 0x00=once) */
        } alm;

        /* LINK_CMD_CAN: CAN,slot | CAN,T */
        struct {
            int8_t slot;     /**< 0..3 or LINK_SLOT_TEST (-2) */
        } can;

        /* LINK_CMD_TST: TST,N */
        struct {
            uint8_t waves;   /**< 1..20 */
        } tst;

        /* LINK_CMD_ACK: ACK,cmd */
        struct {
            link_cmd_t cmd;  /**< ESP->STM command acknowledged */
        } ack;

        /* LINK_CMD_NAK: NAK,cmd[,err] */
        struct {
            link_cmd_t cmd;  /**< ESP->STM command rejected */
            link_err_t err;  /**< LINK_ERR_NONE if omitted */
        } nak;

        /* LINK_CMD_STA: STA,state,hhmmss,ring_slot,cnt,N */
        struct {
            link_state_t state;
            uint8_t      hour;      /**< 0..23 */
            uint8_t      min;       /**< 0..59 */
            uint8_t      sec;       /**< 0..59 */
            int8_t       ring_slot; /**< 0..3, LINK_SLOT_NONE (-1), LINK_SLOT_TEST (-2) */
            uint8_t      cnt;       /**< 0..20 */
            uint8_t      waves;     /**< 0..20 */
        } sta;

        /* LINK_CMD_EVT: EVT,{RINGING|DISMISSED|SKIPPED|DISARMED},slot[,sec] */
        struct {
            link_evt_type_t type;
            uint8_t         slot;   /**< 0..3 */
            uint32_t        sec;    /**< Valid for LINK_EVT_DISMISSED; 0 otherwise */
        } evt;

        /* LINK_CMD_WAV: WAV,slot,cnt,N */
        struct {
            uint8_t slot;           /**< 0..3 */
            uint8_t cnt;            /**< 0..20 */
            uint8_t waves;          /**< 1..20 */
        } wav;
    } data;
} link_msg_t;

/** Byte-by-byte stream parser state (ignores noise before '$', handles \r\n or \n). */
typedef struct {
    char   buf[LINK_MAX_FRAME_LEN];
    size_t len;
    bool   in_frame;
    bool   overflow;
} link_parser_t;

typedef enum {
    LINK_TX_IDLE = 0,
    LINK_TX_WAIT_ACK,
    LINK_TX_ACKED,
    LINK_TX_NAKED,
    LINK_TX_TIMEOUT
} link_tx_state_t;

typedef enum {
    LINK_TX_EVENT_NONE = 0, /**< No action needed */
    LINK_TX_EVENT_SEND,     /**< Caller should transmit link_tx_frame() */
    LINK_TX_EVENT_TIMEOUT   /**< Retries exhausted; transaction timed out */
} link_tx_event_t;

/** Non-blocking ACK/retry state machine (one command in flight at a time). */
typedef struct {
    link_tx_state_t state;
    link_cmd_t      pending_cmd;
    link_err_t      nak_err;
    uint8_t         retries_used;
    uint32_t        last_tx_ms;
    char            frame[LINK_MAX_FRAME_LEN];
    size_t          frame_len;
} link_tx_ctx_t;

/**
 * Compute the 8-bit XOR checksum of a byte range (typically between '$' and '*').
 */
uint8_t link_xor_checksum(const char *data, size_t len);

/**
 * Encode a message into `$<CMD>[,<arg>]*<XOR>\n` (NUL-terminated).
 *
 * @param msg      Source message (validated before encoding).
 * @param out_buf  Destination buffer.
 * @param buf_size Capacity of out_buf in bytes (must hold frame + NUL).
 * @param out_len  Optional; receives encoded byte length excluding NUL.
 * @return LINK_OK on success, or LINK_ERR_PARAM / LINK_ERR_BUF_SMALL / LINK_ERR_RANGE.
 */
link_status_t link_encode(const link_msg_t *msg,
                          char *out_buf,
                          size_t buf_size,
                          size_t *out_len);

/**
 * Decode a single frame `$<CMD>[,<arg>]*<XOR>[\r][\n]` with strict validation.
 *
 * @param frame     Frame buffer (leading '$' required; trailing \r\n or \n optional).
 * @param frame_len Length of frame in bytes.
 * @param out       Decoded message output.
 * @return LINK_OK on success, or an error status.
 */
link_status_t link_decode(const char *frame, size_t frame_len, link_msg_t *out);

/** Initialize / reset the byte-by-byte stream parser. */
void link_parser_init(link_parser_t *parser);

/**
 * Feed one received UART byte into the stream parser.
 * Ignores noise before '$', resyncs on unexpected '$', handles \r\n and \n,
 * and rejects oversized lines cleanly.
 *
 * @param parser  Parser state.
 * @param byte    Incoming byte.
 * @param out     Filled when a valid frame completes.
 * @param err_out Optional; set to LINK_OK unless a line completed with an error.
 * @return true when a valid frame was decoded into *out; false otherwise.
 */
bool link_parser_feed(link_parser_t *parser,
                      uint8_t byte,
                      link_msg_t *out,
                      link_status_t *err_out);

/** Initialize / reset the ACK/retry transmitter state machine to LINK_TX_IDLE. */
void link_tx_init(link_tx_ctx_t *ctx);

/**
 * Start a new ESP->STM command transaction (only when no command is in flight).
 * Encodes the frame into ctx so link_tx_frame() is immediately ready to send.
 *
 * @return LINK_OK if started; LINK_ERR_TX_BUSY if waiting for ACK; or validation error.
 */
link_status_t link_tx_start(link_tx_ctx_t *ctx,
                            const link_msg_t *msg,
                            uint32_t now_ms);

/**
 * Get the encoded frame buffer and length for the current/last transaction.
 * Returns NULL if no frame has been encoded.
 */
const char *link_tx_frame(const link_tx_ctx_t *ctx, size_t *out_len);

/**
 * Process a decoded incoming message against the pending transaction.
 * Resolves LINK_TX_WAIT_ACK to LINK_TX_ACKED or LINK_TX_NAKED if cmd matches.
 *
 * @return true if this message resolved the pending command; false otherwise.
 */
bool link_tx_handle_rx(link_tx_ctx_t *ctx, const link_msg_t *rx_msg);

/**
 * Advance the retry timer using caller-supplied now_ms.
 * Emits LINK_TX_EVENT_SEND at 200 ms intervals up to LINK_MAX_RETRIES (3) retries,
 * then transitions to LINK_TX_TIMEOUT and returns LINK_TX_EVENT_TIMEOUT.
 */
link_tx_event_t link_tx_tick(link_tx_ctx_t *ctx, uint32_t now_ms);

/** Query helpers for link_tx_ctx_t. */
link_tx_state_t link_tx_state(const link_tx_ctx_t *ctx);
bool            link_tx_is_busy(const link_tx_ctx_t *ctx);
uint8_t         link_tx_retries(const link_tx_ctx_t *ctx);
link_err_t      link_tx_nak_err(const link_tx_ctx_t *ctx);
link_cmd_t      link_tx_pending_cmd(const link_tx_ctx_t *ctx);

/** Static string helpers for diagnostics (never return NULL). */
const char *link_cmd_str(link_cmd_t cmd);
const char *link_err_str(link_err_t err);
const char *link_state_str(link_state_t state);
const char *link_evt_str(link_evt_type_t evt);
const char *link_status_str(link_status_t status);

#ifdef __cplusplus
}
#endif

#endif /* LINK_PROTOCOL_H */
