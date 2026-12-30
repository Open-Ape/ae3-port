#ifndef NGP_CARRY_H
#define NGP_CARRY_H

#include "ae3_mod.h"

/* Ground owns the moments, stage snapshots and saved variables. */
AE3_C int our_story(void);
AE3_C void carry_start(void);
AE3_C void carry_loaded(s32 slot);
AE3_C void carry_saved(s32 slot);
AE3_C void carry_before_stage(s32 mode);
AE3_C void carry_after_stage(void);
AE3_C void carry_end_stage(void);
AE3_C int carry_skip_write(const void *table);
AE3_C void brought_monkey(void);
AE3_C int has_brought_monkey(void);

/* The original and the extra checks must both see only ordinary monkeys at the gate. */
struct StageStart {
    u8 other[0x30];
    s32 mode;
};
AE3_C void carry_stage_start(struct StageStart *scene, void (*next)(struct StageStart *));
AE3_C void carry_choose(void (*next)(void));
AE3_C void carry_row(void *row, f32 opacity, void (*next)(void *, f32));
AE3_C void carry_clear_mark(void *mark, void (*next)(void *));

#endif
