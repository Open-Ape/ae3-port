#include "harbor.h"
#define AT(n,a,b,c) {.name=n,.x=a,.y=b,.z=c,.width=1,.height=1,.depth=1}
#define SEARCH(n,x0,x1) {.name="ngp_range" #n,.shape=1,.x=((x0)+(x1))*.5f,.y=13.21f,.z=-41,.width=(x1)-(x0),.height=85.84f,.depth=1017}
#define COIN(n,a,b,c) {.name="item_ngp_" #n,.x=a,.y=b,.z=c,.width=1,.height=1,.depth=1,.lines={"chip1"}}
const struct Point harbor_points[]={
    {.name="ape_ara_13",.x=-546,.y=57,.z=-81}, /* 82 on the disc, 25 above the deck: he sank down beside a hero who came back to life there */
    {.name="ape_ara_14",.x=-627,.y=96.65f,.z=-251},
    {.name="player_clear",.x=221,.y=-2,.z=-69},
    {.name="ngp_revive_deck",.x=-560,.y=57,.z=-60},
    {.name="ngp_quay",.x=206,.y=0,.z=-64,.rotation={0,.707107f,0,.707107f}},
    {.name="ngp_quay_checkpoint",.shape=1,.x=248,.y=9,.z=-64,.width=240,.height=40,.depth=540},
    {.name="ngp_rail_checkpoint",.shape=1,.x=-444,.y=66,.z=140,.width=35,.height=93,.depth=40},
    {.name="ngp_deck_checkpoint",.shape=1,.x=-585,.y=80,.z=-126,.width=265,.height=108,.depth=560},
    /* The boat's inner floor lies six units above its origin. */
    AT("ngp_rail",-465,99,136),
    AT("ngp_boat",-430,-15,100),
    AT("ngp_q1",134,-22,20), AT("ngp_q2",134,-22,150), AT("ngp_q3",140,-22,-64),
    AT("ngp_s1",36,-14,-76), AT("ngp_s2",-67,-14,-66), AT("ngp_s3",-114,-21,-43),
    AT("ngp_s4",-216,-14,-13), AT("ngp_s5",-271,-21,-6), AT("ngp_s6",-327,-14,0),
    AT("ngp_s7",-403,-14,50),
    SEARCH(1,238,394), SEARCH(2,87,238), SEARCH(3,-64,87),
    SEARCH(4,-208,-64), SEARCH(5,-430,-208),
    COIN(1,140,-4,-64), COIN(2,92,-4,-60), COIN(3,36,-4,-76),
    COIN(4,-20,-13,-90), COIN(5,-67,-4,-66), COIN(6,-114,-4,-43),
    COIN(7,-161,-4,-19), COIN(8,-216,-4,-13), COIN(9,-271,-4,-6),
    COIN(10,-327,-4,0), COIN(11,-382,-13,6), COIN(12,-403,-4,50),
    COIN(13,-430,-9,100),
    {0}
};
#define STILL(n,k) "new_ent('RangeSwitch',{name='" n "',tag_name='" n "',model_name='a_ara_d_" k "',class_name='none'})\n"
const char dry_route[] =
    STILL("ngp_rail","kibako") STILL("ngp_boat","kobune")
    STILL("ngp_q1","kibako") STILL("ngp_q2","kibako") STILL("ngp_q3","kibako")
    STILL("ngp_s1","fukuro") STILL("ngp_s2","fukuro") STILL("ngp_s3","kibako")
    STILL("ngp_s4","fukuro") STILL("ngp_s5","kibako") STILL("ngp_s6","fukuro")
    STILL("ngp_s7","fukuro");
