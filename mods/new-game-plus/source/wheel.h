#ifndef NGP_WHEEL_H
#define NGP_WHEEL_H
#include "ground.h"
extern const struct Place wheel;
void wheel_begin(void);              /* of a visit to a stage */
int wheel_ready(void);
int wheel_motions(void);
int wheel_present(void);
int wheel_owned(void);
#endif
