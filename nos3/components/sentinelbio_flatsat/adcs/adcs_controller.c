#include "adcs.h"
#include <math.h>

/* Replace this function to swap the pointing law. Return body torque in N m. */
AdcsVec adcs_pointing_pd(AdcsVec axis, AdcsVec target, AdcsVec rate, const AdcsConfig *c)
{
    AdcsVec error=adcs_cross(axis,target);
    double sine=adcs_norm(error), cosine=adcs_dot(axis,target);
    if(sine>1e-9) error=adcs_scale(error,atan2(sine,cosine)/sine);
    else if(cosine<0) {
        error=adcs_cross(axis,fabs(axis.x)<0.8?(AdcsVec){1,0,0}:(AdcsVec){0,1,0});
        adcs_unit(&error);
        error=adcs_scale(error,acos(-1.0));
    }
    return adcs_add(adcs_scale(error,c->kp),adcs_scale(rate,-c->kd));
}

const char *adcs_mode_name(unsigned mode)
{
    static const char *const names[]={"INVALID","SAFE","DETUMBLE","SUN","NADIR"};
    return mode<=ADCS_NADIR?names[mode]:names[0];
}

void adcs_set_mode(AdcsState *state, unsigned mode)
{
    if(state->mode==mode) return;
    *state=(AdcsState){.mode=mode,.filter.q={1,0,0,0}};
}

void adcs_step(AdcsState *f, const AdcsSample *s, const AdcsConfig *c, double dt)
{
    f->dipole=(AdcsVec){0};
    f->rate=(s->valid&ADCS_GYRO)?s->gyro:(AdcsVec){0};
    f->estimate_valid=false;
    if(f->mode==ADCS_SAFE) return;
    if(!isfinite(dt) || dt<0.5 || dt>1.5) {
        f->have_previous_b=false;
        f->filter.initialized=false;
        return;
    }
    double b2=adcs_dot(s->magnetic,s->magnetic);
    bool field_ok=(s->valid&ADCS_MAG) && isfinite(b2) && b2>=1e-12;
    if(f->mode==ADCS_DETUMBLE) {
        if(field_ok && f->have_previous_b)
            f->dipole=adcs_scale(adcs_add(s->magnetic,adcs_scale(f->previous_b,-1)),-c->bdot_gain/dt);
        f->previous_b=s->magnetic;
        f->have_previous_b=field_ok;
    } else {
        AdcsVec magnetic, sun, nadir;
        if(!adcs_reference(s,&magnetic,&sun,&nadir)) { f->filter.initialized=false; return; }
        f->estimate_valid=adcs_mekf_step(&f->filter,s,magnetic,sun,dt);
        if(!f->estimate_valid || !field_ok || (f->mode==ADCS_SUN && !(s->valid&ADCS_SUN_SENSOR))) return;
        AdcsVec body_earth=adcs_unrotate(f->filter.q,(AdcsVec){0,0,ADCS_EARTH_RATE});
        f->rate=adcs_add(s->gyro,adcs_scale(adcs_add(f->filter.bias,body_earth),-1));
        AdcsVec target=adcs_unrotate(f->filter.q,f->mode==ADCS_SUN?sun:nadir);
        AdcsVec torque=adcs_pointing_pd(f->mode==ADCS_SUN?c->sun_axis:c->nadir_axis,target,f->rate,c);
        f->dipole=adcs_scale(adcs_cross(s->magnetic,torque),1/b2);
    }
    double peak=fmax(fabs(f->dipole.x),fmax(fabs(f->dipole.y),fabs(f->dipole.z)));
    if(peak>c->dipole_max) f->dipole=adcs_scale(f->dipole,c->dipole_max/peak);
}
