"""Bench truth and the four synthetic sensor interfaces plus signed PWM."""
from __future__ import annotations

from dataclasses import dataclass, field
from math import cos, isfinite, radians, sin, sqrt
from time import monotonic, time

from environment import decimal_year, magnetic_ecef, ned_basis, sun_ecef

ZERO = (0.0, 0.0, 0.0)
MAG, GYRO, SUN, GNSS = (1, 2, 4, 8)
SETTLE_S = .015
WATCHDOG_S = 1.25


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def multiply(a, b):
    w, x, y, z = a
    r, i, j, k = b
    return (w*r - x*i - y*j - z*k,
            w*i + x*r + y*k - z*j,
            w*j - x*k + y*r + z*i,
            w*k + x*j - y*i + z*r)


def conjugate(q):
    return q[0], -q[1], -q[2], -q[3]


def body_vector(ecef, basis, body_to_ned):
    ned = tuple(dot(axis, ecef) for axis in basis)
    return multiply(multiply(conjugate(body_to_ned), (0, *ned)), body_to_ned)[1:]


def euler_quat(yaw, pitch, roll):
    y, p, r = (radians(a)/2 for a in (yaw, pitch, roll))
    return multiply(multiply((cos(y), 0, 0, sin(y)), (cos(p), 0, sin(p), 0)),
                    (cos(r), sin(r), 0, 0))


def checked(values, ranges):
    if not isinstance(values, (list, tuple)) or len(values) != len(ranges):
        raise ValueError(f"expected {len(ranges)} numeric values")
    result = tuple(float(x) for x in values)
    if any(not isfinite(x) or not low <= x <= high for x, (low, high) in zip(result, ranges)):
        raise ValueError("value outside supported range")
    return result


@dataclass
class Scenario:
    position: tuple = (0.0, 0.0, 0.0)
    utc: float | None = None
    yaw_pitch_roll_deg: tuple = (20.0, -10.0, 5.0)
    rates_rad_s: tuple = ZERO
    gyro_bias_rad_s: tuple = ZERO
    magnetic_bias_uT: tuple = ZERO
    sunlight: bool = True
    valid_mask: int = 15
    max_current_A: tuple = (.12, .12, .12)
    _t0: float = field(default_factory=monotonic)
    _utc_t0: float = field(default_factory=monotonic)

    def patch(self, fields):
        if not isinstance(fields, dict):
            raise ValueError("scenario update must be an object")
        limits = {
            "position": [(-90, 90), (-180, 180), (-500, 2e6)],
            "yaw_pitch_roll_deg": [(-360, 360)]*3,
            "rates_rad_s": [(-3, 3)]*3,
            "gyro_bias_rad_s": [(-.1, .1)]*3,
            "magnetic_bias_uT": [(-100, 100)]*3,
            "max_current_A": [(0, 2)]*3,
        }
        result = {}
        for key, value in fields.items():
            if key in limits:
                result[key] = checked(value, limits[key])
            elif key == "valid_mask" and type(value) is int and 0 <= value <= 15:
                result[key] = value
            elif key == "sunlight" and type(value) is bool:
                result[key] = value
            elif key == "utc" and value is None:
                result[key] = None
            elif key == "utc":
                result[key], = checked([value], [(1735689600, 1893455999)])
            else:
                raise ValueError(f"invalid scenario field {key}")
        if result.keys() & {"yaw_pitch_roll_deg", "rates_rad_s"}:
            self._t0 = monotonic()
        if "utc" in result:
            self._utc_t0 = monotonic()
        self.__dict__.update(result)

    def sample(self, now):
        utc = time() if self.utc is None else self.utc + now - self._utc_t0
        lat, lon, height = self.position
        basis = ned_basis(lat, lon)
        axis_rate = sqrt(dot(self.rates_rad_s, self.rates_rad_s))
        elapsed = now - self._t0
        angle = axis_rate * elapsed / 2
        spin = (cos(angle), *(v*sin(angle)/axis_rate if axis_rate else 0 for v in self.rates_rad_s))
        attitude = multiply(euler_quat(*self.yaw_pitch_roll_deg), spin)
        earth_rate_body = body_vector((0, 0, 7.292115e-5), basis, attitude)
        gyro = tuple(w + b + e for w, b, e in zip(self.rates_rad_s, self.gyro_bias_rad_s, earth_rate_body))
        flags = self.valid_mask
        if 2025 <= decimal_year(utc) <= 2030:
            magnetic = body_vector(magnetic_ecef(lat, lon, height, utc), basis, attitude)
            magnetic = tuple(b + offset * 1e-6 for b, offset in zip(magnetic, self.magnetic_bias_uT))
        else:
            magnetic = ZERO
            flags &= ~(MAG | GNSS)
        if not self.sunlight:
            flags &= ~SUN
        sun = body_vector(sun_ecef(utc), basis, attitude) if flags & SUN else ZERO
        return (utc, lat, lon, height, *(gyro if flags & GYRO else ZERO),
                *(magnetic if flags & MAG else ZERO), *sun, flags)


@dataclass
class Torquer:
    duty: tuple = ZERO
    off_at: float = field(default_factory=monotonic)
    last_set: float = 0
    last_read: float | None = None
    watchdog_trips: int = 0
    blank_requested: bool = False

    def off(self, now):
        self.duty = ZERO
        self.off_at = now
        self.last_read = None
        self.blank_requested = True

    def expire(self, now):
        if any(self.duty) and now - self.last_set >= WATCHDOG_S:
            self.off(now)
            self.blank_requested = False
            self.watchdog_trips += 1

    def grant_read(self, now):
        delta = now - self.off_at
        if not self.blank_requested or any(self.duty) or delta < SETTLE_S:
            raise ValueError("magnetometer requires OFF then 15 ms quiet")
        self.last_read = now
        self.blank_requested = False
        return delta*1000

    def set(self, duty, now, limits):
        if self.last_read is None or now - self.last_read > .4:
            raise ValueError("SET requires a recent sensor read")
        self.duty = checked(duty, [(-1, 1)]*3)
        self.last_read = None
        self.last_set = now
        return self.current(limits)

    def current(self, limits):
        return tuple(x*y for x,y in zip(self.duty, limits))
