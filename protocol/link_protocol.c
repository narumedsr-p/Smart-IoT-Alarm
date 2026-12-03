#include "link_protocol.h"
#include <string.h>

uint8_t link_xor(const char *s, size_t n)
{
    uint8_t x = 0;
    for (size_t i = 0; i < n; i++) x ^= (uint8_t)s[i];
    return x;
}

static char hexdig(uint8_t v) { return "0123456789ABCDEF"[v & 0x0F]; }

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int link_build(const link_msg_t *m, char *out, size_t cap)
{
    char payload[LINK_MAX_FRAME];
    size_t n = 0;
    for (const char *c = m->cmd; *c && n < sizeof payload; c++) payload[n++] = *c;
    if (m->args[0]) {
        if (n < sizeof payload) payload[n++] = ',';
        for (const char *a = m->args; *a && n < sizeof payload; a++) payload[n++] = *a;
    }
    if (n >= sizeof payload) return -1;              /* payload didn't fit */

    uint8_t x = link_xor(payload, n);
    /* $ + payload + ** + XX + \n + NUL */
    if (n + 6 > cap) return -1;
    size_t o = 0;
    out[o++] = '$';
    memcpy(out + o, payload, n); o += n;
    out[o++] = '*'; out[o++] = '*';
    out[o++] = hexdig(x >> 4); out[o++] = hexdig(x);
    out[o++] = '\n';
    out[o] = '\0';
    return (int)o;
}

void link_parser_reset(link_parser_t *p)
{
    p->len = 0;
    p->overflow = false;
}

bool link_feed(link_parser_t *p, char c, link_msg_t *out)
{
    if (c == '\n') {
        bool overflow = p->overflow;
        uint8_t len = p->len;
        link_parser_reset(p);                        /* ready for next frame */
        if (overflow || len < 5) return false;       /* need at least $X**XX */
        char *b = p->buf;
        if (b[0] != '$' || b[len - 3] != '*' || b[len - 4] != '*') return false;
        int hi = hexval(b[len - 2]), lo = hexval(b[len - 1]);
        if (hi < 0 || lo < 0) return false;
        size_t plen = len - 5;                        /* between '$' and first '*' */
        if (link_xor(b + 1, plen) != (uint8_t)((hi << 4) | lo)) return false;

        /* split "CMD" or "CMD,args" */
        size_t cut = 1;
        while (cut < 1 + plen && b[cut] != ',') cut++;
        size_t cmdlen = cut - 1;
        if (cmdlen == 0 || cmdlen >= sizeof out->cmd) return false;
        memcpy(out->cmd, b + 1, cmdlen);
        out->cmd[cmdlen] = '\0';
        size_t alen = (1 + plen) - (cut + (b[cut] == ',' ? 1 : 0));
        if (b[cut] != ',') alen = 0;
        if (alen >= sizeof out->args) return false;
        if (alen) memcpy(out->args, b + cut + 1, alen);
        out->args[alen] = '\0';
        return true;
    }

    if (p->len >= LINK_MAX_FRAME) { p->overflow = true; return false; }
    p->buf[p->len++] = c;
    return false;
}
