#include "link_protocol.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* feed a whole C-string through the parser, return last link_feed result */
static bool feed_str(link_parser_t *p, const char *s, link_msg_t *out)
{
    bool got = false;
    for (; *s; s++) got = link_feed(p, *s, out);
    return got;
}

int main(void)
{
    /* round-trip: build then parse */
    link_msg_t m = { "ALM", "0,070000,5,1F" };
    char frame[LINK_MAX_FRAME];
    int n = link_build(&m, frame, sizeof frame);
    CHECK(n > 0);
    CHECK(frame[0] == '$');
    CHECK(frame[n - 1] == '\n');

    link_parser_t p; link_parser_reset(&p);
    link_msg_t out;
    CHECK(feed_str(&p, frame, &out));
    CHECK(strcmp(out.cmd, "ALM") == 0);
    CHECK(strcmp(out.args, "0,070000,5,1F") == 0);

    /* no-arg command */
    link_msg_t png = { "PNG", "" };
    n = link_build(&png, frame, sizeof frame);
    CHECK(n > 0);
    CHECK(feed_str(&p, frame, &out));
    CHECK(strcmp(out.cmd, "PNG") == 0);
    CHECK(out.args[0] == '\0');

    /* known checksum: XOR of "PNG" = 0x50^0x4E^0x47 = 0x59 -> "$PNG**59\n" */
    CHECK(strcmp(frame, "$PNG**59\n") == 0);

    /* corrupted checksum is rejected */
    link_parser_reset(&p);
    CHECK(!feed_str(&p, "$PNG**58\n", &out));

    /* garbage before a good frame: parser recovers after the stray '\n' */
    link_parser_reset(&p);
    CHECK(!feed_str(&p, "xxx\n", &out));
    CHECK(feed_str(&p, "$PNG**59\n", &out));
    CHECK(strcmp(out.cmd, "PNG") == 0);

    /* overflow frame (no newline for ages) is dropped, parser still usable */
    link_parser_reset(&p);
    char huge[200]; memset(huge, 'A', sizeof huge - 1); huge[sizeof huge - 1] = '\0';
    CHECK(!feed_str(&p, huge, &out));
    CHECK(!link_feed(&p, '\n', &out));
    CHECK(feed_str(&p, "$PNG**59\n", &out));

    /* STA-style multi-arg frame */
    link_msg_t sta = { "STA", "ARMED,070000,-,0,0" };
    n = link_build(&sta, frame, sizeof frame);
    CHECK(n > 0);
    CHECK(feed_str(&p, frame, &out));
    CHECK(strcmp(out.args, "ARMED,070000,-,0,0") == 0);

    printf(fails ? "test_link: %d FAILED\n" : "test_link: OK\n", fails);
    return fails ? 1 : 0;
}
