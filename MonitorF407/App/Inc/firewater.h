#ifndef FIREWATER_H
#define FIREWATER_H
#include "app_types.h"
#define FRAME_CAP 112u
unsigned firewater_encode(char out[FRAME_CAP], const PulseSnapshot *p, const EnvSnapshot *e, uint16_t seq);
bool parse_time(const char *line, uint8_t hms[3]);
#endif
