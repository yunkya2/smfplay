#include "smf.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEADER(f,n,h,l) 'M','T','h','d',0,0,0,6,0,f,0,n,h,l
#define TRACK(n) 'M','T','r','k',0,0,0,n
#define END 0,0xff,0x2f,0

static void tests(void)
{
    uint8_t song[] = {
        HEADER(0,1,0,96), TRACK(23),
        0,0x90,60,90, 96,61,91,
        0,0xff,0x51,3,0x03,0xd0,0x90,
        96,0xc2,9, 0,10, 96,0xff,0x2f,0
    };
    uint8_t merged[] = {
        HEADER(1,2,0,3), TRACK(21),
        0,0xff,3,1,'A', 1,0xff,0x51,3,0x03,0xd0,0x90,
        2,0xc0,1, 0,2, END,
        TRACK(14), 0,0xff,3,1,'B', 1,0xd1,3, 2,4, END
    };
    uint8_t sysex[] = {
        HEADER(0,1,0xe7,40), TRACK(21),
        0,0xf0,2,1,0xf7, 0,0xff,0x51,3,0,0,1,
        10,0xf7,2,0xf8,0xf7, END
    };
    uint8_t ties[] = {
        HEADER(1,2,0,10), TRACK(14),
        0,0xff,0x51,3,0,0,1, 2,0xc0,1, END,
        TRACK(7), 1,0xc1,2, END
    };
    /* At maximum tempo value, 255 ticks fit the narrow path, but
       256 plus the carried remainder can overflow a uint32_t. */
    uint8_t wide[] = {
        HEADER(0,1,1,224), TRACK(28),
        0,0xff,0x51,3,0xff,0xff,0xff,
        0x81,0x7e,0xc0,1, 0x82,0,0xc0,2,
        0xff,0xff,0xff,0x7f,0xc0,3, 1,0xc0,4, END
    };
    /* All three events land in ms 0, but only equal us use input order.
       Track 0 also names the song later than track 1. */
    uint8_t subms[] = {
        HEADER(1,3,0x7f,0xff), TRACK(12),
        2,0xff,3,1,'X', 0,0xc0,1, END,
        TRACK(12), 0,0xff,3,1,'Y', 1,0xc1,2, END,
        TRACK(7), 2,0xc2,3, END
    };
    uint8_t bad[] = { HEADER(0,1,0,1), TRACK(5), 128,128,128,128,0 };
    smf_event *e;
    smf_info info;
    size_t n, i;
    uint8_t meter[] = {
        HEADER(1,2,0,96), TRACK(27),
        0,0xff,0x58,4,3,2,24,8,
        96,0xff,0x51,3,0x03,0xd0,0x90,
        0,0xff,0x58,4,6,3,24,8, END,
        TRACK(8), 0x81,0x40,0xc0,9, END
    };
    smf_map map;
    assert(!smf_parse_map(meter,sizeof meter,&e,&n,&info,&map));
    assert(n == 1 && e[0].time_us == 750000 && e[0].data[1] == 9);
    assert(map.count == 2 && map.items[0].ms == 0 && map.items[0].bpm == 120);
    assert(map.items[0].beats == 3 && map.items[0].power == 2);
    assert(map.items[1].ms == 500 && map.items[1].bpm == 240);
    assert(map.items[1].beats == 6 && map.items[1].power == 3);
    free(map.items);
    smf_free(e);
    assert(!smf_parse(song,sizeof song,&e,&n,&info));
    smf_event *sentinel = e;
    size_t stale = n;
    assert(smf_parse(song,sizeof song,&sentinel,&stale,NULL) == SMF_ERR_ARGUMENT);
    assert(!sentinel && !stale);
    assert(n == 4 && e[0].time_us == 0 && e[1].time_us == 500000);
    assert(e[1].len == 3 && !memcmp(e[1].data,"\x90\x3d\x5b",3));
    assert(e[2].time_us == 750000 && e[3].time_us == 750000);
    assert(e[3].len == 2 && !memcmp(e[3].data,"\xc2\x0a",2));
    assert(info.duration_us == 1000000);
    smf_free(e);
    for (i = 0; i < sizeof song; ++i) {
        assert(smf_parse(song,i,&e,&n,&info) < 0);
        assert(!e && !n);
    }
    song[9] = 2;
    assert(smf_parse(song,sizeof song,&e,&n,&info) == SMF_ERR_FORMAT);
    assert(!smf_parse(merged,sizeof merged,&e,&n,&info));
    assert(n == 4 && !strcmp(info.title,"A"));
    assert(e[0].time_us == 166666 && e[0].data[1] == 3);
    for (i = 1; i < n; ++i)
        assert(e[i].time_us == 333333);
    assert(e[1].data[1] == 1 && e[2].data[1] == 2 && e[3].data[1] == 4);
    smf_free(e);
    assert(!smf_parse(sysex,sizeof sysex,&e,&n,&info));
    uint8_t original[sizeof sysex];
    memcpy(original, sysex, sizeof sysex);
    memset(sysex, 0, sizeof sysex); /* Output must own its payload. */
    assert(n == 2 && e[1].time_us == 10000);
    assert(e[0].len == 3 && !memcmp(e[0].data,"\xf0\x01\xf7",3));
    assert(e[1].len == 2 && !memcmp(e[1].data,"\xf8\xf7",2));
    smf_free(e);
    memcpy(sysex, original, sizeof sysex);
    sysex[12] = 0xe3;
    assert(!smf_parse(sysex,sizeof sysex,&e,&n,&info));
    assert(e[1].time_us == 8341);
    smf_free(e);
    assert(!smf_parse(ties,sizeof ties,&e,&n,&info));
    assert(n == 2 && !e[0].time_us && !e[1].time_us);
    assert(e[0].data[0] == 0xc0 && e[1].data[0] == 0xc1);
    smf_free(e);
    assert(!smf_parse(wide,sizeof wide,&e,&n,&info));
    assert(n == 4);
    assert(e[0].time_us == 254ULL * 0xffffff / 480);
    assert(e[1].time_us == 510ULL * 0xffffff / 480);
    assert(e[2].time_us == (510ULL + 0xfffffff) * 0xffffff / 480);
    assert(info.duration_us == (511ULL + 0xfffffff) * 0xffffff / 480);
    smf_free(e);
    assert(!smf_parse(subms,sizeof subms,&e,&n,&info));
    assert(n == 3 && !strcmp(info.title,"X") && info.duration_us == 30);
    assert(e[0].time_us == 15 && e[0].data[0] == 0xc1);
    assert(e[1].time_us == 30 && e[1].data[0] == 0xc0);
    assert(e[2].time_us == 30 && e[2].data[0] == 0xc2);
    smf_free(e);
    assert(smf_parse(bad,sizeof bad,&e,&n,&info) == SMF_ERR_VLQ);
    bad[22] = 0;
    bad[23] = 1;
    assert(smf_parse(bad,sizeof bad,&e,&n,&info) == SMF_ERR_EVENT);
    bad[23] = 0xf0;
    bad[24] = 3;
    assert(smf_parse(bad,sizeof bad,&e,&n,&info) == SMF_ERR_TRUNCATED);
    puts("Synthetic tests passed");
}

/* FNV-1a over the pre-optimization stream: big-endian ms (8 bytes),
   length (4 bytes), then every MIDI byte, in playback order. */
static uint64_t fingerprint(const smf_event *e, size_t n)
{
    uint64_t h = UINT64_C(14695981039346656037);
    const uint64_t prime = UINT64_C(1099511628211);
    size_t i;
    for (i = 0; i < n; ++i) {
        uint64_t ms = e[i].time_us / 1000;
        int shift;
        uint32_t j;
        for (shift = 56; shift >= 0; shift -= 8)
            h = (h ^ (uint8_t)(ms >> shift)) * prime;
        for (shift = 24; shift >= 0; shift -= 8)
            h = (h ^ (uint8_t)(e[i].len >> shift)) * prime;
        for (j = 0; j < e[i].len; ++j)
            h = (h ^ e[i].data[j]) * prime;
    }
    return h;
}

static int dump(const char *path)
{
    FILE *fp = fopen(path,"rb");
    long size;
    uint8_t *buf;
    smf_event *e;
    smf_info info;
    size_t n, i;
    int rc;
    if (!fp) {
        perror(path);
        return 1;
    }
    if (fseek(fp,0,SEEK_END) || (size = ftell(fp)) <= 0 ||
        fseek(fp,0,SEEK_SET)) {
        fclose(fp);
        return 1;
    }
    buf = malloc(size);
    if (!buf || fread(buf,1,size,fp) != (size_t)size) {
        free(buf);
        fclose(fp);
        return 1;
    }
    fclose(fp);
    smf_map map;
    rc = smf_parse_map(buf,size,&e,&n,&info,&map);
    free(map.items);
    free(buf);
    if (rc) {
        fprintf(stderr,"%s parse error %d\n",path,rc);
        return 1;
    }
    const char *base = strrchr(path, '/');
    if (!strcmp(base ? base+1 : path, "XMAS88.MID")) {
        assert(n == 1674 && info.duration_us == 52896800);
        assert(fingerprint(e,n) == UINT64_C(0x01537006534c2d60));
        puts("XMAS88.MID all 1674 events match baseline (ms, order, bytes)");
    }
    printf("format %d, %d tracks, division %d, %lu events, %llu us\n",
           info.format,info.ntracks,info.division,(unsigned long)n,
           (unsigned long long)info.duration_us);
    for (i = 0; i < n && i < 20; ++i) {
        uint32_t j;
        printf("%10llu us",(unsigned long long)e[i].time_us);
        for (j = 0; j < e[i].len; ++j)
            printf(" %02X",(unsigned)e[i].data[j]);
        putchar('\n');
    }
    smf_free(e);
    return 0;
}

int main(int argc, char **argv)
{
    tests();
    return argc > 1 ? dump(argv[1]) : 0;
}
