#ifndef PANEL_H
#define PANEL_H
#include "smf.h"
#include <stddef.h>
#include <stdint.h>

void panel_open(const char *path, const char *title, unsigned long duration_ms,
                unsigned long bytes, unsigned tracks, const smf_map *map);
void panel_event(const uint8_t *data, size_t len);
void panel_restart(int module_reset);
void panel_update(unsigned long elapsed_ms);
void panel_finish(unsigned long elapsed_ms);
#endif
