#include "adcs.h"
#include <math.h>

AdcsVec adcs_add(AdcsVec a, AdcsVec b) { return (AdcsVec){a.x+b.x, a.y+b.y, a.z+b.z}; }
AdcsVec adcs_scale(AdcsVec a, double k) { return (AdcsVec){a.x*k, a.y*k, a.z*k}; }
AdcsVec adcs_cross(AdcsVec a, AdcsVec b)
{
    return (AdcsVec){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
double adcs_dot(AdcsVec a, AdcsVec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
double adcs_norm(AdcsVec a) { return sqrt(adcs_dot(a,a)); }
bool adcs_unit(AdcsVec *a)
{
    double n=adcs_norm(*a);
    if (!isfinite(n) || n<1e-14) return false;
    *a=adcs_scale(*a,1/n);
    return true;
}
AdcsQuat adcs_multiply(AdcsQuat a, AdcsQuat b)
{
    AdcsVec u={a.x,a.y,a.z}, v={b.x,b.y,b.z};
    AdcsVec w=adcs_add(adcs_add(adcs_scale(v,a.w),adcs_scale(u,b.w)),adcs_cross(u,v));
    return (AdcsQuat){a.w*b.w-adcs_dot(u,v),w.x,w.y,w.z};
}
AdcsQuat adcs_exp(AdcsVec rotation)
{
    double t=adcs_norm(rotation);
    AdcsVec v=adcs_scale(rotation,t<1e-10?0.5:sin(0.5*t)/t);
    return (AdcsQuat){cos(0.5*t),v.x,v.y,v.z};
}
AdcsQuat adcs_normalize(AdcsQuat q)
{
    double n=sqrt(q.w*q.w+q.x*q.x+q.y*q.y+q.z*q.z);
    return (AdcsQuat){q.w/n,q.x/n,q.y/n,q.z/n};
}
AdcsVec adcs_rotate(AdcsQuat q, AdcsVec a)
{
    AdcsVec u={q.x,q.y,q.z};
    AdcsVec t=adcs_scale(adcs_cross(u,a),2);
    return adcs_add(a,adcs_add(adcs_scale(t,q.w),adcs_cross(u,t)));
}
AdcsVec adcs_unrotate(AdcsQuat q, AdcsVec a)
{
    return adcs_rotate((AdcsQuat){q.w,-q.x,-q.y,-q.z},a);
}
AdcsQuat adcs_matrix_to_quat(double a[3][3])
{
    double q[4];
    double trace=a[0][0]+a[1][1]+a[2][2];
    if(trace>0) {
        double s=2*sqrt(1+trace);
        return (AdcsQuat){s/4,(a[2][1]-a[1][2])/s,(a[0][2]-a[2][0])/s,(a[1][0]-a[0][1])/s};
    }
    unsigned i=0;
    for(unsigned k=1;k<3;k++) if(a[k][k]>a[i][i]) i=k;
    unsigned j=(i+1)%3, k=(i+2)%3;
    double s=2*sqrt(1+a[i][i]-a[j][j]-a[k][k]);
    q[i]=s/4;
    q[j]=(a[j][i]+a[i][j])/s;
    q[k]=(a[k][i]+a[i][k])/s;
    q[3]=(a[k][j]-a[j][k])/s;
    return (AdcsQuat){q[3],q[0],q[1],q[2]};
}
