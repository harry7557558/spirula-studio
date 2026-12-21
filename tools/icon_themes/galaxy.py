"""Galaxy: a spiral galaxy made of Gaussians -- the primitive the app trains.

Two arms follow r = exp(b (phi - phi_j)), b = 0.25, into a warm bulge. Along
each arm sit Gaussian knots, eleven a turn like the septa of a shell, each
sized in proportion to its radius, so every turn is the last scaled by
exp(2 pi b). Blue stars glow from the arms, pink knots mark star birth, and
dust trails the inner edge of each arm and absorbs, bluest light first.
Rendered as the emission-absorption integral along each ray.
"""

import math

import taichi as ti

from . import pt
from .common import TAU, Camera, filmic, mix, smoothstep, vec3

CAM = Camera(dist=4.8, tilt=50.0, azim=-90.0, fov=30.0, target=(0.0, 0.0, 0.0),
             ban_fov=10.5, ban_shift=-0.24, ban_target=(0.0, 0.0, 0.0), roll=-22.0)
SPP = 128

BG = 0.25                 # arm growth
ARMS = 2
CP = 1.0 / math.sqrt(1.0 + BG * BG)
H = 0.05                  # disc half-thickness, relative to radius
STEPS = 160


@ti.func
def arm_offset(r, phi):
    """Signed distance to the nearest arm, and the unwrapped polar angle t
    along it -- arm k is phi = ln(r) / b + TAU k / ARMS."""
    lr = ti.log(ti.max(r, 1e-6)) / BG
    a = (phi - lr) * ARMS / TAU
    k = ti.round(a)
    dphi = (a - k) * TAU / ARMS
    return dphi * BG * r * CP, phi - TAU * k / ARMS


@ti.func
def hash1(x):
    h = ti.sin(x) * 43758.5453
    return h - ti.floor(h)


@ti.func
def knots(p, r, phi, per_turn, size, spread):
    """Gaussians strewn along both arms, per_turn a turn: each jittered
    within its cell and across the arm, sized in proportion to radius."""
    lr = ti.log(ti.max(r, 1e-6)) / BG
    dphi = TAU / per_turn
    s = 0.0
    for a in ti.static(range(ARMS)):
        off = phi - lr - TAU * a / ARMS
        t0 = lr + off - TAU * ti.round(off / TAU)
        for dj in ti.static(range(-1, 2)):
            j = ti.round(t0 / dphi) + dj
            h1 = hash1(j * 12.9898 + a * 78.233 + per_turn)
            h2 = hash1(j * 39.3468 + a * 11.135 + per_turn)
            h3 = hash1(j * 73.156 + a * 52.235 + per_turn)
            t = (j + h1 - 0.5) * dphi
            rc = ti.exp(BG * t) * (1.0 + spread * 0.14 * (h2 - 0.5))   # spread: arm widths
            ang = t + TAU * a / ARMS
            c = vec3(rc * ti.cos(ang), rc * ti.sin(ang), 0.0)
            w = size * rc * (0.5 + h3)
            # emission ~ 1/w keeps a knot's peak brightness, whatever its size
            s += ti.exp(-(p - c).norm_sqr() / (w * w)) * (0.15 + h2 * h3) * 0.02 / w
    return s


@ti.func
def medium(p):
    """(emission rgb, extinction rgb) of the disc and bulge at p."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    d, t = arm_offset(r, phi)
    w = (0.07 * r + 0.008) * (1.0 + 0.35 * ti.sin(2.3 * t + 0.7))
    x = d / w
    arm = (ti.exp(-x * x) + 0.35 * ti.exp(-(x / 2.6) ** 2)) * (0.45 + 0.55 * (0.5 + 0.5 * ti.sin(3.1 * t + 1.3 * ti.sin(1.7 * t))))
    lane = ti.exp(-((x + 1.0) / 0.3) ** 2) * (0.8 + 0.2 * ti.sin(29.0 * t + 1.3 * ti.sin(11.0 * t)))
    # dust feathers across the arm, eleven a turn like septa
    f = t * 11.0 / TAU + 0.3 * x
    lane += 0.3 * ti.exp(-((f - ti.round(f)) / 0.035) ** 2) * ti.exp(-((x + 0.4) / 0.7) ** 2)
    hz = H * r + 0.01
    vert = ti.exp(-(p.z / hz) ** 2)
    fade = smoothstep(0.05, 0.3, r) * (1.0 - smoothstep(2.3, 3.5, r))
    em = ti.exp(-r / 0.35) * vert * vec3(1.0, 0.8, 0.58) * 0.6
    em += ti.exp(-r / 1.0) * vert * fade * arm * vec3(0.25, 0.5, 1.0) * 2.4
    hii = knots(p, r, phi, 11.0, 0.016, 0.5)      # eleven a turn, like septa
    blue = knots(p, r, phi, 37.0, 0.01, 1.2) + knots(p, r, phi, 97.0, 0.006, 1.6)
    fine = knots(p, r, phi, 233.0, 0.0035, 2.0) + knots(p, r, phi, 521.0, 0.0025, 2.4)
    dust = knots(p, r, phi, 1201.0, 0.0016, 2.8) + knots(p, r, phi, 2399.0, 0.0012, 3.2)
    em += vert * fade * (hii * vec3(1.0, 0.42, 0.58) * 9.0
                         + (blue * 11.0 + fine * 13.0 + dust * 11.0) * vec3(0.62, 0.77, 1.0))
    rb = ti.sqrt(r * r + (p.z / 0.55) ** 2)
    em += vec3(1.0, 0.8, 0.55) * (6.0 * ti.exp(-rb / 0.04) + 1.0 * ti.exp(-rb / 0.16))
    ext = vec3(0.75, 1.05, 1.45) * lane * vert * fade * 90.0
    return em, ext


@ti.func
def stars(d):
    """Field stars: a hash-placed point in each cell of a grid of directions."""
    q = d * 260.0
    cell = ti.floor(q)
    h = hash1(cell.dot(vec3(127.1, 311.7, 74.7)))
    g = hash1(cell.dot(vec3(269.5, 183.3, 246.1)))
    e = hash1(cell.dot(vec3(113.5, 271.9, 124.6)))
    f = (q - cell - vec3(h, g, e)).norm()
    b = ti.select(h < 0.1, 1.0, 0.0) * ti.pow(g, 5.0)
    return b * ti.exp(-(f / 0.07) ** 2) * mix(vec3(1.0, 0.82, 0.65), vec3(0.75, 0.85, 1.0), e) * 3.0


@ti.func
def slab(o, d, hgt):
    """Ray parameters where o + d t crosses |z| < hgt."""
    t0, t1 = 0.0, -1.0
    if ti.abs(d.z) > 1e-6:
        a = (-hgt - o.z) / d.z
        b = (hgt - o.z) / d.z
        t0, t1 = ti.max(ti.min(a, b), 0.0), ti.max(a, b)
    return t0, t1


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    st, jit = pt.rand(st)
    t0, t1 = slab(eye, rd, 0.6)
    col = vec3(0.0)
    tr = vec3(1.0)
    if t1 > t0:
        dt = (t1 - t0) / STEPS
        for i in range(STEPS):
            p = eye + rd * (t0 + (i + jit) * dt)
            em, ext = medium(p)
            a = ti.exp(-ext * dt)
            # emission spread over the step, absorbed within it
            col += tr * em * ti.select(ext > 1e-4, (1.0 - a) / ti.max(ext, 1e-4), dt)
            tr *= a
    return col + tr * stars(rd)


@ti.func
def finish(c, uv, aspect):
    return filmic(c * 1.1)
