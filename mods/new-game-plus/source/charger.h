#ifndef NGP_CHARGER_H
#define NGP_CHARGER_H
#include "ground.h"

extern const struct Place energy, energy_hong, energy_toy;
int charger_ready(void);
int charger_present(void);
#endif
