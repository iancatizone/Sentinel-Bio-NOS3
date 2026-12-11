#include "adcs.h"
#include <math.h>

static const double DEG=0.017453292519943295;
enum { ORDER=13 };
static const struct { unsigned n,m,sine; double main,sv; } coefficients[]={
#include "igrf14_coeffs.inc"
};

static double years_after_2025(double utc)
{
    /* 2025 through 2030 UTC. Gregorian leap day in 2028. */
    double days=(utc-1735689600.0)/86400.0;
    for(unsigned y=0;y<5;y++) {
        double length=y==3?366:365;
        if(days<length) return y+days/length;
        days-=length;
    }
    return days==0?5:NAN;
}

static AdcsVec igrf(AdcsVec pos_km, double longitude, double year)
{
    double r=adcs_norm(pos_km);
    double horizontal=hypot(pos_km.x,pos_km.y);
    double theta=fmax(1e-9,fmin(acos(-1.0)-1e-9,atan2(horizontal,pos_km.z)));
    double s=sin(theta), c=cos(theta), radial[ORDER+1];
    double p[ORDER+1][ORDER+1]={{1}}, d[ORDER+1][ORDER+1]={{0}}, norm[ORDER+1][ORDER+1]={{0}};
    double scale=6371.2/r;
    radial[0]=scale*scale;
    for(unsigned n=1;n<=ORDER;n++) {
        radial[n]=radial[n-1]*scale;
        norm[n][0]=1;
        for(unsigned m=0;m<=n;m++) {
            if(m) norm[n][m]=norm[n][m-1]*sqrt((m==1?2.0:1.0)/((n-m+1.0)*(n+m)));
            if(n==m) {
                p[n][m]=(2*n-1)*s*p[n-1][m-1];
                d[n][m]=(2*n-1)*(c*p[n-1][m-1]+s*d[n-1][m-1]);
            } else {
                double below=n>=m+2?n+m-1.0:0;
                double p2=below?p[n-2][m]:0, d2=below?d[n-2][m]:0;
                p[n][m]=((2*n-1)*c*p[n-1][m]-below*p2)/(n-m);
                d[n][m]=((2*n-1)*(-s*p[n-1][m]+c*d[n-1][m])-below*d2)/(n-m);
            }
        }
    }
    double br=0, bt=0, bp=0;
    for(unsigned i=0;i<sizeof coefficients/sizeof coefficients[0];i++) {
        unsigned n=coefficients[i].n, m=coefficients[i].m;
        double angle=m*longitude, cosine=cos(angle), sine=sin(angle);
        double term=(coefficients[i].main+year*coefficients[i].sv)*radial[n]*norm[n][m];
        double phase=coefficients[i].sine?sine:cosine;
        br+=(n+1)*term*phase*p[n][m];
        bt-=term*phase*d[n][m];
        bp+=m*term*(coefficients[i].sine?-cosine:sine)*p[n][m]/s;
    }
    double cl=cos(longitude), sl=sin(longitude);
    return adcs_scale((AdcsVec){(br*s+bt*c)*cl-bp*sl,(br*s+bt*c)*sl+bp*cl,br*c-bt*s},1e-9);
}

static AdcsVec sun_ecef(double utc)
{
    double days=(utc-946728000.0)/86400.0;
    double mean=fmod(280.460+0.9856474*days,360.0)*DEG;
    double anomaly=fmod(357.528+0.9856003*days,360.0)*DEG;
    double ecliptic=mean+(1.915*sin(anomaly)+0.020*sin(2*anomaly))*DEG;
    double obliquity=(23.439-0.0000004*days)*DEG;
    double gmst=fmod(280.46061837+360.98564736629*days,360.0)*DEG;
    double x=cos(ecliptic), y=cos(obliquity)*sin(ecliptic);
    return (AdcsVec){cos(gmst)*x+sin(gmst)*y,-sin(gmst)*x+cos(gmst)*y,sin(obliquity)*sin(ecliptic)};
}

bool adcs_reference(const AdcsSample *s, AdcsVec *mag, AdcsVec *sun, AdcsVec *nadir)
{
    if(!(s->valid&ADCS_GNSS) || !isfinite(s->utc) || !isfinite(s->latitude_deg) ||
       !isfinite(s->longitude_deg) || !isfinite(s->height_m) || fabs(s->latitude_deg)>90 ||
       fabs(s->longitude_deg)>180 || s->height_m< -500 || s->height_m>2000000) return false;
    double year=years_after_2025(s->utc);
    if(!isfinite(year) || year<0 || year>5) return false;
    double lat=s->latitude_deg*DEG, lon=s->longitude_deg*DEG, h=s->height_m/1000;
    const double e2=0.0066943799901413165;
    double sin_lat=sin(lat), radius=6378.137/sqrt(1-e2*sin_lat*sin_lat);
    AdcsVec position={(radius+h)*cos(lat)*cos(lon),(radius+h)*cos(lat)*sin(lon),
                      (radius*(1-e2)+h)*sin_lat};
    *mag=igrf(position,lon,year);
    *sun=sun_ecef(s->utc);
    *nadir=adcs_scale(position,-1);
    return adcs_unit(nadir);
}
