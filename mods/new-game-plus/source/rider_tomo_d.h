#ifndef NGP_RIDER_TOMO_D_H
#define NGP_RIDER_TOMO_D_H
/* #555 rides on block 6 and shows the beat without a word. */
#define RIDER_X 80
#define RIDER_Y 1
#define RIDER_Z 320
#define RIDER_LINES "new_ent('Monkey',{name='ape_tom_15',tag_name='ape_tom_15'})\n"
extern const struct Guest rider[];
struct Ape;
void rider_face(struct Ape *);
int rider_interrupted(struct Ape *);
int rider_ready(void);
#endif
