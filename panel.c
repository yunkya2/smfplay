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
    uint8_t program, msb, lsb, volume, pan, expression;
    /* Linked stack of held keys, newest first. 128 marks the end. */
    uint8_t head, next[128], velocity[128];
} channel;

static channel channels[16];
static unsigned dirty, pending, cursor;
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
        case 121: c->expression = 127; break;
        case 120: case 123: silence(c); break;
        default: return;
        }
        break;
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

static void row(unsigned i)
{
    channel *c = &channels[i];
    unsigned key = c->head;
    char line[100], note[8] = "---";
    static const char *const names[] = {
        "C","C#","D","D#","E","F","F#","G","G#","A","A#","B"
    };
    if (key < 128)
        sprintf(note, "%s%d", names[key % 12], (int)(key / 12) - 1);
    sprintf(line, "\033[%u;1H%2u  %3d  %-20s %3d/%3d  %3d  %3d  %3d  %4s  %3d\033[K",
            i + 6, i + 1, c->program, i == 9 ? "Drums" : gm[c->program],
            c->msb, c->lsb, c->volume, c->pan, c->expression, note,
            key < 128 ? c->velocity[key] : 0);
    fputs(line, stdout);
    dirty &= ~(1u << i);
}

static void clock_line(unsigned long ms)
{
    char line[96];
    seconds = ms / 1000;
    sprintf(line, "\033[3;1HTime   %02lu:%02lu / %02lu:%02lu    ESC or Q to stop\033[K",
            seconds / 60, seconds % 60, total / 60, total % 60);
    fputs(line, stdout);
}

/* Keep escape codes and partial multibyte characters out of the console. */
static int sjis_pair(const char *s)
{
    unsigned char a = s[0], b = s[1];
    return ((a >= 0x81 && a <= 0x9f) || (a >= 0xe0 && a <= 0xef)) &&
           b >= 0x40 && b <= 0xfc && b != 0x7f;
}

static void label(const char *s)
{
    char buf[64];
    unsigned n = 0;
    while (*s && n < sizeof(buf) - 1) {
        unsigned char ch = *s;
        if (sjis_pair(s)) {
            if (n + 2 >= sizeof(buf))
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
    fputs(buf, stdout);
}

void panel_open(const char *path, const char *title, unsigned long duration_ms)
{
    unsigned i;
    const char *p;
    for (p = path; *p; ++p)
        if (sjis_pair(p))
            ++p;
        else if (*p == '/' || *p == '\\' || *p == ':')
            path = p + 1;
    reset();
    used = pending = cursor = 0;
    refresh = 100;
    total = duration_ms / 1000;
    fputs("\033[2J\033[1;1HFile   ", stdout);
    label(path);
    fputs("\033[2;1HTitle  ", stdout);
    label(*title ? title : "-");
    clock_line(0);
    fputs("\033[5;1HCh  Pgm  GM Instrument        MSB/LSB  Vol  Pan  Exp  Note  Vel", stdout);
    for (i = 0; i < 16; ++i)
        row(i);
}

void panel_restart(int module_reset)
{
    if (module_reset)
        reset();
    used = pending = 0;
    refresh = 100;
    if (seconds)
        clock_line(0);
}

/* One console write per idle poll so the scheduler can recheck time. */
void panel_update(unsigned long ms)
{
    if (ms >= refresh) {
        refresh = ms + 100;
        pending |= dirty;
        if (ms / 1000 != seconds) {
            clock_line(ms);
            return;
        }
    }
    if (pending) {
        while (!(pending & (1u << cursor)))
            cursor = (cursor + 1) & 15;
        pending &= ~(1u << cursor);
        row(cursor);
        cursor = (cursor + 1) & 15;
    }
}

void panel_finish(unsigned long ms)
{
    unsigned i;
    for (i = 0; i < 16; ++i) {
        if (channels[i].head < 128 || (dirty & (1u << i))) {
            silence(&channels[i]);
            row(i);
        }
    }
    clock_line(ms);
    fputs("\033[23;1H\033[K", stdout);
}
