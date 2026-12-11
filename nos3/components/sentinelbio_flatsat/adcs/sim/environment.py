"""IGRF-14 synthesis and a low-precision Sun direction in Earth-fixed axes."""
from datetime import datetime, timezone
from math import atan2, cos, hypot, pi, radians, sin, sqrt
from pathlib import Path
import re

ORDER = 13
_ROW = re.compile(r"^\{(\d+), (\d+), ([01]), ([-\d.]+), ([-\d.]+)\},$", re.M)
_COEFFICIENTS = [(int(n), int(m), bool(int(h)), float(g), float(sv))
                 for n, m, h, g, sv in _ROW.findall(
                     (Path(__file__).resolve().parent.parent / "igrf14_coeffs.inc").read_text())]
if len(_COEFFICIENTS) != 195:
    raise RuntimeError("IGRF-14 coefficient table is incomplete")


def decimal_year(utc):
    date = datetime.fromtimestamp(utc, timezone.utc)
    start = datetime(date.year, 1, 1, tzinfo=timezone.utc)
    end = datetime(date.year + 1, 1, 1, tzinfo=timezone.utc)
    return date.year + (date - start) / (end - start)


def magnetic_ecef(lat_deg, lon_deg, height_m, utc):
    year = decimal_year(utc) - 2025
    if not 0 <= year <= 5:
        raise ValueError("IGRF-14 bench epoch must fall in 2025.0–2030.0")
    lat, lon = radians(lat_deg), radians(lon_deg)
    sin_lat = sin(lat)
    e2 = 0.0066943799901413165
    radius = 6378.137 / sqrt(1 - e2 * sin_lat**2)
    height = height_m / 1000
    horizontal = (radius + height) * cos(lat)
    vertical = (radius * (1 - e2) + height) * sin_lat
    r = hypot(horizontal, vertical)
    theta = min(pi - 1e-9, max(1e-9, atan2(horizontal, vertical)))
    s, c = sin(theta), cos(theta)
    p = [[0.0] * (ORDER + 1) for _ in range(ORDER + 1)]
    d = [row.copy() for row in p]
    norm = [row.copy() for row in p]
    p[0][0] = 1
    for n in range(1, ORDER + 1):
        norm[n][0] = 1
        for m in range(n + 1):
            if m:
                norm[n][m] = norm[n][m-1] * sqrt((2 if m == 1 else 1) / ((n-m+1)*(n+m)))
            if m == n:
                p[n][m] = (2*n-1) * s * p[n-1][m-1]
                d[n][m] = (2*n-1) * (c*p[n-1][m-1] + s*d[n-1][m-1])
            else:
                p2 = (n+m-1)*p[n-2][m] if n >= m+2 else 0
                d2 = (n+m-1)*d[n-2][m] if n >= m+2 else 0
                p[n][m] = ((2*n-1)*c*p[n-1][m] - p2)/(n-m)
                d[n][m] = ((2*n-1)*(c*d[n-1][m] - s*p[n-1][m]) - d2)/(n-m)
    br = bt = bp = 0
    for n, m, is_sine, main, sv in _COEFFICIENTS:
        cosine, sine = cos(m*lon), sin(m*lon)
        term = (main + year*sv) * (6371.2/r)**(n+2) * norm[n][m]
        phase, phase_derivative = (sine, -cosine) if is_sine else (cosine, sine)
        br += (n+1) * term * phase * p[n][m]
        bt -= term * phase * d[n][m]
        bp += m * term * phase_derivative * p[n][m] / s
    radial_xy = br*s + bt*c
    return tuple(v*1e-9 for v in (radial_xy*cos(lon) - bp*sin(lon),
                                   radial_xy*sin(lon) + bp*cos(lon), br*c - bt*s))


def sun_ecef(utc):
    days = (utc - 946728000) / 86400
    mean, anomaly = [radians(x % 360) for x in (280.460 + .9856474*days, 357.528 + .9856003*days)]
    ecliptic = mean + radians(1.915*sin(anomaly) + .020*sin(2*anomaly))
    obliquity = radians(23.439 - .0000004*days)
    gmst = radians((280.46061837 + 360.98564736629*days) % 360)
    x, y = cos(ecliptic), cos(obliquity)*sin(ecliptic)
    return cos(gmst)*x + sin(gmst)*y, -sin(gmst)*x + cos(gmst)*y, sin(obliquity)*sin(ecliptic)


def ned_basis(lat_deg, lon_deg):
    lat, lon = radians(lat_deg), radians(lon_deg)
    return ((-sin(lat)*cos(lon), -sin(lat)*sin(lon), cos(lat)),
            (-sin(lon), cos(lon), 0),
            (-cos(lat)*cos(lon), -cos(lat)*sin(lon), -sin(lat)))
