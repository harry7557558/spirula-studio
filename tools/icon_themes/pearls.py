"""Pearls: a graduated strand laid down in a logarithmic spiral on silk.

Pearl j sits at polar angle j dt on r = exp(b t) with radius k exp(b t):
equal angular steps make the sizes geometric, and k is the one value at
which each pearl just touches the next. The strand runs into the pole
with no first pearl. Path traced: a glossy coat over a pale body, its
orient a thin film whose thickness varies pearl to pearl.
"""

import math

import taichi as ti

from . import pt
from .common import TAU, Camera, make_tracer, mix, vec2, vec3

CAM = Camera(dist=4.2, tilt=34.0, azim=-115.0, fov=29.0, target=(0.12, -0.08, 0.0),
             ban_fov=10.0, ban_shift=-0.22, ban_target=(0.06, -0.04, 0.0),
             lens=0.03)
SPP = 2048

BS = 0.15                      # growth: x2.6 per whorl
DT = TAU / 17.0                # one pearl every DT of polar angle
_g = math.exp(BS * DT)
KS = abs(complex(_g * math.cos(DT), _g * math.sin(DT)) - 1.0) / (1.0 + _g)

KEY = vec3(-0.27, 0.72, 0.64).normalized()     # upper left in frame
KEY_COS = math.cos(math.atan(0.2 * 2 ** 0.5))   # bounds a square window
FILL = vec3(0.2, -0.1, 1.0).normalized()
FILL_COS = math.cos(0.5)
RIM = vec3(0.91, -0.42, 0.3).normalized()
RIM_COS = math.cos(0.08)
KEY_E, FILL_E, RIM_E = vec3(10.0, 9.4, 8.6), vec3(0.9, 1.0, 1.2), vec3(10.0, 12.0, 15.0)


@ti.func
def pearls(p):
    """(distance, index) of the nearest pearl."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    n0 = ti.round((ti.log(ti.max(r, 1e-30)) / BS - phi) / TAU)
    best, idx = 1e9, 0.0
    for i in ti.static(range(-1, 2)):
        j0 = ti.round((phi + TAU * (n0 + i)) / DT)
        for dj in ti.static(range(-1, 2)):
            j = ti.min(j0 + dj, 0.0)
            rc = ti.exp(BS * DT * j)
            c = vec3(rc * ti.cos(DT * j), rc * ti.sin(DT * j), KS * rc)
            d = (p - c).norm() - KS * rc
            if d < best:
                best, idx = d, j
    return best, idx


@ti.func
def scene(p):
    return ti.min(pearls(p)[0], p.z)


march, normal, _, _, visible = make_tracer(scene, steps=260, eps=1e-4, relax=0.9, far=20.0)


@ti.func
def spot(p):
    """The key is a spot: it falls off across the silk."""
    q = p.xy - vec2(0.1, 0.0)
    return ti.exp(-0.3 * q.dot(q))


@ti.func
def window(d):
    """The key is a four-pane window: 1 through glass, 0 on the bars."""
    tx, ty = pt.basis(KEY)
    c = ti.max(d.dot(KEY), 1e-3)
    x, y = ti.abs(d.dot(tx) / c), ti.abs(d.dot(ty) / c)
    return ti.select((ti.max(x, y) < 0.2) & (ti.min(x, y) > 0.007), 1.0, 0.0)


@ti.func
def lights(d, p):
    e = ti.select(d.dot(KEY) > KEY_COS, window(d), 0.0) * KEY_E * spot(p)
    e += ti.select(d.dot(FILL) > FILL_COS, 1.0, 0.0) * FILL_E
    return e + ti.select(d.dot(RIM) > RIM_COS, 1.0, 0.0) * RIM_E


@ti.func
def sky(d):
    return mix(vec3(0.01, 0.011, 0.014), vec3(0.03, 0.033, 0.042), ti.max(d.z, 0.0))


@ti.func
def nee(o, n, axis, cos_max, e, st):
    st, u = pt.rand2(st)
    l = pt.cone(axis, cos_max, u)
    m = ti.select(axis.dot(KEY) > 0.999, window(l), 1.0)
    return st, e * m * (2.0 * (1.0 - cos_max)) * ti.max(n.dot(l), 0.0) * visible(o, l, 20.0)


@ti.func
def direct(p, n, st):
    """Each light sampled once: diffuse radiance over albedo."""
    o = p + n * 4e-4
    st, a = nee(o, n, KEY, KEY_COS, KEY_E * spot(p), st)
    st, b = nee(o, n, FILL, FILL_COS, FILL_E, st)
    st, c = nee(o, n, RIM, RIM_COS, RIM_E, st)
    return st, a + b + c


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    seen_light = 1.0          # camera and mirror bounces see the lights
    for _b in range(5):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            col += thr * (sky(d) + lights(d, ro) * seen_light)
            break
        p = ro + d * t
        n = normal(p)
        wo = -d
        dp, j = pearls(p)
        st, u = pt.rand2(st)
        st, c = pt.rand(st)
        if dp < p.z:
            ci = ti.max(n.dot(wo), 0.0)
            # a glassy coat over nacre: ~400 nm films, different on each pearl
            th = 380.0 + 60.0 * ti.sin(j * 2.7) + 25.0 * ti.sin(3.0 * ti.atan2(n.y, n.x) + j)
            fc = pt.schlick(0.04, ci)
            nac = 0.12 + 0.16 * pt.film(ci, th, 1.6)
            if c < 0.25:
                d, w = pt.ggx(n, wo, 0.03, u)
                thr *= fc * w / 0.25
                seen_light = 1.0
            elif c < 0.6:
                d, w = pt.ggx(n, wo, 0.11, u)
                thr *= (1.0 - fc) * nac * w / 0.35
                seen_light = 1.0
            else:
                body = (1.0 - fc) * (1.0 - nac) * vec3(0.8, 0.76, 0.72) / 0.4
                st, e = direct(p, n, st)
                col += thr * body * e
                thr *= body
                d = pt.cosine(n, u)
                seen_light = 0.0
        else:
            weave = 0.85 + 0.15 * ti.sin(900.0 * p.x) * ti.sin(900.0 * p.y)
            base = vec3(0.03, 0.035, 0.05) * weave
            st, e = direct(p, n, st)
            col += thr * base * e
            thr *= base
            d = pt.cosine(n, u)
            seen_light = 0.0
        ro = p + n * 4e-4
        if thr.max() < 0.01:
            break
    return col
