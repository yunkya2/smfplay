#include "smf.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint8_t *p;
    size_t left;
} reader;

/* Check lengths directly. A pointer on a 64 KiB boundary can compare
   equal to NULL under run68 CMPA.W emulation. */
static int take(reader *r, size_t n, const uint8_t **out)
{
    if (n > r->left)
        return 0;
    *out = r->p;
    r->p += n;
    r->left -= n;
    return 1;
}

static unsigned be16(const uint8_t *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

static int chunk(reader *r, const char *id, reader *body)
{
    const uint8_t *h;
    if (!take(r, 8, &h))
        return SMF_ERR_TRUNCATED;
    if (memcmp(h, id, 4))
        return SMF_ERR_FORMAT;
    body->left = ((uint32_t)be16(h + 4) << 16) | be16(h + 6);
    return take(r, body->left, &body->p) ? SMF_OK : SMF_ERR_TRUNCATED;
}

static int long_vlq(reader *r, uint32_t *value)
{
    int i;
    *value = 0;
    for (i = 0; i < 4; ++i) {
        const uint8_t *b;
        if (!take(r, 1, &b))
            return SMF_ERR_TRUNCATED;
        *value = (*value << 7) | (*b & 127);
        if (!(*b & 128))
            return SMF_OK;
    }
    return SMF_ERR_VLQ;
}

static inline int vlq(reader *r, uint32_t *value)
{
    if (r->left && *r->p < 128) {
        *value = *r->p++;
        --r->left;
        return SMF_OK;
    }
    return long_vlq(r, value);
}

typedef struct {
    reader r;
    uint64_t tick;
    uint8_t running;
} track;

/* Equal ticks follow track order. Only the root advances or disappears. */
static int earlier(const track *a, const track *b)
{
    return a->tick == b->tick ? a < b : a->tick < b->tick;
}

static void sift(track **heap, unsigned n, unsigned i)
{
    track *t = heap[i];
    unsigned child;
    while ((child = 2*i + 1) < n) {
        if (child + 1 < n && earlier(heap[child+1], heap[child]))
            ++child;
        if (!earlier(heap[child], t))
            break;
        heap[i] = heap[child];
        i = child;
    }
    heap[i] = t;
}

typedef struct {
    uint32_t delta, numerator, whole, fraction;
} cached_step;

typedef struct {
    uint64_t us;
    uint32_t numerator, denominator, remainder, limit;
    cached_step cache[32];
} timing;

static void set_rate(timing *c, uint32_t numerator)
{
    c->numerator = numerator;
    c->limit = (UINT32_MAX - (c->denominator - 1)) / numerator;
}

/* Cache the exact quotient and residue before adding the carried fraction.
   The denominator stays constant even across tempo changes. */
static int advance(timing *c, uint32_t delta)
{
    uint64_t step;
    if (delta <= c->limit) {
        cached_step *p = &c->cache[(delta ^ (delta >> 5)) & 31];
        uint32_t whole;
        if (p->delta != delta || p->numerator != c->numerator) {
            uint32_t scaled = delta * c->numerator;
            uint32_t q = scaled / c->denominator;
#if defined(__m68k__) && defined(__GNUC__)
            /* Avoid a second software division for the remainder. */
            __asm__ ("" : "+d" (q));
#endif
            p->delta = delta;
            p->numerator = c->numerator;
            p->whole = q;
            p->fraction = scaled - q * c->denominator;
        }
        whole = p->whole;
        c->remainder += p->fraction;
        if (c->remainder >= c->denominator) {
            c->remainder -= c->denominator;
            ++whole;
        }
        step = whole;
    } else {
        uint64_t scaled = (uint64_t)delta * c->numerator + c->remainder;
        step = scaled / c->denominator;
        c->remainder = scaled % c->denominator;
    }
    if (step > UINT64_MAX - c->us)
        return SMF_ERR_OVERFLOW;
    c->us += step;
    return SMF_OK;
}

typedef struct {
    smf_visitor visit;
    void *context;
    smf_map *map;
    size_t map_capacity;
    smf_event *out;
    size_t used, capacity, extra;
    const uint8_t *title;
    size_t title_len;
} sequence;

static int record_change(sequence *s, uint64_t us, uint32_t tempo,
                         unsigned beats, unsigned power)
{
    smf_map *m = s->map;
    smf_change state = {0,120,4,2};
    uint32_t ms = us / 1000;
    if (m->count)
        state = m->items[m->count - 1];
    if (tempo)
        state.bpm = (60000000UL + tempo / 2) / tempo;
    else {
        state.beats = beats;
        state.power = power;
    }
    if (!m->count || state.ms != ms) {
        if (m->count == s->map_capacity) {
            size_t cap = m->count ? m->count * 2 : 16;
            smf_change *p;
            if (cap > SIZE_MAX / sizeof(*p))
                return SMF_ERR_OVERFLOW;
            p = realloc(m->items, cap * sizeof(*p));
            if (!p)
                return SMF_ERR_MEMORY;
            m->items = p;
            s->map_capacity = cap;
        }
        ++m->count;
    }
    state.ms = ms;
    m->items[m->count - 1] = state;
    return SMF_OK;
}

static int grow(sequence *s)
{
    size_t cap = s->capacity ? s->capacity * 2 : 64;
    smf_event *p;
    if (cap > SIZE_MAX / sizeof(*p))
        return SMF_ERR_OVERFLOW;
    p = realloc(s->out, cap * sizeof(*p));
    if (!p)
        return SMF_ERR_MEMORY;
    s->out = p;
    s->capacity = cap;
    return SMF_OK;
}

/* Keep input pointers until reallocations finish. Their order is the old
   input ordinal, including for distinct ticks in the same microsecond. */
static int parse_tracks(track **heap, unsigned n, sequence *s, smf_info *info)
{
    timing c = {0};
    unsigned div = info->division;
    uint64_t tick = 0;
    int multi = n > 1;
    if (!div)
        return SMF_ERR_DIVISION;
    if (div & 0x8000) {
        unsigned fps = 256 - (div >> 8);
        if (!(div & 255) || (fps != 24 && fps != 25 && fps != 29 && fps != 30))
            return SMF_ERR_DIVISION;
        c.denominator = (fps == 29 ? 30000UL : fps) * (div & 255);
        set_rate(&c, fps == 29 ? 1001000000UL : 1000000UL);
    } else {
        c.denominator = div;
        set_rate(&c, 500000);
    }
    while (n) {
        track *t = heap[0];
        reader *r = &t->r;
        uint32_t delta, len;
        uint8_t status;
        const uint8_t *data;
        smf_event *e;
        int rc;
        if (multi) {
            /* Every meta event participates, so gaps fit a VLQ. */
            delta = (uint32_t)(t->tick - tick);
            tick = t->tick;
        } else {
            rc = vlq(r, &delta);
            if (rc)
                return rc;
        }
        if (s->visit) {
            if (!multi)
                tick += delta;
            if (tick > UINT32_MAX)
                return SMF_ERR_OVERFLOW;
        } else if (delta && (rc = advance(&c, delta)))
            return rc;
        if (!r->left)
            return SMF_ERR_TRUNCATED;
        status = t->running;
        if (*r->p & 128) {
            status = *r->p++;
            --r->left;
        }
        if (!status)
            return SMF_ERR_EVENT;
        if (status < 0xf0) {
            t->running = status;
            len = (status & 0xe0) == 0xc0 ? 1 : 2;
            if (!take(r, len, &data))
                return SMF_ERR_TRUNCATED;
            if (data[0] >= 128 || (len == 2 && data[1] >= 128))
                return SMF_ERR_EVENT;
        } else {
            uint8_t meta = 0;
            t->running = 0;
            if (status == 0xff) {
                const uint8_t *type;
                if (!take(r, 1, &type))
                    return SMF_ERR_TRUNCATED;
                meta = *type;
            } else if (status != 0xf0 && status != 0xf7) {
                return SMF_ERR_EVENT;
            }
            rc = vlq(r, &len);
            if (rc)
                return rc;
            if (!take(r, len, &data))
                return SMF_ERR_TRUNCATED;
            if (s->visit && status == 0xff &&
                (rc = s->visit(s->context, tick, status, meta, data, len)))
                return rc;
            if (status == 0xff) {
                if (meta == 0x2f) {
                    if (len || r->left)
                        return SMF_ERR_EVENT;
                    if (--n) {
                        heap[0] = heap[n];
                        sift(heap, n, 0);
                    }
                    continue;
                }
                if (meta == 0x51) {
                    if (len != 3 || !(data[0] | data[1] | data[2]))
                        return SMF_ERR_EVENT;
                    uint32_t tempo = ((uint32_t)data[0] << 16) | be16(data+1);
                    if (!(div & 0x8000))
                        set_rate(&c, tempo);
                    if (s->map && (rc = record_change(s, c.us, tempo, 0, 0)))
                        return rc;
                } else if (s->map && meta == 0x58 && len == 4 &&
                           data[0] && data[1] < 32) {
                    rc = record_change(s, c.us, 0, data[0], data[1]);
                    if (rc)
                        return rc;
                }
                if (meta == 3 && (!s->title || data < s->title)) {
                    s->title = data;
                    s->title_len = len;
                }
                goto next;
            }
            s->extra += len + (status == 0xf0); /* bounded by input size */
        }
        if (s->visit) {
            rc = s->visit(s->context, tick, status, 0, data, len);
            if (rc)
                return rc;
            goto next;
        }
        if (s->used == s->capacity && (rc = grow(s)))
            return rc;
        e = s->out + s->used++;
        if (multi) {
            while (e > s->out && e[-1].time_us == c.us && e[-1].data > data) {
                *e = e[-1];
                --e;
            }
        }
        e->time_us = c.us;
        e->data = data;
        e->len = len;
        e->inline_data[0] = status;
next:
        if (multi) {
            rc = vlq(r, &delta);
            if (rc)
                return rc;
            if (delta) {
                t->tick += delta;
                if (n > 1)
                    sift(heap, n, 0);
            }
        }
    }
    info->duration_us = c.us;
    if (s->title) {
        if (s->title_len >= sizeof(info->title))
            s->title_len = sizeof(info->title)-1;
        memcpy(info->title, s->title, s->title_len);
    }
    return SMF_OK;
}

static int finish(sequence *s)
{
    smf_event *e;
    uint8_t *tail;
    size_t i;
    if (!s->used)
        return SMF_OK;
    if (s->used > (SIZE_MAX - s->extra) / sizeof(*e))
        return SMF_ERR_OVERFLOW;
    if (s->extra > (s->capacity - s->used) * sizeof(*e)) {
        e = realloc(s->out, s->used * sizeof(*e) + s->extra);
        if (!e)
            return SMF_ERR_MEMORY;
        s->out = e;
    }
    tail = (uint8_t *)(s->out + s->used);
    for (i = 0, e = s->out; i < s->used; ++i, ++e) {
        uint8_t status = e->inline_data[0];
        if (status < 0xf0) {
            e->inline_data[1] = e->data[0];
            if (e->len == 2)
                e->inline_data[2] = e->data[1];
            e->data = e->inline_data;
        } else {
            const uint8_t *src = e->data;
            e->data = tail;
            if (status == 0xf0)
                *tail++ = status;
            memcpy(tail, src, e->len);
            tail += e->len;
        }
        e->len += status != 0xf7;
    }
    return SMF_OK;
}

int smf_parse(const uint8_t *buf, size_t size, smf_event **events,
              size_t *count, smf_info *info)
{
    return smf_parse_map(buf, size, events, count, info, NULL);
}

static int parse(const uint8_t *buf, size_t size, smf_event **events,
                 size_t *count, smf_info *info, smf_map *map,
                 smf_visitor visit, void *context)
{
    reader file = {buf, size}, h;
    sequence s = {0};
    int i, rc;
    s.visit = visit;
    s.context = context;
    s.map = map;
    if (map)
        *map = (smf_map){0};
    if (events)
        *events = NULL;
    if (count)
        *count = 0;
    if (!events || !count || !info)
        return SMF_ERR_ARGUMENT;
    memset(info, 0, sizeof(*info));
    if (!buf)
        return SMF_ERR_ARGUMENT;
    rc = chunk(&file, "MThd", &h);
    if (rc)
        return rc;
    if (h.left < 6)
        return SMF_ERR_FORMAT;
    info->format = be16(h.p);
    info->ntracks = be16(h.p + 2);
    info->division = be16(h.p + 4);
    if (visit && (info->division & 0x8000))
        return SMF_ERR_DIVISION;
    if (info->format > 1 || !info->ntracks ||
        (!info->format && info->ntracks != 1))
        return SMF_ERR_FORMAT;
    {
        track one, *first = &one, *tracks = &one, **heap = &first;
        if (info->ntracks > 1) {
            tracks = malloc(info->ntracks * sizeof(*tracks));
            heap = malloc(info->ntracks * sizeof(*heap));
            if (!tracks || !heap)
                rc = SMF_ERR_MEMORY;
        }
        for (i = 0; !rc && i < info->ntracks; ++i) {
            uint32_t delta = 0;
            heap[i] = tracks + i;
            tracks[i].running = 0;
            rc = chunk(&file, "MTrk", &tracks[i].r);
            if (!rc && info->ntracks > 1)
                rc = vlq(&tracks[i].r, &delta);
            tracks[i].tick = delta;
        }
        if (!rc) {
            for (i = info->ntracks / 2; i; --i)
                sift(heap, info->ntracks, i-1);
            if (!visit && size >= 768) {
                size_t cap = 256;
                while (cap < 2048 && cap < size / 4)
                    cap *= 2;
                s.out = malloc(cap * sizeof(*s.out));
                if (s.out)
                    s.capacity = cap;
            }
            rc = parse_tracks(heap, info->ntracks, &s, info);
        }
        if (info->ntracks > 1) {
            free(heap);
            free(tracks);
        }
    }
    if (!rc)
        rc = finish(&s);
    if (rc && map) {
        free(map->items);
        *map = (smf_map){0};
    }
    if (rc || !s.used)
        free(s.out);
    else {
        *events = s.out;
        *count = s.used;
    }
    return rc;
}

int smf_parse_map(const uint8_t *buf, size_t size, smf_event **events,
                  size_t *count, smf_info *info, smf_map *map)
{
    return parse(buf, size, events, count, info, map, NULL, NULL);
}

int smf_visit(const uint8_t *buf, size_t size, smf_info *info,
              smf_visitor visit, void *context)
{
    smf_event *events;
    size_t count;
    if (!visit)
        return SMF_ERR_ARGUMENT;
    return parse(buf, size, &events, &count, info, NULL, visit, context);
}

void smf_free(smf_event *events)
{
    free(events);
}
