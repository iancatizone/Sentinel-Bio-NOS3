#include "adcs.h"
#include <math.h>
#include <string.h>

/* First-order Markley MEKF with body-frame right error q_true=q_est*exp(dtheta).
 * State error is [dtheta, gyro bias error]. See NASA NTRS 20020060647.
 */
static void skew(AdcsVec a, double s[3][3])
{
    const double matrix[3][3]={{0,-a.z,a.y},{a.z,0,-a.x},{-a.y,a.x,0}};
    memcpy(s,matrix,sizeof matrix);
}

static void congruence(double a[6][6], double p[6][6])
{
    double temp[6][6]={{0}}, next[6][6]={{0}};
    for(unsigned i=0;i<6;i++) for(unsigned j=0;j<6;j++)
        for(unsigned k=0;k<6;k++) temp[i][j]+=a[i][k]*p[k][j];
    for(unsigned i=0;i<6;i++) for(unsigned j=0;j<=i;j++) {
        for(unsigned k=0;k<6;k++) next[i][j]+=temp[i][k]*a[j][k];
        next[j][i]=next[i][j];
    }
    memcpy(p,next,sizeof next);
}

static bool triad(AdcsMekf *f, AdcsVec b, AdcsVec s, AdcsVec br, AdcsVec sr)
{
    if(!adcs_unit(&b) || !adcs_unit(&s) || !adcs_unit(&br) || !adcs_unit(&sr)) return false;
    AdcsVec perpendicular=adcs_cross(b,s), reference_perp=adcs_cross(br,sr);
    if(adcs_norm(perpendicular)<0.15 || adcs_norm(reference_perp)<0.15) return false;
    if(fabs(adcs_dot(b,s)-adcs_dot(br,sr))>0.2) return false;
    adcs_unit(&perpendicular);
    adcs_unit(&reference_perp);
    AdcsVec bt=adcs_cross(b,perpendicular), rt=adcs_cross(br,reference_perp);
    const double basis[3][3]={{b.x,b.y,b.z},{perpendicular.x,perpendicular.y,perpendicular.z},{bt.x,bt.y,bt.z}};
    const double ref[3][3]={{br.x,br.y,br.z},{reference_perp.x,reference_perp.y,reference_perp.z},{rt.x,rt.y,rt.z}};
    double rotation[3][3]={{0}};
    for(unsigned i=0;i<3;i++) for(unsigned j=0;j<3;j++)
        for(unsigned k=0;k<3;k++) rotation[i][j]+=ref[k][i]*basis[k][j];
    *f=(AdcsMekf){.q=adcs_normalize(adcs_matrix_to_quat(rotation)),.initialized=true};
    for(unsigned i=0;i<6;i++) f->p[i][i]=i<3?0.0064:0.0001;
    return true;
}

static void propagate(AdcsMekf *f, AdcsVec gyro, double dt)
{
    AdcsVec inertial_rate=adcs_add(gyro,adcs_scale(f->bias,-1));
    AdcsVec earth_in_body=adcs_unrotate(f->q,(AdcsVec){0,0,ADCS_EARTH_RATE});
    AdcsVec relative_rate=adcs_add(inertial_rate,adcs_scale(earth_in_body,-1));
    f->q=adcs_normalize(adcs_multiply(f->q,adcs_exp(adcs_scale(relative_rate,dt))));
    double s[3][3], phi[6][6]={{0}};
    skew(inertial_rate,s);
    for(unsigned i=0;i<6;i++) phi[i][i]=1;
    for(unsigned i=0;i<3;i++) {
        phi[i][i+3]=-dt;
        for(unsigned j=0;j<3;j++) phi[i][j]-=dt*s[i][j];
    }
    congruence(phi,f->p);
    const double gyro_psd=4e-7, bias_psd=1e-9;
    for(unsigned i=0;i<3;i++) {
        f->p[i][i]+=gyro_psd*dt+bias_psd*dt*dt*dt/3;
        f->p[i+3][i+3]+=bias_psd*dt;
        f->p[i][i+3]-=bias_psd*dt*dt/2;
        f->p[i+3][i]=f->p[i][i+3];
    }
}

static bool correct(AdcsMekf *f, AdcsVec body, AdcsVec ref, double variance)
{
    if(!adcs_unit(&body) || !adcs_unit(&ref)) return false;
    AdcsVec prediction=adcs_unrotate(f->q,ref);
    double h[3][3], pht[6][3]={{0}}, l[3][3]={{0}}, gain[6][3]={{0}};
    skew(prediction,h);
    for(unsigned i=0;i<6;i++) for(unsigned j=0;j<3;j++)
        for(unsigned k=0;k<3;k++) pht[i][j]+=f->p[i][k]*h[j][k];
    /* Cholesky innovation solve. */
    for(unsigned i=0;i<3;i++) for(unsigned j=0;j<=i;j++) {
        double sum=i==j?variance:0;
        for(unsigned k=0;k<3;k++) sum+=h[i][k]*pht[k][j];
        for(unsigned k=0;k<j;k++) sum-=l[i][k]*l[j][k];
        if(i==j && !(sum>0)) return false;
        l[i][j]=i==j?sqrt(sum):sum/l[j][j];
    }
    AdcsVec delta=adcs_add(body,adcs_scale(prediction,-1));
    double residual[3]={delta.x,delta.y,delta.z}, whitened[3], nis=0;
    for(unsigned j=0;j<3;j++) {
        double sum=residual[j];
        for(unsigned k=0;k<j;k++) sum-=l[j][k]*whitened[k];
        whitened[j]=sum/l[j][j];
        nis+=whitened[j]*whitened[j];
    }
    if(!(nis<=25)) return false;
    double correction[6]={0}, joseph[6][6]={{0}};
    for(unsigned i=0;i<6;i++) {
        double y[3];
        for(unsigned j=0;j<3;j++) {
            double sum=pht[i][j];
            for(unsigned k=0;k<j;k++) sum-=l[j][k]*y[k];
            y[j]=sum/l[j][j];
        }
        for(int j=2;j>=0;j--) {
            double sum=y[j];
            for(int k=j+1;k<3;k++) sum-=l[k][j]*gain[i][k];
            gain[i][j]=sum/l[j][j];
            correction[i]+=gain[i][j]*residual[j];
        }
        joseph[i][i]=1;
        for(unsigned j=0;j<3;j++) for(unsigned k=0;k<3;k++) joseph[i][j]-=gain[i][k]*h[k][j];
    }
    AdcsVec angle={correction[0],correction[1],correction[2]};
    if(adcs_norm(angle)>0.5) return false;
    congruence(joseph,f->p);
    for(unsigned i=0;i<6;i++) for(unsigned j=0;j<6;j++)
        for(unsigned k=0;k<3;k++) f->p[i][j]+=variance*gain[i][k]*gain[j][k];
    f->q=adcs_normalize(adcs_multiply(f->q,adcs_exp(angle)));
    f->bias=adcs_add(f->bias,(AdcsVec){correction[3],correction[4],correction[5]});
    double reset[6][6]={{0}}, cross[3][3];
    skew(angle,cross);
    for(unsigned i=0;i<6;i++) reset[i][i]=1;
    for(unsigned i=0;i<3;i++) for(unsigned j=0;j<3;j++) reset[i][j]-=0.5*cross[i][j];
    congruence(reset,f->p);
    return true;
}

bool adcs_mekf_step(AdcsMekf *f, const AdcsSample *s, AdcsVec br, AdcsVec sr, double dt)
{
    if(!(s->valid&ADCS_GYRO)) { f->initialized=false; return false; }
    bool mag=(s->valid&ADCS_MAG)!=0, sun=(s->valid&ADCS_SUN_SENSOR)!=0;
    if(!f->initialized) return mag && sun && triad(f,s->magnetic,s->sun,br,sr);
    /* Substeps bound linearization error while keeping the controller at 1 Hz. */
    unsigned steps=(unsigned)ceil(dt/0.1);
    for(unsigned i=0;i<steps;i++) propagate(f,s->gyro,dt/steps);
    bool mag_update=mag && correct(f,s->magnetic,br,0.0009);
    bool sun_update=sun && correct(f,s->sun,sr,0.0016);
    AdcsVec b=br, u=sr;
    bool two_axes=mag_update && sun_update && adcs_unit(&b) && adcs_unit(&u) &&
                  adcs_norm(adcs_cross(b,u))>=0.15;
    f->coast_s=two_axes?0:f->coast_s+dt;
    if(f->coast_s>20) f->initialized=false;
    return f->initialized;
}
