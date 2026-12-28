#include "smf.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint8_t *p;
    size_t left;
} reader;

static const uint8_t *take(reader *r, size_t n)
{
    const uint8_t *p = r->p;
    if (n > r->left)
        return NULL;
    r->p += n;
    r->left -= n;
    return p;
}

static unsigned be16(const uint8_t *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

static int chunk(reader *r, const char *id, reader *body)
{
    const uint8_t *h = take(r, 8);
    if (!h)
        return SMF_ERR_TRUNCATED;
    if (memcmp(h, id, 4))
        return SMF_ERR_FORMAT;
    body->left = ((uint32_t)be16(h + 4) << 16) | be16(h + 6);
    body->p = take(r, body->left);
    return body->p ? SMF_OK : SMF_ERR_TRUNCATED;
}

static int vlq(reader *r, uint32_t *value)
{
    int i;
    *value = 0;
    for (i = 0; i < 4; ++i) {
        const uint8_t *b = take(r, 1);
        if (!b)
            return SMF_ERR_TRUNCATED;
        *value = (*value << 7) | (*b & 127);
        if (!(*b & 128))
            return SMF_OK;
    }
    return SMF_ERR_VLQ;
}

/* Retain meta events as timing points so each merged delta fits one VLQ. */
typedef struct {
    uint64_t time;
    size_t order;
    const uint8_t *payload;
    uint32_t len;
    uint8_t status, meta;
} item;

typedef struct {
    item *items;
    size_t used, capacity, messages, extra;
    int named;
} sequence;

static int append(sequence *s, item *e)
{
    if (s->used == s->capacity) {
        size_t cap = s->capacity ? s->capacity * 2 : 64;
        item *p;
        if (cap <= s->capacity || cap > SIZE_MAX / sizeof(*p))
            return SMF_ERR_OVERFLOW;
        p = realloc(s->items, cap * sizeof(*p));
        if (!p)
            return SMF_ERR_MEMORY;
        s->items = p;
        s->capacity = cap;
    }
    e->order = s->used;
    s->items[s->used++] = *e;
    if (e->status != 0xff) {
        ++s->messages;
        if (e->status >= 0xf0) {
            size_t bytes = e->len + (e->status == 0xf0);
            if (bytes > SIZE_MAX - s->extra)
                return SMF_ERR_OVERFLOW;
            s->extra += bytes;
        }
    }
    return SMF_OK;
}

static int parse_track(reader r, sequence *s, smf_info *info)
{
    uint64_t tick = 0;
    uint8_t running = 0;
    while (r.left) {
        item e = {0};
        uint32_t delta;
        int rc = vlq(&r, &delta);
        if (rc)
            return rc;
        tick += delta; /* Track byte length is at most UINT32_MAX. */
        e.time = tick;
        if (!r.left)
            return SMF_ERR_TRUNCATED;
        e.status = (*r.p & 128) ? *take(&r, 1) : running;
        if (!e.status)
            return SMF_ERR_EVENT;
        if (e.status < 0xf0) {
            running = e.status;
            e.len = (running & 0xe0) == 0xc0 ? 1 : 2;
            e.payload = take(&r, e.len);
            if (!e.payload)
                return SMF_ERR_TRUNCATED;
            if (e.payload[0] >= 128 || (e.len == 2 && e.payload[1] >= 128))
                return SMF_ERR_EVENT;
        } else {
            running = 0;
            if (e.status == 0xff) {
                const uint8_t *type = take(&r, 1);
                if (!type)
                    return SMF_ERR_TRUNCATED;
                e.meta = *type;
            } else if (e.status != 0xf0 && e.status != 0xf7) {
                return SMF_ERR_EVENT;
            }
            rc = vlq(&r, &e.len);
            if (rc)
                return rc;
            e.payload = take(&r, e.len);
            if (!e.payload)
                return SMF_ERR_TRUNCATED;
            if (e.meta == 0x51 &&
                (e.len != 3 || !(e.payload[0] | e.payload[1] | e.payload[2])))
                return SMF_ERR_EVENT;
            if (e.meta == 3 && !s->named) {
                size_t n = e.len;
                if (n >= sizeof(info->title))
                    n = sizeof(info->title) - 1;
                memcpy(info->title, e.payload, n);
                s->named = 1;
            }
        }
        rc = append(s, &e);
        if (rc)
            return rc;
        if (e.meta == 0x2f)
            return (e.len || r.left) ? SMF_ERR_EVENT : SMF_OK;
    }
    return SMF_ERR_TRUNCATED;
}

static int compare(const void *a, const void *b)
{
    const item *x = a, *y = b;
    if (x->time != y->time)
        return x->time < y->time ? -1 : 1;
    return (x->order > y->order) - (x->order < y->order);
}

static int convert_times(sequence *s, smf_info *info)
{
    unsigned div = info->division;
    uint32_t numerator = 500000, denominator = div;
    uint64_t tick = 0, us = 0;
    uint32_t remainder = 0, limit;
    size_t i;
    int reorder = 0;

    if (!div)
        return SMF_ERR_DIVISION;
    if (div & 0x8000) {
        unsigned fps = 256 - (div >> 8);
        if (!(div & 255) || (fps != 24 && fps != 25 && fps != 29 && fps != 30))
            return SMF_ERR_DIVISION;
        numerator = fps == 29 ? 1001000000UL : 1000000UL;
        denominator = (fps == 29 ? 30000UL : fps) * (div & 255);
    }
    /* Each track is already ordered by (tick, input order). */
    if (info->ntracks > 1)
        qsort(s->items, s->used, sizeof(item), compare);

    /* Reserve room for the largest possible carried fraction. */
    limit = (UINT32_MAX - (denominator - 1)) / numerator;
    for (i = 0; i < s->used; ++i) {
        item *e = &s->items[i];
        if (e->time != tick) {
            /* Meta events are retained, so no gap exceeds a single VLQ. */
            uint32_t delta = (uint32_t)(e->time - tick);
            uint64_t step;
            if (delta <= limit) {
                uint32_t scaled = delta * numerator + remainder;
                step = scaled / denominator;
                remainder = scaled % denominator;
            } else {
                uint64_t scaled = (uint64_t)delta * numerator + remainder;
                step = scaled / denominator;
                remainder = scaled % denominator;
            }
            if (step > UINT64_MAX - us)
                return SMF_ERR_OVERFLOW;
            us += step;
            tick = e->time;
            /* Equal ticks are already ordered. Only a new tick can
               introduce an inversion within one microsecond. */
            if (i && !step && e->order < s->items[i - 1].order)
                reorder = 1;
        }
        e->time = us;
        if (!(div & 0x8000) && e->meta == 0x51) {
            numerator = ((uint32_t)e->payload[0] << 16) | be16(e->payload + 1);
            limit = (UINT32_MAX - (denominator - 1)) / numerator;
        }
    }
    info->duration_us = us;
    /* Distinct ticks can round down to the same microsecond. */
    if (reorder)
        qsort(s->items, s->used, sizeof(item), compare);
    return SMF_OK;
}

static int emit(const sequence *s, smf_event **events)
{
    smf_event *out;
    uint8_t *tail;
    size_t i;
    if (!s->messages)
        return SMF_OK;
    if (s->messages > (SIZE_MAX - s->extra) / sizeof(*out))
        return SMF_ERR_OVERFLOW;
    out = calloc(1, s->messages * sizeof(*out) + s->extra);
    if (!out)
        return SMF_ERR_MEMORY;
    *events = out;
    tail = (uint8_t *)(out + s->messages);
    for (i = 0; i < s->used; ++i) {
        const item *e = &s->items[i];
        if (e->status == 0xff)
            continue;
        out->time_us = e->time;
        out->len = e->len + (e->status != 0xf7);
        if (e->status < 0xf0) {
            out->data = out->inline_data;
            out->inline_data[0] = e->status;
            out->inline_data[1] = e->payload[0];
            if (e->len == 2)
                out->inline_data[2] = e->payload[1];
        } else {
            out->data = tail;
            if (e->status == 0xf0)
                *tail++ = 0xf0;
            memcpy(tail, e->payload, e->len);
            tail += e->len;
        }
        ++out;
    }
    return SMF_OK;
}

int smf_parse(const uint8_t *buf, size_t size, smf_event **events,
              size_t *count, smf_info *info)
{
    reader file = {buf, size}, h, track;
    sequence s = {0};
    int i, rc;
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
    if (info->format > 1 || !info->ntracks ||
        (!info->format && info->ntracks != 1))
        return SMF_ERR_FORMAT;
    for (i = 0; i < info->ntracks; ++i) {
        rc = chunk(&file, "MTrk", &track);
        if (!rc)
            rc = parse_track(track, &s, info);
        if (rc)
            break;
    }
    if (!rc)
        rc = convert_times(&s, info);
    if (!rc)
        rc = emit(&s, events);
    if (!rc)
        *count = s.messages;
    free(s.items);
    return rc;
}

void smf_free(smf_event *events)
{
    free(events);
}
