#ifndef SMF_H
#define SMF_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t time_us;
    const uint8_t *data;
    uint32_t len;
    uint8_t inline_data[3];
} smf_event;

typedef struct {
    int format;
    int ntracks;
    int division; /* Raw unsigned SMF division word, including SMPTE flag. */
    uint64_t duration_us; /* Through the latest End of Track. */
    char title[64];
} smf_info;

enum smf_error {
    SMF_OK = 0,
    SMF_ERR_ARGUMENT = -1,
    SMF_ERR_TRUNCATED = -2,
    SMF_ERR_FORMAT = -3,
    SMF_ERR_DIVISION = -4,
    SMF_ERR_EVENT = -5,
    SMF_ERR_VLQ = -6,
    SMF_ERR_MEMORY = -7,
    SMF_ERR_OVERFLOW = -8
};

/* All arguments required. Input may be released immediately after parsing.
 * On success, data pointers refer into the returned allocation (including
 * inline_data). Keep the array in place until smf_free. Empty output is NULL.
 * On parse failure events/count are cleared. */
int smf_parse(const uint8_t *buf, size_t size, smf_event **events,
              size_t *count, smf_info *info);
typedef struct {
    uint32_t ms, bpm;
    uint8_t beats, power; /* denominator = 2^power */
} smf_change;

typedef struct {
    smf_change *items;
    size_t count;
} smf_map;

/* Optional display timeline. Caller frees map->items on success. */
int smf_parse_map(const uint8_t *buf, size_t size, smf_event **events,
                  size_t *count, smf_info *info, smf_map *map);
void smf_free(smf_event *events);

/* Merged PPQ stream, including meta events (status FF). Data excludes
 * status, meta type and length. Nonzero callback result aborts parsing. */
typedef int (*smf_visitor)(void *, uint32_t tick, unsigned status,
                           unsigned meta, const uint8_t *data, uint32_t len);
int smf_visit(const uint8_t *buf, size_t size, smf_info *info,
              smf_visitor visit, void *context);

#endif
