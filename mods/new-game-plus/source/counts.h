#ifndef NGP_COUNTS_H
#define NGP_COUNTS_H
#include "ground.h"
void counts_begin(void);
void counts_named(int number);
int counts_cleared(int cleared);
int passage_guest(const struct Place *p);
#endif
