/* link_protocol.h -- UART frame codec shared by ESP32 and STM32 (T2.2).
   Frame: $<CMD>[,<arg>]**<XOR>\n   XOR = 2 hex digits over the bytes
   between '$' and the first '*' (i.e. "CMD" or "CMD,args").
   Pure C, no HAL: host-unit-testable. See docs/protocol.md. */
#ifndef LINK_PROTOCOL_H
#define LINK_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LINK_MAX_ARGS   40                 /* longest arg list, e.g. STA */
#define LINK_MAX_FRAME  64                 /* $ + CMD + , + args + **XX + \n */

typedef struct {
    char cmd[4];                 /* 3-letter command, NUL-terminated */
    char args[LINK_MAX_ARGS];    /* raw arg string ("" if none) */
} link_msg_t;

/* XOR of n bytes, the frame checksum. */
uint8_t link_xor(const char *s, size_t n);

/* Serialize m into out (NUL-terminated, trailing '\n'). Returns the byte
   length written, or -1 if it would not fit in cap. */
int link_build(const link_msg_t *m, char *out, size_t cap);

/* Incremental parser: feed one received byte at a time. Returns true and
   fills out when a complete, checksum-valid frame ends ('\n'); returns
   false otherwise (mid-frame, or a bad/oversized frame that was dropped). */
typedef struct {
    char    buf[LINK_MAX_FRAME];
    uint8_t len;
    bool    overflow;            /* current frame already too long -> drop at \n */
} link_parser_t;

void link_parser_reset(link_parser_t *p);
bool link_feed(link_parser_t *p, char c, link_msg_t *out);

#endif /* LINK_PROTOCOL_H */
