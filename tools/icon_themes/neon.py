"""Neon: the shell's section bent in glass tube, on a wet brick wall at night.

Both walls of the section are the one spiral r = exp(b t) scaled by 1 +- k,
and scaling a logarithmic spiral only turns it: the sign is a spiral wound
against itself, cut into chambers by straight septa. The tubes are the only
light. They are sampled as line lights in proportion to their power; with
the radius growing as exp(b t), a uniform u picks t = ln(u) / 2b.
"""

import math

import taichi as ti

from . import pt
from .common import TAU, Camera, make_tracer, mix, smoothstep, vec2, vec3

CAM = Camera(dist=4.3, tilt=84.0, azim=128.0, fov=33.0, target=(0.2, 0.0, 0.08),
             ban_fov=13.0, ban_shift=-0.24, ban_target=(0.12, 0.0, 0.1))
SPP = 768
CLAMP = 40.0

B, K = 0.2, 0.28               # growth x3.5 a whorl; section half-width
DT = TAU / 10.0                # septum spacing in polar angle
KT = 0.016                     # tube radius over r
GAP = 0.07                     # tubes stand off the wall (y = 0)
ROT = 2.3                      # the aperture's angle on the wall
CP = 1.0 / math.sqrt(1.0 + B * B)
Q = math.exp(-2.0 * B * DT)
P_SPIRAL = math.sqrt(1.0 + B * B) / (2.0 * B)          # power of a wall over (1 +- k)
P_SEPTA = 2.0 * K * Q / (1.0 - Q)
P_ALL = 2.0 * P_SPIRAL + P_SEPTA

GLOW = vec3(1.0, 0.1, 0.38) * 10.0
COOL = vec3(-0.8, 0.3, 0.5).normalized()
COOL_COS = math.cos(0.15)
COOL_E = vec3(0.3, 0.5, 1.0) * 10.0
SIGMA = 0.06                   # scattering of the damp air, per unit


@ti.func
def wall2d(p):
    """Wall coordinates of p, turned so the aperture sits at ROT."""
    c, s = ti.cos(ROT), ti.sin(ROT)
    return vec2(c * p.x + s * p.z, -s * p.x + c * p.z)


@ti.func
def from2d(q, y):
    c, s = ti.cos(ROT), ti.sin(ROT)
    return vec3(c * q.x - s * q.y, y, s * q.x + c * q.y)


@ti.func
def tubes(p):
    """Distance to the glass, and t of the nearest point."""
    q = wall2d(p)
    y = p.y - GAP
    r = q.norm()
    phi = ti.atan2(q.y, q.x)
    best, bt = 1e9, 0.0
    for e in ti.static(range(2)):
        sc = 1.0 + K * (1 - 2 * e)
        n0 = ti.round((ti.log(ti.max(r / sc, 1e-30)) / B - phi) / TAU)
        for i in ti.static(range(-1, 2)):
            t = ti.min(phi + TAU * (n0 + i), 0.0)
            rc = sc * ti.exp(B * t)
            c = vec2(ti.cos(t), ti.sin(t)) * rc
            # radial gap on the curve; past the end, the leg back into the wall
            past = phi + TAU * (n0 + i) > 0.0
            dq = ti.select(past, (q - c).norm(), ti.abs(r - rc) * CP)
            yy = ti.select(past, ti.max(y, 0.0), y)
            d = ti.sqrt(dq * dq + yy * yy) - KT * ti.exp(B * t)
            if d < best:
                best, bt = d, t
    n1 = ti.round((ti.log(ti.max(r, 1e-30)) / B - phi) / TAU)
    for i in ti.static(range(-1, 2)):
        j0 = ti.round((phi + TAU * (n1 + i)) / DT)
        for dj in ti.static(range(-1, 2)):
            t = ti.min(j0 + dj, -1.0) * DT
            rc = ti.exp(B * t)
            a = vec2(ti.cos(t), ti.sin(t))
            h = ti.min(ti.max(q.dot(a), (1.0 - K) * rc), (1.0 + K) * rc)
            dq = (q - a * h).norm()
            d = ti.sqrt(dq * dq + y * y) - KT * rc
            if d < best:
                best, bt = d, t
    return best, bt


@ti.func
def scene(p):
    return ti.min(tubes(p)[0], p.y)


march, normal, _, _, visible = make_tracer(scene, steps=300, eps=6e-5, relax=0.9, far=20.0)


@ti.func
def brick(x, z):
    """(height, brick id) of a running bond, 0.3 x 0.1, mortar sunk 1 cm."""
    row = ti.floor(z / 0.1)
    u = x / 0.3 + 0.5 * (row - 2.0 * ti.floor(row * 0.5))
    col = ti.floor(u)
    fx, fz = (u - col) * 0.3, z - row * 0.1
    e = ti.min(ti.min(fx, 0.3 - fx), ti.min(fz, 0.1 - fz))
    return smoothstep(0.004, 0.011, e), col * 7.13 + row * 3.71


@ti.func
def sample_tube(st):
    """A point on the tubes' axis, drawn in proportion to emitted power."""
    st, u = pt.rand2(st)
    st, v = pt.rand(st)
    x, tan, rho = vec3(0.0), vec3(0.0), 0.0
    if u.x * P_ALL < 2.0 * P_SPIRAL:
        sc = ti.select(u.x * P_ALL < P_SPIRAL, 1.0 + K, 1.0 - K)
        t = ti.log(ti.max(u.y, 1e-30)) / (2.0 * B)
        rc = sc * ti.exp(B * t)
        x = from2d(vec2(ti.cos(t), ti.sin(t)) * rc, GAP)
        tan = from2d(vec2(B * ti.cos(t) - ti.sin(t), B * ti.sin(t) + ti.cos(t)), 0.0)
        rho = KT * ti.exp(B * t)
    else:
        m = ti.floor(ti.log(ti.max(u.y, 1e-30)) / ti.log(Q))
        t = -(m + 1.0) * DT
        rc = ti.exp(B * t)
        a = vec2(ti.cos(t), ti.sin(t))
        x = from2d(a * rc * (1.0 - K + 2.0 * K * v), GAP)
        tan = from2d(a, 0.0)
        rho = KT * rc
    return st, x, tan.normalized(), rho


@ti.func
def tube_light(p, x, tan, rho):
    """A tube point seen from p: (direction, unblocked reach, radiance
    times solid angle over the power-sampling pdf)."""
    w = x - p
    dist = w.norm()
    l = w / dist
    sa = ti.sqrt(ti.max(1.0 - tan.dot(l) ** 2, 0.0))
    g = GLOW * 0.86 * 2.0 * KT * P_ALL * sa / (dist * dist)
    return l, dist - 1.3 * rho / ti.max(sa, 0.25), g


@ti.func
def direct(p, n, st):
    """Diffuse radiance over albedo: one tube sample and the street light."""
    o = p + n * 3e-4
    st, x, tan, rho = sample_tube(st)
    l, reach, g = tube_light(p, x, tan, rho)
    e = g * ti.max(n.dot(l), 0.0) * visible(o, l, reach) / 3.14159265
    st, u = pt.rand2(st)
    lc = pt.cone(COOL, COOL_COS, u)
    e += COOL_E * 2.0 * (1.0 - COOL_COS) * ti.max(n.dot(lc), 0.0) * visible(o, lc, 20.0)
    return st, e


@ti.func
def haze(ro, rd, tmax, st):
    """Single scattering in the night air, at a distance drawn
    equiangularly about a tube point (Kulla and Fajardo 2012)."""
    st, x, tan, rho = sample_tube(st)
    st, xi = pt.rand(st)
    a = (x - ro).dot(rd)
    h = ti.max((x - ro - rd * a).norm(), 1e-4)
    th0, th1 = ti.atan2(-a, h), ti.atan2(tmax - a, h)
    s = a + h * ti.tan(mix(th0, th1, xi))
    p = ro + rd * s
    l, reach, g = tube_light(p, x, tan, rho)
    pdf = h / ((th1 - th0) * (h * h + (s - a) ** 2))
    return st, SIGMA / (4.0 * 3.14159265) * g * visible(p, l, reach) / ti.max(pdf, 1e-6)


@ti.func
def sky(d, seen):
    s = mix(vec3(0.004, 0.005, 0.009), vec3(0.012, 0.016, 0.03), ti.max(d.z, 0.0))
    return s + ti.select(d.dot(COOL) > COOL_COS, 1.0, 0.0) * COOL_E * seen


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    seen = 1.0                 # camera and glossy bounces see emitters
    for _b in range(4):
        t, hit, dmin = march(ro, d)
        if _b == 0:
            st, glow = haze(ro, d, ti.min(t, 9.0), st)
            col += glow
        if hit == 0:
            col += thr * sky(d, seen)
            break
        p = ro + d * t
        n = normal(p)
        dt_, tt = tubes(p)
        if dt_ < p.y:
            # a clear tube: the gas glows along the chord, so edges dim
            col += thr * seen * GLOW * (0.35 + 0.65 * ti.abs(n.dot(d)))
            break
        h, id_ = brick(p.x, p.z)
        e = 2e-3
        hx = brick(p.x + e, p.z)[0] - brick(p.x - e, p.z)[0]
        hz = brick(p.x, p.z + e)[0] - brick(p.x, p.z - e)[0]
        nb = vec3(-hx * 0.004 / e, 1.0, -hz * 0.004 / e).normalized()
        tone = 0.75 + 0.25 * ti.sin(id_ * 12.9898) * ti.sin(id_ * 4.1414)
        alb = mix(vec3(0.12, 0.115, 0.11), vec3(0.22, 0.09, 0.065) * tone, h)
        st, u = pt.rand2(st)
        st, c = pt.rand(st)
        wo = -d
        f = pt.schlick(0.03, ti.max(nb.dot(wo), 0.0))
        ps = 0.5 * h
        if c < ps:
            d, w = pt.ggx(nb, wo, 0.05, u)
            thr *= f * w / ps
            seen = 1.0
        else:
            st, ei = direct(p, nb, st)
            body = alb * (1.0 - f) / (1.0 - ps)
            col += thr * body * ei
            thr *= body
            d = pt.cosine(nb, u)
            seen = 0.0
        ro = p + n * 3e-4
        if thr.max() < 0.01:
            break
    return col
