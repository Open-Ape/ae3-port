#ifndef NGP_TITLE_MENU_H
#define NGP_TITLE_MENU_H
#include "ae3_mod.h"

/* Only true while Title is accepting a new name, never on a load or preview. */
AE3_C int naming_plus(void);
u32 new_story_number(void);
int title_survival(const void *table, const char *key);
void title_with_backdrop(void *title, void *task, void (*next)(void *, void *));
AE3_C void clear_slot_label(void);

#endif
