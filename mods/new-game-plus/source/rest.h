#ifndef NGP_REST_H
#define NGP_REST_H

#include "ground.h"

void rest_fights_begin(const char *area);
void rest_area_lines(const char *area, struct AreaLines *lines);

static inline int rest_enabled(const char *setting)
{
    /* Keep record races unchanged. Free Play keeps the selected additions. */
    return ae3_setting(setting) && our_story() && func_00236634() != 3;
}

static inline int fights_enabled(void) { return rest_enabled("fights"); }

#endif
