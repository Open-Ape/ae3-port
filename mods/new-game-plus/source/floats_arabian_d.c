#include "harbor.h"

/* These are the thirteen skipped platforms with the makers' paths and
 * spring. Each path has one single point: they sway, they do not travel.
 * The filter removes their still twins. The makers' script asks for row
 * three of the table of springs. The American disc has other numbers
 * there, a floor without width that sinks for ever below the hero. Row two
 * is the same on all discs, and three numbers make it their row three. */
#define FLOAT(name,kind) "new_ent('Platform',{name='" name "_ara_d',model_name='a_ara_d_" kind \
    "',path_name='" name "_ara_d_path',init_pos=0,trip_behavior='RoundTrip'," \
    "plugin_name='FloatFlorePlugin',exdb_name_opt='TEST_SPLING2'})\n"
const char moving_floors[] =
    FLOAT("kobune1","kobune") FLOAT("kobune2","kobune") FLOAT("kobune3","kobune")
    FLOAT("kobune4","kobune") FLOAT("kobune5","kobune")
    FLOAT("kibako1","kibako") FLOAT("kibako2","kibako") FLOAT("kibako3","kibako")
    FLOAT("kibako4","kibako") FLOAT("kibako5","kibako")
    FLOAT("fukuro1","fukuro") FLOAT("fukuro2","fukuro") FLOAT("fukuro3","fukuro");

/* The game lets a new spring settle before it has set its pull (+0xb0).
 * What lay in this memory became its rest: some floors began tilted, some
 * a world away. No area of any disc but this one has such floors. */
AE3_WRAP(void,func_005F262C,(u8 *self,s32 owner,const void *row)) /* FloatFlorePlugin_construct */
{
    f32 *v=(f32 *)(self+0xa0); /* load, stiffness, damping, mass, pull */
    v[4]=0;
    AE3_NEXT(func_005F262C)(self,owner,row);
    if (same(func_00207F78(),"arabian_d")) v[0]=v[1]=v[2]=3;
}

/* The floor of the makers' boats lies two and a half units below the
 * waterline, and the game takes every steep side down there for the shore:
 * water burst out of the dry planks, and he hopped with the net in his
 * hand. Who has a boat right below him is not in the water. */
AE3_WRAP(s32,func_00339BF0,(u8 *body,f32 margin)) /* PlayerBody_shouldSwim */
{
    static const f32 boats[][4]={ /* the middle, and where the bow points */
        {-20,-90,-.5f,-.866f},{-135,99,-.342f,.94f},{-158,-154,-.451f,.892f},
        {-382,6,.148f,.989f},{-450,-352,.533f,-.824f}
    };
    const f32 *ground=(const f32 *)(body+0x300), *water=(const f32 *)(body+0x344);
    if (ground[1]>*water-6 && enabled(&harbour) && same(func_00207F78(),"arabian_d"))
        for (int i=0;i<(int)COUNT(boats);++i) {
            f32 x=ground[0]-boats[i][0],z=ground[2]-boats[i][1];
            f32 along=x*boats[i][2]+z*boats[i][3],across=x*boats[i][3]-z*boats[i][2];
            if (along>-47 && along<47 && across>-18 && across<18) return 0;
        }
    return AE3_NEXT(func_00339BF0)(body,margin);
}
