#ifndef SENTINELBIO_ADCS_H
#define SENTINELBIO_ADCS_H
#include <stdbool.h>
#include <stdint.h>

enum { ADCS_SAFE = 1, ADCS_DETUMBLE, ADCS_SUN, ADCS_NADIR };
enum { ADCS_MAG = 1, ADCS_GYRO = 2, ADCS_SUN_SENSOR = 4, ADCS_GNSS = 8 };
enum { ADCS_PORT = 9200, ADCS_DEVICE_PORT = 9201, ADCS_ADMIN_PORT = 9202 };
enum { ADCS_CMD_MID = 0x19d5, ADCS_TLM_MID = 0x09d7, ADCS_JSON_CAP = 1536 };
enum { ADCS_SHOW = 20, ADCS_MODE_SAFE, ADCS_MODE_DETUMBLE, ADCS_MODE_SUN, ADCS_MODE_NADIR };
#define ADCS_PERIOD_S 1.0
#define ADCS_SETTLE_S 0.015
#define ADCS_EARTH_RATE 7.292115e-5

typedef struct { double x, y, z; } AdcsVec;
typedef struct { double w, x, y, z; } AdcsQuat;
typedef struct {
    double utc, latitude_deg, longitude_deg, height_m, quiet_ms;
    AdcsVec gyro, magnetic, sun;
    unsigned valid;
} AdcsSample;
typedef struct {
    AdcsQuat q;                      /* Hamilton quaternion, body -> ECEF */
    AdcsVec bias;                    /* body-frame rate bias, rad/s */
    double p[6][6], coast_s;
    bool initialized;
} AdcsMekf;
typedef struct {
    double kp, kd, bdot_gain, dipole_max;
    AdcsVec sun_axis, nadir_axis;
} AdcsConfig;
typedef struct {
    unsigned mode;
    AdcsMekf filter;
    AdcsVec previous_b, rate, dipole;
    bool have_previous_b, estimate_valid;
} AdcsState;

AdcsVec adcs_add(AdcsVec a, AdcsVec b);
AdcsVec adcs_scale(AdcsVec a, double k);
AdcsVec adcs_cross(AdcsVec a, AdcsVec b);
double adcs_dot(AdcsVec a, AdcsVec b);
double adcs_norm(AdcsVec a);
bool adcs_unit(AdcsVec *a);
AdcsQuat adcs_multiply(AdcsQuat a, AdcsQuat b);
AdcsQuat adcs_exp(AdcsVec rotation);
AdcsQuat adcs_normalize(AdcsQuat q);
AdcsVec adcs_rotate(AdcsQuat q, AdcsVec a);
AdcsVec adcs_unrotate(AdcsQuat q, AdcsVec a);
AdcsQuat adcs_matrix_to_quat(double a[3][3]);
bool adcs_reference(const AdcsSample *sample, AdcsVec *mag_t, AdcsVec *sun, AdcsVec *nadir);
bool adcs_mekf_step(AdcsMekf *filter, const AdcsSample *sample, AdcsVec magnetic_ref,
                    AdcsVec sun_ref, double dt);
AdcsVec adcs_pointing_pd(AdcsVec axis, AdcsVec target, AdcsVec rate, const AdcsConfig *config);
void adcs_set_mode(AdcsState *state, unsigned mode);
void adcs_step(AdcsState *state, const AdcsSample *sample, const AdcsConfig *config, double dt);
const char *adcs_mode_name(unsigned mode);
#endif
