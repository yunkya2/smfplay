/* SMF to RCP 2.0. All offsets refer to bytes, independent of host endian. */
#include "smf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { HEADER = 0x586, TRACK = 44, LIMIT = 65532, NTR = 18 };
typedef struct {
    uint8_t *bytes;
    unsigned used, capacity, last;
    uint32_t time;
    struct { uint32_t start; uint16_t offset; /* < LIMIT */ } *note;
} Track;

typedef struct {
    smf_info info;
    Track tr[NTR];
    uint8_t header[HEADER];
    unsigned ppq, bpm, num, den, warnings, bar;
    uint32_t previous, fraction;
    uint32_t end;
} Song;

static int append(Track *t, unsigned code, unsigned a, unsigned b)
{
    if (t->used >= LIMIT)
        return SMF_ERR_OVERFLOW;
    if (t->used == t->capacity) {
        unsigned cap = t->capacity ? t->capacity * 2 : 64;
        uint8_t *p = realloc(t->bytes, cap);
        if (!p)
            return SMF_ERR_MEMORY;
        t->bytes = p;
        t->capacity = cap;
        if (!t->used) {
            memset(p, 0, 8);
            memset(p+8, ' ', 36);
            t->used = TRACK;
        }
    }
    uint8_t *p = t->bytes + t->used;
    p[0] = code;
    p[1] = 0;
    p[2] = a;
    p[3] = b;
    t->used += 4;
    return 0;
}

/* Step belongs to the preceding command, never to its SysEx payload. */
static int emit(Song *s, Track *t, uint32_t at, unsigned code,
                unsigned a, unsigned b)
{
    unsigned bar = s->bar;
    int rc;
    while (t->time < at) {
        unsigned step = at - t->time;
        unsigned left = bar ? bar - t->time % bar : 0;
        if (step > 240)
            step = 240;
        if (left && step > left)
            step = left;
        if (!t->last) {
            t->last = t->used ? t->used : TRACK;
            if ((rc = append(t, 0, 0, 0)))
                return rc;
        }
        t->bytes[t->last+1] = step;
        t->last = 0;
        t->time += step;
        if (step == left && (rc = append(t, 0xfd, 0, 0)))
            return rc;
    }
    t->last = t->used ? t->used : TRACK;
    return append(t, code, a, b);
}

static int release(Song *s, Track *t, unsigned key, uint32_t at)
{
    unsigned pos = t->note ? t->note[key].offset : 0;
    if (!pos) {
        s->warnings++;
        return 0;
    }
    uint32_t start = t->note[key].start;
    t->note[key].offset = 0;
    if (at == start)
        s->warnings++;
    while (at - start > 255) {
        unsigned span = s->bar ? s->bar - start % s->bar : 240;
        if (span > 240)
            span = 240;
        t->bytes[pos+2] = span + 1; /* overlap the retrigger by one step */
        unsigned velocity = t->bytes[pos+3];
        start += span;
        if (start >= t->time) {
            int rc = emit(s,t,start,key,1,velocity);
            if (rc) return rc;
            pos = t->last;
            continue;
        }

        /* Other events already span this interval. Split the step that
           contains the retrigger, keeping SysEx payloads with their owner. */
        while (span > t->bytes[pos+1]) {
            span -= t->bytes[pos+1];
            pos += 4;
        }
        unsigned rest = t->bytes[pos+1] - span;
        t->bytes[pos+1] = span;
        pos += 4;
        while (pos < t->used && (t->bytes[pos] == 0xf7 || t->bytes[pos] == 0xfd))
            pos += 4;
        unsigned old = t->used;
        int rc = append(t,key,1,velocity);
        if (rc) return rc;
        memmove(t->bytes+pos+4,t->bytes+pos,old-pos);
        t->bytes[pos] = key;
        t->bytes[pos+1] = rest;
        t->bytes[pos+2] = 1;
        t->bytes[pos+3] = velocity;
        if (t->last >= pos)
            t->last += 4;
        for (unsigned k=0; k<128; k++)
            if (t->note[k].offset >= pos)
                t->note[k].offset += 4;
    }
    t->bytes[pos+2] = at == start ? 1 : at - start;
    return 0;
}

static int convert_event(void *ctx, uint32_t tick, unsigned status,
                         unsigned meta, const uint8_t *p, uint32_t len)
{
    Song *s = ctx;
    unsigned div = s->info.division;
    /* Carry the rounding remainder. Chords cost no divisions. */
    uint32_t delta = tick - s->previous;
    uint32_t at = s->end;
    if (delta) {
        if (delta > 8000000UL) { /* ppq <= 480 */
            at += (delta/div)*s->ppq;
            delta %= div;
        }
        uint32_t scaled = delta*s->ppq + s->fraction;
        uint32_t whole = scaled/div;
        s->fraction = scaled - whole*div;
        at += whole;
        s->previous = tick;
    }
    Track *t = &s->tr[status < 240 ? status & 15 : 0];
    int rc;
    s->end = at;
    if (status == 255) {
        if (meta == 0x58) {
            if (!tick && len == 4 && p[0] && p[1] <= 7) {
                s->num = p[0];
                s->den = 1u << p[1];
                s->bar = s->ppq * 4 * s->num / s->den;
            } else
                s->warnings++;
        } else if (meta == 0x51 && len == 3) {
            uint32_t us = ((uint32_t)p[0]<<16) | (p[1]<<8) | p[2];
            if (!us)
                return SMF_ERR_EVENT;
            if (!tick) {
                unsigned bpm = (60000000UL + us/2)/us;
                if (bpm < 8 || bpm > 250)
                    s->warnings++;
                s->bpm = bpm < 8 ? 8 : bpm > 250 ? 250 : bpm;
            } else {
                uint32_t d = us * s->bpm;
                unsigned ratio = (3840000000UL/d);
                if (3840000000UL%d >= (d+1)/2)
                    ratio++;
                if (!ratio || ratio > 255)
                    s->warnings++;
                return emit(s,t,at,0xe7,!ratio ? 1 : ratio > 255 ? 255 : ratio,0);
            }
        } else if (meta == 0x21 || meta == 0x59)
            s->warnings++;
        return 0;
    }
    if (status >= 240) {
        if (status != 240 || !len || len > 1016 || p[len-1] != 247)
            goto unsupported;
        for (unsigned i=0; i+1<len; i++)
            if (p[i] >= 128)
                goto unsupported;
        if ((rc = emit(s,t,at,0x98,0,0)))
            return rc;
        for (unsigned i=0; i<len; i+=2)
            if ((rc = append(t,0xf7,p[i],i+1<len ? p[i+1] : 247)))
                return rc;
        return 0;
    }
    unsigned a = p[0], b = len == 2 ? p[1] : 0;
    switch (status >> 4) {
    case 8: return release(s,t,a,at);
    case 9:
        if (b && !t->note) {
            t->note = calloc(128,sizeof(*t->note));
            if (!t->note) return SMF_ERR_MEMORY;
        }
        if (!b || t->note[a].offset) {
            rc = release(s,t,a,at);
            if (rc || !b)
                return rc;
            s->warnings++;
        }
        rc = emit(s,t,at,a,1,b);
        t->note[a].start = at;
        t->note[a].offset = t->last;
        return rc;
    case 10: return emit(s,t,at,0xed,a,b);
    case 11: return emit(s,t,at,0xeb,a,b);
    case 12: return emit(s,t,at,0xec,a,0);
    case 13: return emit(s,t,at,0xea,a,0);
    case 14: return emit(s,t,at,0xee,a,b);
    }
unsupported:
    s->warnings++;
    return 0;
}

static int build(Song *s, const uint8_t *buf, size_t size, unsigned ppq)
{
    s->ppq = ppq;
    s->fraction = (buf[12]*256u + buf[13])/2;
    s->bar = ppq*4;
    s->num = s->den = 4;
    s->bpm = 120;
    int rc = smf_visit(buf,size,&s->info,convert_event,s);
    if (rc)
        return rc;
    uint8_t *h = s->header;
    memcpy(h,"RCM-PC98V2.0(C)COME ON MUSIC",28);
    memset(h+32,' ',400);
    memcpy(h+32,s->info.title,strlen(s->info.title));
    h[0x1c0] = ppq;
    h[0x1e7] = ppq >> 8;
    h[0x1c1] = s->bpm;
    h[0x1c2] = s->num;
    h[0x1c3] = s->den;
    h[0x1e6] = NTR;
    for (unsigned i=0; i<8; i++)
        memset(h+0x41e + i*48,247,24);
    for (unsigned i=0; i<NTR; i++) {
        Track *t = &s->tr[i];
        for (unsigned k=0; t->note && k<128; k++)
            if (t->note[k].offset) {
                if ((rc = release(s,t,k,s->end)))
                    return rc;
                s->warnings++;
            }
        int active = t->used || !i;
        if ((rc = emit(s,t,active ? s->end : 0,0xfe,0,0)))
            return rc;
        t->bytes[0] = t->used;
        t->bytes[1] = t->used >> 8;
        t->bytes[2] = i+1;
        t->bytes[4] = active ? i : 255;
    }
    return 0;
}

static void clear_song(Song *s)
{
    for (unsigned i=0; i<NTR; i++) {
        free(s->tr[i].note);
        free(s->tr[i].bytes);
    }
    memset(s,0,sizeof(*s));
}

#ifdef __m68k__
#include <x68k/dos.h>
#define input_fd(path) _dos_open(path,0)
#define output_fd(path) _dos_create(path,0)
#define close_fd _dos_close
#define seek_fd _dos_seek
#define read_fd _dos_read
#define write_fd _dos_write
#define CONSOLE_EOL "\r\n"
#else
#include <fcntl.h>
#include <unistd.h>
#define input_fd(path) open(path,O_RDONLY)
#define output_fd(path) open(path,O_WRONLY|O_CREAT|O_TRUNC,0666)
#define close_fd close
#define seek_fd lseek
#define read_fd read
#define write_fd write
#define CONSOLE_EOL "\n"
#endif

static int write_failed;

static void put_text(int fd, const char *s)
{
    long len = strlen(s);
    if (write_fd(fd,s,len) != len) write_failed = 1;
}

static void number(int fd, const char *key, long value)
{
    char buf[13], *p = buf+sizeof(buf);
    *--p = 0;
    unsigned long v = value < 0 ? 0UL-(unsigned long)value : (unsigned long)value;
    do { *--p = '0'+v%10; v /= 10; } while (v);
    if (value < 0) *--p = '-';
    put_text(fd,key);
    put_text(fd,p);
}

static int save(const Song *s, const char *path)
{
    int f = output_fd(path);
    if (f < 0)
        return 1;
    int ok = write_fd(f,(const char *)s->header,HEADER) == HEADER;
    for (unsigned i=0; ok && i<NTR; i++)
        ok = write_fd(f,(const char *)s->tr[i].bytes,s->tr[i].used) == (long)s->tr[i].used;
    return close_fd(f) != 0 || !ok;
}

enum { BAD_EVENT=1, IO_ERROR=16, CONVERSION=17, BAD_FORMAT=18, USAGE=20, NO_RCD=21 };

#ifdef __m68k__
extern struct dos_psp *_PSP;
extern const struct dos_comline *_cmdline;

static size_t field_copy(char *dst, const char *src, size_t limit)
{
    size_t n = 0;
    while (n < limit && src[n]) {
        dst[n] = src[n];
        n++;
    }
    dst[n] = 0;
    return n;
}

static void copy_tail(char *tail)
{
    size_t n = 0;
    while (n < _cmdline->len) {
        char c = _cmdline->buffer[n];
        if (!c || c=='\r' || c=='\n') break;
        tail[n++] = c;
    }
    tail[n] = 0;
}
#endif

typedef struct {
    char mode;
    unsigned limit;
    int quiet;
    const char *input, *output;
} Options;

static int options(Options *o, int argc, char **argv)
{
    o->limit = 48;
#ifdef __m68k__
    /* MMDSP appends the unquoted directory entry. Preserve repeated spaces
       from the original command line when startup split the filename. */
    if (argc > 3 && !strcasecmp(argv[1],"-bn") && argv[2][0]!='-') {
        static char raw[256];
        copy_tail(raw);
        char *name = raw + strspn(raw," \t");
        name += strcspn(name," \t");
        name += strspn(name," \t");
        size_t n = strlen(name);
        while (n && (name[n-1]==' ' || name[n-1]=='\t')) name[--n] = 0;
        int i = 3;
        while (i < argc && argv[i][0]!='-') i++;
        if (i == argc && !strpbrk(name,"\"'")) {
            o->input = name;
            o->mode = 'B';
            o->quiet = 1;
            return 1;
        }
    }
#endif
    for (int i=1; i<argc; i++) {
        const char *p = argv[i];
        if (!*p) return 0;
        if (*p!='-') {
            if (!o->input) o->input = p;
            else if (!o->output) o->output = p;
            else return 0;
            continue;
        }
        p++;
        if (!*p) return 0;
        while (*p) {
            char c = *p++;
            if (c >= 'a' && c <= 'z') c -= 'a'-'A';
            if (strchr("CBPKR",c)) o->mode = c;
            else if (c == 'N') o->quiet = 1;
            else if (c == 'T') {
                o->limit = 240;
                if (*p >= '0' && *p <= '9') {
                    unsigned n = 0;
                    do {
                        n = n*10 + (*p++ - '0');
                        if (n > 480) return 0;
                    } while (*p >= '0' && *p <= '9');
                    if (n < 48) return 0;
                    o->limit = n;
                }
            } else return 0;
        }
    }
    if (o->mode == 'R') return !o->input;
    return o->input && (!o->output || !o->mode || o->mode == 'C');
}

static const char *leaf(const char *path)
{
    const char *name = path;
    for (; *path; path++)
        if (*path == '/' || *path == '\\' || *path == ':') name = path+1;
    return name;
}

static int open_input(char *path, int extended)
{
    static const char *ext[] = {".MID",".mid",".STD",".std",".MFF",".mff"};
    if (strchr(leaf(path),'.')) return input_fd(path);
    char *suffix = path + strlen(path);
    for (int i=0; i<(extended ? 6 : 2); i++) {
        strcpy(suffix,ext[i]);
        int f = input_fd(path);
        if (f >= 0) return f;
    }
    *suffix = 0;
    return input_fd(path);
}

#ifdef __m68k__
#include <stddef.h>

/* Common prefix of rcddef293.mac and rcddef300.mac (68000 alignment). */
typedef struct {
    char title[4], version[4];
    uint32_t mark;
    volatile uint8_t valid;
    uint8_t tone, word, fmt;
    uint8_t *data;
    uint8_t reserved[12];
    void (*init)(void), (*setup)(void), (*begin)(void), (*end)(void);
    uint8_t midi[16];
    volatile uint32_t act;
    uint8_t work[38];
    uint32_t totalcount;
    char filename[30];
    uint8_t other[102];
    uint32_t bufcap;
} Rcd;
_Static_assert(offsetof(Rcd,init)==32 && offsetof(Rcd,act)==64 &&
               offsetof(Rcd,totalcount)==106 && offsetof(Rcd,bufcap)==242,
               "RCD layout");

static Rcd *find_rcd(void)
{
    extern struct dos_mep *_MCB; /* elf2x68k startup A0 */
    int stack = _dos_super(0);
    Rcd *found = NULL;
    struct dos_mep *m = _MCB;
    while (m->prev_mp) m = m->prev_mp;
    for (; m; m=m->next_mp) {
        uintptr_t addr = (uintptr_t)m & 0xffffff;
        if ((uintptr_t)m->block_end < addr+0x100+sizeof(Rcd)) continue;
        Rcd *r = (Rcd *)(addr+0x100);
        if (!memcmp(r->title,"RCD ",4) && r->mark == 0x12345678 &&
            memcmp(r->version,"2.92",4)>=0 && r->version[0]<='3')
        {
            found = r;
            break;
        }
    }
    if (stack >= 0) _dos_super(stack);
    return found;
}

/* Human68k's original environment survives _SETBLOCK.
   _GETENV has no destination size argument. */
static const char *panel_path(void)
{
    extern const char *_ENV0;
    if (_ENV0 && (intptr_t)_ENV0 != -1) {
        for (const char *p = _ENV0+4; *p; p += strlen(p)+1)
            if (!strncasecmp(p,"PATH=",5)) return p+5;
    }
    return "";
}

static int launch(const char *file, char mode)
{
    struct dos_comline cmd = {2, {'-',mode,0}};
    return _dos_loadexec(file,&cmd,NULL);
}

/* No stdio, allocation or newlib exit handlers after releasing the heap. */
static void report_code(const char *label, int code)
{
    char digits[13]; /* sign, 10 digits, CR/LF */
    char *d = digits+sizeof(digits);
    *--d = '\n';
    *--d = '\r';
    unsigned v = code < 0 ? 0u-(unsigned)code : (unsigned)code;
    do {
        *--d = '0'+v%10;
        v /= 10;
    } while (v);
    if (code < 0) *--d = '-';
    _dos_write(2,label,strlen(label));
    _dos_write(2,d,digits+sizeof(digits)-d);
}

/* Keep arguments on the stack across panel's heap release. Human68k
   command tails are at most 255 bytes, plus argv[0] and separators. */
typedef struct {
    char args[512];
    char input[256];
    long size;
    Rcd *r;
    int checked, detail;
    const char *stage;
} Diagnostic;

static void log_path(char *path)
{
    size_t n = field_copy(path,_PSP->exe_path,sizeof(_PSP->exe_path));
    strcpy(path+n,"ITOR.LOG");
}

#ifdef ITOR_TRACE
static char *hex_bytes(char *p, const unsigned char *src, unsigned n)
{
    const char *hex = "0123456789ABCDEF";
    while (n--) {
        unsigned b = *src++;
        *p++ = hex[b>>4];
        *p++ = hex[b&15];
    }
    return p;
}

static void startup_line(int fd, const unsigned char *handles)
{
    char hex[49];
    unsigned n = _cmdline->len;
    number(fd,"stage=startup len=",n);
    put_text(fd," hex=");
    *hex_bytes(hex,(const unsigned char *)_cmdline->buffer,n>24 ? 24 : n) = 0;
    put_text(fd,hex);
    put_text(fd," handle=");
    *hex_bytes(hex,handles,sizeof(_PSP->handle)) = 0;
    put_text(fd,hex);
    put_text(fd,"\r\n");
}
#endif

/* Never truncate an existing log, even if OPEN failed for another reason. */
static int append_log(const char *path, Diagnostic *d, int rc, long raw)
{
#ifdef ITOR_TRACE
    unsigned char handles[sizeof(_PSP->handle)];
    if (!d) memcpy(handles,_PSP->handle,sizeof(handles));
#endif
    int fd = _dos_open(path,1);
    if (fd < 0) fd = _dos_newfile(path,0);
    if (fd < 0) return 0;
    write_failed = 1;
    if (_dos_seek(fd,0,SEEK_END) >= 0) {
        write_failed = 0;
#ifdef ITOR_TRACE
        if (!d) {
            startup_line(fd,handles);
            return _dos_close(fd) >= 0 && !write_failed;
        }
#endif
        char dir[128] = {0};
        char drive[] = "A:\\";
        drive[0] += _dos_curdrv();
        put_text(fd,"stage=");
        put_text(fd,d->stage);
        if (rc >= 0) number(fd," rc=",rc);
        number(fd," detail=",d->detail);
        number(fd," maxfree=",raw & 0xffffff);
        put_text(fd," cwd=");
        if (_dos_curdir(0,dir)>=0) {
            put_text(fd,drive);
            put_text(fd,dir);
        } else put_text(fd,"?");
        put_text(fd," input=");
        put_text(fd,d->input);
        number(fd," size=",d->size);
        put_text(fd," find_rcd=");
        put_text(fd,!d->checked ? "skipped" : d->r ? "found" : "missing");
        if (d->r) {
            number(fd," act=",d->r->act);
            number(fd," cap=",d->r->bufcap);
        }
        put_text(fd," argv=");
        put_text(fd,d->args);
        put_text(fd,"\r\n");
    }
    return _dos_close(fd) >= 0 && !write_failed;
}

/* No stdio or heap allocation, even when malloc itself failed. */
static int record_log(Diagnostic *d, int rc)
{
    long raw = 0;
    if (d) {
        raw = (long)_dos_malloc(0xffffff);
        if (raw >= 0) _dos_mfree((void *)raw);
    }
    if (!append_log("ITOR.LOG",d,rc,raw) && *_PSP->exe_path) {
        char path[sizeof(_PSP->exe_path)+sizeof("ITOR.LOG")];
        log_path(path);
        append_log(path,d,rc,raw);
    }
    return rc;
}

/* The default elf2x68k layout places the entire stack below _HSTA.
   The RCD buffer belongs to the resident driver, outside this block. */
static void panel(char mode, int quiet, Diagnostic *d)
{
    extern char *_HSTA;
    const char *p = panel_path();
    int shrink = _dos_setblock(_PSP,(uintptr_t)_HSTA-(uintptr_t)_PSP);
    int result = launch("RCP.X",mode);
    int first_error = 0;
    while (result < 0 && *p) {
        if (result != -2 && result != -3 && !first_error)
            first_error = result;
        char path[89];
        const char *end = p + strcspn(p,";,");
        const char *next = *end ? end+1 : end;
        while (p < end && (*p==' ' || *p=='\t')) p++;
        while (end > p && (end[-1]==' ' || end[-1]=='\t')) end--;
        size_t n = end-p;
        int sep = n && !strchr("\\/:",p[n-1]);
        if (n && n+sep+sizeof("RCP.X") <= sizeof(path)) {
            memcpy(path,p,n);
            if (sep) path[n++] = '\\';
            strcpy(path+n,"RCP.X");
            result = launch(path,mode);
            /* Unix run68 uses host separators for _EXEC. */
            if (n && path[n-1]=='\\' && (result == -2 || result == -3)) {
                path[n-1] = '/';
                result = launch(path,mode);
            }
        }
        p = next;
    }
    if (result < 0 && first_error) result = first_error;
    if (result && !quiet) {
        char msg[] = "RCP.X -P failed ";
        msg[7] = mode;
        _dos_write(2,msg,sizeof(msg)-1);
        report_code(result < 0 ? "_EXEC=" : "exit=",result);
        if (shrink < 0) report_code("_SETBLOCK=",shrink);
    }
    if (result) {
        d->stage = "panel";
        d->detail = result;
        record_log(d,1);
    }
    _dos_exit2(result != 0);
}
#else
typedef struct {
    uint8_t *data;
    uint32_t bufcap, totalcount;
} Rcd;
static Rcd *find_rcd(void) { return NULL; }
#endif

#ifdef __m68k__
#define STAGE(name) (diag.stage = (name))
#define FAIL(code) record_log(&diag,(code))
#else
#define STAGE(name) ((void)0)
#define FAIL(code) (code)
#endif

static int publish(Rcd *r, const Song *s, char mode, const char *name,
                   const char **stage)
{
#ifdef __m68k__
    unsigned size = HEADER;
    for (unsigned i=0; i<NTR; i++) size += s->tr[i].used;
    if (size > r->bufcap) {
        *stage = "publish-capacity";
        put_text(2,"RCD buffer too small" CONSOLE_EOL);
        return IO_ERROR;
    }
    int start = mode=='B' || mode=='P';
    int prepare = start || mode=='K';
    if ((r->act && !r->end) || (prepare && !r->init) || (start && !r->begin)) {
        *stage = "publish-routine";
        put_text(2,"Missing RCD playback routine" CONSOLE_EOL);
        return IO_ERROR;
    }
    if (r->act) r->end();
    r->valid = 0;
    uint8_t *dst = r->data;
    memcpy(dst,s->header,HEADER);
    dst += HEADER;
    for (unsigned i=0; i<NTR; i++) {
        memcpy(dst,s->tr[i].bytes,s->tr[i].used);
        dst += s->tr[i].used;
    }
    r->fmt = 1;
    r->totalcount = size;
    if (name) {
        strncpy(r->filename,leaf(name),sizeof(r->filename)-1);
        r->filename[sizeof(r->filename)-1] = 0;
    }
    __asm__ volatile ("" ::: "memory");
    r->valid = 1;
    /* Fileless RCP -P continues playback. KEEP should open stopped. */
    if (prepare) r->init();
    if (start) r->begin();
    return 0;
#else
    (void)stage; (void)r; (void)s; (void)mode; (void)name;
    return IO_ERROR;
#endif
}

int main(int argc, char **argv)
{
#ifdef __m68k__
    Diagnostic diag = {.stage="options", .size=-1};
    char *dst = diag.args;
    for (int i=0; i<argc; i++) {
        size_t n = strlen(argv[i]);
        if (dst-diag.args+n+3 > sizeof(diag.args)) break;
        *dst++ = '[';
        memcpy(dst,argv[i],n);
        dst += n;
        *dst++ = ']';
    }
#ifdef ITOR_TRACE
    /* Close the log before opening the input, even with one handle left. */
    diag.stage = "main";
    record_log(&diag,-1);
    diag.stage = "options";
#endif
#endif
    Options o = {0};
    if (!options(&o,argc,argv)) {
        put_text(2,"Usage: itor [-N] [-T[48..480]] [-C|-B|-P|-K] input [output] | -R" CONSOLE_EOL);
        return FAIL(USAGE);
    }
#ifdef __m68k__
    if (o.input) strncpy(diag.input,o.input,sizeof(diag.input)-1);
#endif
    Rcd *r = NULL;
    if (o.mode && o.mode!='C') {
        STAGE("find_rcd");
        r = find_rcd();
#ifdef __m68k__
        diag.checked = 1;
        diag.r = r;
#endif
        if (!r) {
            put_text(2,"ITOR: RCD missing or incompatible" CONSOLE_EOL);
            return FAIL(NO_RCD);
        }
        STAGE("rcd-buffer");
        if (!r->data || r->bufcap < 14) {
            put_text(2,"ITOR: invalid RCD buffer" CONSOLE_EOL);
            return FAIL(IO_ERROR);
        }
    }
    char *path = NULL;
    uint8_t *buf;
    size_t size;
    if (o.mode=='R') {
        STAGE("rcd-input");
        buf = r->data;
        size = r->totalcount ? r->totalcount : r->bufcap;
#ifdef __m68k__
        diag.size = size;
#endif
        if (size < 14 || size > r->bufcap) {
            put_text(2,"Invalid RCD input size" CONSOLE_EOL);
            return FAIL(IO_ERROR);
        }
    } else {
        path = malloc(strlen(o.input)+5);
        int f = path ? open_input(strcpy(path,o.input),o.mode=='C') : -1;
        long len = -1;
        buf = NULL;
        int memory = !path;
        STAGE(!path ? "path-alloc" : f < 0 ? "open" : "size");
        if (f >= 0 && (len=seek_fd(f,0,SEEK_END)) >= 14 &&
            !seek_fd(f,0,SEEK_SET)) {
            buf = malloc(len);
            memory = !buf;
            STAGE(memory ? "input-alloc" : "read");
        }
#ifdef __m68k__
        if (path && f < 0) diag.detail = f;
        diag.size = len;
        if (path) strncpy(diag.input,path,sizeof(diag.input)-1);
#endif
        if (!buf || read_fd(f,(char *)buf,len) != len) {
            if (memory) put_text(2,"ITOR: no memory for SMF" CONSOLE_EOL);
            else {
                put_text(2,"ITOR: cannot read ");
                put_text(2,path);
                put_text(2,CONSOLE_EOL);
            }
            if (f >= 0) close_fd(f);
            free(buf);
            free(path);
            return FAIL(memory ? CONVERSION : IO_ERROR);
        }
        close_fd(f);
        size = len;
        char *dot = strrchr(leaf(path),'.');
        if (!r && (o.output ? !strcasecmp(path,o.output) :
                   (dot && !strcasecmp(dot,".RCP")))) {
            STAGE("same-file");
            put_text(2,"Input and output must differ" CONSOLE_EOL);
            free(path);
            free(buf);
            return FAIL(IO_ERROR);
        }
        if (!o.output) {
            strcpy(dot ? dot : path+strlen(path),".RCP");
            o.output = path;
        }
    }
    static Song song;
    unsigned div = buf[12]*256u + buf[13];
    unsigned ppq = div && div < o.limit ? div : o.limit;
    int rc = build(&song,buf,size,ppq);
    if (path) free(buf);
    if (rc) {
        STAGE("convert");
#ifdef __m68k__
        diag.detail = rc;
#endif
        put_text(2,rc == SMF_ERR_MEMORY ?
                "ITOR: no conversion memory" : "ITOR: SMF conversion failed");
        number(2," (",rc);
        put_text(2,")" CONSOLE_EOL);
        rc = rc == SMF_ERR_EVENT ? BAD_EVENT :
             rc == SMF_ERR_TRUNCATED ? BAD_FORMAT :
             rc == SMF_ERR_OVERFLOW ? IO_ERROR : CONVERSION;
    } else {
        if (!o.quiet) {
            if (song.warnings) {
                number(2,"Warning: ",song.warnings);
                put_text(2," skipped or adjusted events" CONSOLE_EOL);
            }
            number(1,"RCP: ",ppq);
            number(1," PPQ, ",song.bpm);
            put_text(1," BPM" CONSOLE_EOL);
        }
        if (r) {
            const char *stage = "publish";
            rc = publish(r,&song,o.mode,o.output,&stage);
            STAGE(stage);
        } else {
            STAGE("save");
            rc = save(&song,o.output);
            if (rc) { put_text(2,"Cannot write RCP" CONSOLE_EOL); rc = IO_ERROR; }
        }
    }
    free(path);
    clear_song(&song);
#ifdef __m68k__
    if (!rc && (o.mode=='P' || o.mode=='K')) panel(o.mode,o.quiet,&diag);
#endif
    return rc ? FAIL(rc) : 0;
}

#ifdef __m68k__
/* Keep elf2x68k crt0 (relocation, BSS, stack and sbrk). This DOS-only
   program needs neither newlib descriptors nor a writable environment.
   At most 128 nonempty tokens fit in a 255-byte tail. */
void __attribute__((used,noreturn)) __crt1_startup(void)
{
#ifdef ITOR_TRACE
    record_log(NULL,-1);
#endif
    char exe[sizeof(_PSP->exe_path)+sizeof(_PSP->exe_name)+1];
    char tail[256], *argv[130];
    size_t n = field_copy(exe,_PSP->exe_path,sizeof(_PSP->exe_path));
    field_copy(exe+n,_PSP->exe_name,sizeof(_PSP->exe_name));
    argv[0] = exe;
    int argc = 1;
    copy_tail(tail);
    const char *p = tail;
    char *out = tail;
    while (*p) {
        p += strspn(p," \t");
        if (!*p) break;
        argv[argc++] = out;
        while (*p && *p!=' ' && *p!='\t') {
            if (*p=='"' || *p=='\'') {
                char quote = *p++;
                while (*p && *p!=quote) *out++ = *p++;
                if (*p) p++;
            } else *out++ = *p++;
        }
        /* Skip separators before terminating an unquoted token in place. */
        p += strspn(p," \t");
        *out++ = 0;
    }
    argv[argc] = NULL;
    _dos_exit2(main(argc,argv));
    __builtin_unreachable();
}
#endif
