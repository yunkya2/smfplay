#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "panel.h"

static char output[4096];
static void capture(const char *s)
{
    assert(strlen(output) + strlen(s) < sizeof(output));
    strcat(output, s);
}
#define fputs(s, stream) capture(s)
#include "panel.c"
#undef fputs

#define SEND(...) do { const uint8_t bytes[] = {__VA_ARGS__}; \
    panel_event(bytes, sizeof(bytes)); } while (0)

int main(void)
{
    channel *c = &channels[0];
    unsigned i;
    panel_open("A:\\dir\\song.mid", "A\033B", 65000);
    assert(strstr(output, "song.mid") && !strstr(output, "dir"));
    assert(strstr(output, "A?B") && strstr(output, "00:00 / 01:05"));
    assert(strstr(output, "Drums") && strstr(output, "\033[21;1H16"));
    for (i = 0; i < 128; ++i)
        assert(gm[i] && strlen(gm[i]) <= 20);
    output[0] = 0;
    SEND(0xc0, 40);
    SEND(0xb0, 0, 2);
    SEND(0xb0, 32, 3);
    SEND(0xb0, 7, 80);
    SEND(0xb0, 10, 42);
    SEND(0xb0, 11, 60);
    SEND(0x90, 60, 99);
    SEND(0x90, 61, 80);
    SEND(0x90, 61, 0);
    panel_update(99);
    assert(!output[0]);
    panel_update(100);
    assert(strstr(output, "Violin") && strstr(output, "C4   99"));
    assert(c->msb == 2 && c->lsb == 3 && c->volume == 80 &&
           c->pan == 42 && c->expression == 60);
    output[0] = 0;
    panel_update(200);
    assert(!output[0]);
    SEND(0x80, 60, 0);
    assert(c->head == 128);
    SEND(0x90, 127, 127);
    SEND(0xb0, 123, 0);
    assert(c->head == 128 && c->program == 40);
    SEND(0xf0, 0x41, 0x10, 0x42, 0x12, 0x40);
    SEND(0, 0x7f, 0, 0x41, 0xf7);
    assert(!c->program && c->volume == 100 && c->pan == 64);
    SEND(0xcf, 127);
    SEND(0xf0, 0x7e, 127, 9, 1, 0xf7);
    assert(!channels[15].program);
    panel_finish(65000);
    assert(strstr(output, "01:05 / 01:05") && strstr(output, "\033[23;1H"));
    puts("panel tests passed");
    return 0;
}
