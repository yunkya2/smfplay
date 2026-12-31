#include "panel.h"
#include <stdio.h>
#include <string.h>

static const char *const gm[128] = {
    "Acoustic Grand Piano","Bright Piano","Electric Grand","Honky-tonk Piano",
    "Electric Piano 1","Electric Piano 2","Harpsichord","Clavinet",
    "Celesta","Glockenspiel","Music Box","Vibraphone",
    "Marimba","Xylophone","Tubular Bells","Dulcimer",
    "Drawbar Organ","Percussive Organ","Rock Organ","Church Organ",
    "Reed Organ","Accordion","Harmonica","Tango Accordion",
    "Nylon Guitar","Steel Guitar","Jazz Guitar","Clean Guitar",
    "Muted Guitar","Overdriven Guitar","Distortion Guitar","Guitar Harmonics",
    "Acoustic Bass","Finger Bass","Pick Bass","Fretless Bass",
    "Slap Bass 1","Slap Bass 2","Synth Bass 1","Synth Bass 2",
    "Violin","Viola","Cello","Contrabass",
    "Tremolo Strings","Pizzicato Strings","Orchestral Harp","Timpani",
    "String Ensemble 1","String Ensemble 2","Synth Strings 1","Synth Strings 2",
    "Choir Aahs","Voice Oohs","Synth Voice","Orchestra Hit",
    "Trumpet","Trombone","Tuba","Muted Trumpet",
    "French Horn","Brass Section","Synth Brass 1","Synth Brass 2",
    "Soprano Sax","Alto Sax","Tenor Sax","Baritone Sax",
    "Oboe","English Horn","Bassoon","Clarinet",
    "Piccolo","Flute","Recorder","Pan Flute",
    "Blown Bottle","Shakuhachi","Whistle","Ocarina",
    "Square Lead","Sawtooth Lead","Calliope Lead","Chiff Lead",
    "Charang Lead","Voice Lead","Fifths Lead","Bass + Lead",
    "New Age Pad","Warm Pad","Polysynth Pad","Choir Pad",
    "Bowed Pad","Metallic Pad","Halo Pad","Sweep Pad",
    "Rain","Soundtrack","Crystal","Atmosphere",
    "Brightness","Goblins","Echoes","Sci-Fi",
    "Sitar","Banjo","Shamisen","Koto",
    "Kalimba","Bag Pipe","Fiddle","Shanai",
    "Tinkle Bell","Agogo","Steel Drums","Woodblock",
    "Taiko Drum","Melodic Tom","Synth Drum","Reverse Cymbal",
    "Guitar Fret Noise","Breath Noise","Seashore","Bird Tweet",
    "Telephone Ring","Helicopter","Applause","Gunshot"
};

typedef struct {
    uint16_t bend;
    uint8_t program, msb, lsb, volume, pan, expression;
    /* Linked stack of held keys, newest first. 128 marks the end. */
    uint8_t head, next[128], velocity[128];
} channel;

static channel channels[16];
static unsigned dirty, pending, detail_pending, cursor;
static unsigned long refresh, seconds, total;
static uint8_t sysex[11];
static unsigned used;

static void silence(channel *c)
{
    c->head = 128;
    memset(c->velocity, 0, sizeof(c->velocity));
}

static void reset(void)
{
    int i;
    memset(channels, 0, sizeof(channels));
    for (i = 0; i < 16; ++i) {
        channel *c = &channels[i];
        c->volume = 100;
        c->pan = 64;
        c->bend = 8192;
        c->expression = 127;
        silence(c);
    }
    dirty = 0xffff;
}

static void message(unsigned status, unsigned a, unsigned b)
{
    unsigned i = status & 15;
    channel *c = &channels[i];
    switch (status >> 4) {
    case 8:
    case 9:
        if (c->velocity[a]) {
            uint8_t *link = &c->head;
            while (*link != a)
                link = &c->next[*link];
            *link = c->next[a];
        }
        c->velocity[a] = status < 0x90 ? 0 : b;
        if (c->velocity[a]) {
            c->next[a] = c->head;
            c->head = a;
        }
        break;
    case 11:
        switch (a) {
        case 0: c->msb = b; break;
        case 32: c->lsb = b; break;
        case 7: c->volume = b; break;
        case 10: c->pan = b; break;
        case 11: c->expression = b; break;
        case 121: c->bend = 8192; c->expression = 127; break;
        case 120: case 123: silence(c); break;
        default: return;
        }
        break;
    case 14: c->bend = (b << 7) | a; break;
    case 12: c->program = a; break;
    default: return;
    }
    dirty |= 1u << i;
}

/* F7 continuation events arrive without the SMF packet marker. */
void panel_event(const uint8_t *data, size_t len)
{
    static const uint8_t gs[] = {0x42,0x12,0x40,0,0x7f,0,0x41,0xf7};
    if (len && data[0] >= 0x80 && data[0] < 0xf0) {
        used = 0;
        if (len >= 2 && data[1] < 128 &&
            ((data[0] >> 4) == 12 || (len >= 3 && data[2] < 128)))
            message(data[0], data[1], len >= 3 ? data[2] : 0);
        return;
    }
    while (len--) {
        uint8_t byte = *data++;
        if (byte == 0xf0)
            used = 0;
        else if (!used)
            return;
        sysex[used++] = byte;
        if (byte == 0xf7) {
            if ((used == 6 && sysex[1] == 0x7e && sysex[3] == 9 &&
                 sysex[4] == 1) ||
                (used == 11 && sysex[1] == 0x41 &&
                 !memcmp(sysex + 3, gs, sizeof(gs))))
                reset();
            used = 0;
        } else if (used == sizeof(sysex))
            used = 0;
    }
}

/* Fixed cell widths keep the last console column free for auto-wrap. */
/* Human68k attributes (puni/code.txt). Each half restores defaults. */
#define NORMAL "\033[0m"
#define HEADER "\033[43m"
typedef struct {
    char meters[80]; /* cursor + 42 cells + four colors + reset + NUL */
    char detail[72]; /* cursor + 51 cells + white keyboard + reset + NUL */
} display_row;
static display_row previous[16];
static smf_map timeline;
static size_t change;
static unsigned track_count;
static int info_pending;
static char last_info[112];

static char *bar(char *p, unsigned value, unsigned width)
{
    unsigned filled = (value * width + 127) >> 7;
    memset(p, '=', filled);
    memset(p + filled, '.', width - filled);
    p[width] = ' ';
    return p + width + 1;
}

static char *marker(char *p, unsigned pos)
{
    memcpy(p, "---+--- ", 8);
    p[pos] = '*';
    return p + 8;
}

static void format_row(display_row *out, unsigned i)
{
    channel *c = &channels[i];
    unsigned key = c->head;
    char note[8] = "---";
    static const char *const names[] = {
        "C","C#","D","D#","E","F","F#","G","G#","A","A#","B"
    };
    char *line = out->meters;
    char *p = line + sprintf(line, "\033[%u;1H%2u ", i + 6, i + 1);
    if (key < 128)
        sprintf(note, "%s%d", names[key % 12], (int)(key / 12) - 1);
    p = bar(p, key < 128 ? c->velocity[key] : 0, 6);
    memcpy(p, "\033[31m", 5);
    p = bar(p + 5, c->volume, 7);
    memcpy(p, "\033[32m", 5);
    p = bar(p + 5, c->expression, 7);
    memcpy(p, "\033[36m", 5);
    p = marker(p + 5, (c->pan * 7u) >> 7);
    memcpy(p, "\033[35m", 5);
    p = marker(p + 5, (c->bend * 7u) >> 14);
    p[-1] = '|';
    strcpy(p, NORMAL);
    line = out->detail;
    p = line + sprintf(line, "\033[%u;43H%3u %-20s|%4s \033[33m", i + 6, (unsigned)c->program,
                 i == 9 ? "Drums" : gm[c->program], note);
    memcpy(p, "|..|..|..|..|..|..|..", 21);
    for (; key < 128; key = c->next[key])
        if (key >= 24 && key < 108)
            p[(key - 24) >> 2] = '#';
    strcpy(p + 21, NORMAL);
    dirty &= ~(1u << i);
}

static void row(unsigned i, int finishing)
{
    display_row next, *old = &previous[i];
    format_row(&next, i);
    /* A new MIDI event may arrive between halves. Give the queued
       detail priority and leave new meter changes for the next refresh. */
    if (!finishing && (detail_pending & (1u << i))) {
        detail_pending &= ~(1u << i);
        if (strcmp(old->meters, next.meters))
            dirty |= 1u << i;
    } else if (strcmp(old->meters, next.meters)) {
        strcpy(old->meters, next.meters);
        fputs(next.meters, stdout);
        if (!finishing && strcmp(old->detail, next.detail)) {
            /* Return to the MIDI scheduler before the second write. */
            detail_pending |= 1u << i;
            pending |= 1u << i;
            dirty |= 1u << i;
            return;
        }
    }
    if (strcmp(old->detail, next.detail)) {
        strcpy(old->detail, next.detail);
        fputs(next.detail, stdout);
    }
}

static int format_clock(char *line, unsigned long ms, const char *status)
{
    seconds = ms / 1000;
    return sprintf(line, "\033[1;1H" HEADER "X68k SMFPLAY.X  |  MIDI play display panel     %02lu:%02lu / %02lu:%02lu     %s  TRK %u" NORMAL "\033[K",
            seconds / 60, seconds % 60, total / 60, total % 60, status, track_count);
}

static void clock_line(unsigned long ms, const char *status)
{
    char line[112];
    format_clock(line, ms, status);
    fputs(line, stdout);
}

static void advance_info(unsigned long ms)
{
    while (change < timeline.count && timeline.items[change].ms <= ms) {
        ++change;
        info_pending = 1;
    }
}

static int format_info(char *line)
{
    static const smf_change initial = {0,120,4,2};
    const smf_change *s = change ? &timeline.items[change - 1] : &initial;
    info_pending = 0;
    return sprintf(line, "\033[4;1HTMP    %lu BPM     METER %u/%lu     |  MIDI CH 01-16     |  GM PROGRAMS\033[K",
                   (unsigned long)s->bpm, (unsigned)s->beats, 1UL << s->power);
}

static void info_line(void)
{
    char line[112];
    format_info(line);
    if (strcmp(last_info, line)) {
        strcpy(last_info, line);
        fputs(line, stdout);
    }
}

/* Keep escape codes and partial multibyte characters out of the console. */
static int sjis_pair(const char *s)
{
    unsigned char a = s[0], b = s[1];
    return ((a >= 0x81 && a <= 0x9f) || (a >= 0xe0 && a <= 0xef)) &&
           b >= 0x40 && b <= 0xfc && b != 0x7f;
}

static unsigned label(char *buf, const char *s)
{
    unsigned n = 0;
    while (*s && n < 64 - 1) {
        unsigned char ch = *s;
        if (sjis_pair(s)) {
            if (n + 2 >= 64)
                break;
            buf[n++] = *s++;
            buf[n++] = *s++;
        } else {
            buf[n++] = ((ch >= 32 && ch <= 126) ||
                        (ch >= 0xa1 && ch <= 0xdf)) ? ch : '?';
            ++s;
        }
    }
    buf[n] = 0;
    return n;
}

void panel_open(const char *path, const char *title, unsigned long duration_ms,
                unsigned long bytes, unsigned tracks, const smf_map *map)
{
    unsigned i;
    const char *p;
    for (p = path; *p; ++p)
        if (sjis_pair(p))
            ++p;
        else if (*p == '/' || *p == '\\' || *p == ':')
            path = p + 1;
    reset();
    used = detail_pending = pending = cursor = 0;
    refresh = 100;
    total = duration_ms / 1000;
    static char frame[sizeof(previous) + 6 * 112];
    char *dst = frame;
    timeline = *map;
    track_count = tracks;
    change = 0;
    advance_info(0);
    dst += sprintf(dst, NORMAL "\033[2J");
    dst += format_clock(dst, 0, "PLAY");
    dst += sprintf(dst, "\033[2;1HTITLE  ");
    dst += label(dst, *title ? title : "-");
    dst += sprintf(dst, "\033[3;1HFILE   ");
    dst += label(dst, path);
    dst += sprintf(dst, "  (%lu bytes)", bytes);
    int info_len = format_info(last_info);
    memcpy(dst, last_info, info_len);
    dst += info_len;
    dst += sprintf(dst, "\033[5;1H" HEADER "CH VELO   VOL.    EXP.    PAN     PITCH  |PRG PROG NAME           |NOTE c1 c2 c3 c4 c5 c6 c7 " NORMAL);
    for (i = 0; i < 16; ++i) {
        format_row(&previous[i], i);
        strcpy(dst, previous[i].meters);
        dst += strlen(dst);
        strcpy(dst, previous[i].detail);
        dst += strlen(dst);
    }
    strcpy(dst, "\033[22;1H[ESC] Stop   [Q] Stop     |  # Key down    * Position    + Center ---------------------------");
    fputs(frame, stdout);
}

void panel_restart(int module_reset)
{
    if (module_reset)
        reset();
    used = detail_pending = pending = 0;
    refresh = 100;
    if (change)
        info_pending = 1;
    change = 0;
    advance_info(0);
    if (info_pending)
        info_line();
    if (seconds)
        clock_line(0, "PLAY");
}

/* One console write per idle poll so the scheduler can recheck time. */
void panel_update(unsigned long ms)
{
    if (ms >= refresh) {
        refresh = ms + 100;
        pending |= dirty;
        advance_info(ms);
        if (ms / 1000 != seconds) {
            clock_line(ms, "PLAY");
            return;
        }
    }
    if (info_pending) {
        info_line();
        return;
    }
    if (pending) {
        while (!(pending & (1u << cursor)))
            cursor = (cursor + 1) & 15;
        pending &= ~(1u << cursor);
        row(cursor, 0);
        cursor = (cursor + 1) & 15;
    }
}

void panel_finish(unsigned long ms)
{
    unsigned i;
    for (i = 0; i < 16; ++i) {
        if (channels[i].head < 128 || (dirty & (1u << i))) {
            silence(&channels[i]);
            row(i, 1);
        }
    }
    advance_info(ms);
    if (info_pending)
        info_line();
    clock_line(ms, "STOP");
    fputs(NORMAL "\033[23;1H\033[K", stdout);
}
