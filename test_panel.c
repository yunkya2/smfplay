#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "panel.h"

static char output[4096];
static unsigned writes;
static void capture(const char *s)
{
    assert(strlen(output) + strlen(s) < sizeof(output));
    ++writes;
    strcat(output, s);
}
#define fputs(s, stream) capture(s)
#include "panel.c"
#undef fputs

#define SEND(...) do { const uint8_t bytes[] = {__VA_ARGS__}; \
    panel_event(bytes, sizeof(bytes)); } while (0)

static void check_width(const char *p)
{
    unsigned col = 1, row = 0;
    while (*p) {
        if (*p != 27) {
            ++p;
            assert(col++ <= 93);
            continue;
        }
        assert(p[1] == '[');
        p += 2;
        const char *args = p;
        p += strspn(p, "0123456789;");
        assert(*p && strchr("HmJK", *p));
        if (*p == 'H') {
            if (row >= 5 && row <= 21)
                assert(col == 43 || col == 94);
            assert(sscanf(args, "%u;%u", &row, &col) == 2);
            assert(row >= 1 && row <= 23 && col >= 1);
        }
        ++p;
    }
}

int main(void)
{
    channel *c = &channels[0];
    unsigned i;
    smf_change changes[] = {{0, 120, 4, 2}, {500, 90, 3, 3}};
    smf_map map = {changes, 2};
    panel_open("A:\\dir\\song.mid", "A\033B", 65000, 12345, 2, &map);
    assert(writes == 1);
    assert(strstr(output, "12345 bytes") && strstr(output, "120 BPM"));
    assert(strstr(output, "4/4") && strstr(output, "\033[43mCH"));
    assert(strstr(output, "\033[31m======. \033[32m======= "));
    assert(strstr(output, "\033[36m---*--- \033[35m---*---|"));
    assert(strstr(output, "\033[33m|..") && strstr(output, "\033[0m"));
    check_width(output);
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
    assert(writes == 2 && !strstr(output, "Violin"));
    SEND(0xb0, 7, 100);
    panel_update(101);
    assert(writes == 3);
    check_width(output);
    assert(strstr(output, "Violin") && strstr(output, "C4 "));
    assert(c->msb == 2 && c->lsb == 3 && c->volume == 100 &&
           c->pan == 42 && c->expression == 60);
    output[0] = 0;
    panel_update(200);
    assert(strstr(output, "\033[31m======.") && !strstr(output, "Violin"));
    output[0] = 0;
    panel_update(201);
    assert(!output[0]);
    assert(c->bend == 8192);
    SEND(0xe0, 0, 0);
    SEND(0x90, 24, 127);
    SEND(0x90, 107, 127);
    panel_update(300);
    panel_update(301);
    assert(!c->bend && strstr(output, "*--+---") && strstr(output, "#..|..|..#..|..|..|.#"));
    output[0] = 0;
    SEND(0xe0, 127, 127);
    panel_update(400);
    assert(c->bend == 16383 && strstr(output, "---+--*"));
    output[0] = 0;
    SEND(0xb0, 121, 0);
    panel_update(500);
    assert(strstr(output, "90 BPM") && strstr(output, "3/8"));
    assert(!strstr(output, "Violin"));
    panel_update(501);
    assert(c->bend == 8192 && !strstr(output, "Violin"));
    output[0] = 0;
    panel_restart(0);
    assert(strstr(output, "120 BPM") && strstr(output, "4/4"));
    SEND(0x80, 24, 0);
    SEND(0x80, 107, 0);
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
    panel_update(100);
    output[0] = 0;
    SEND(0xb0, 7, 100);
    panel_update(200);
    assert(!output[0]);
    panel_finish(65000);
    assert(strstr(output, "01:05 / 01:05") && strstr(output, "\033[0m\033[23;1H"));
    puts("panel tests passed");
    return 0;
}
