"""Ribbon: a weathering-steel band, coiled on end on a stone plinth.

The band rises out of the stone and winds inward without end along
r = exp(b t). Its cross-section is a flat strip that turns as it goes,
by an angle proportional to t -- half a turn a whorl -- so it shows face,
then edge, then face again, in the same rhythm on every whorl. Width and
thickness scale with r: every whorl is the last, shrunk by exp(2 pi b).
Path traced under a clear afternoon sky.
"""

import math

import taichi as ti

from . import pt
from .common import PI, TAU, Camera, filmic, make_tracer, mix, smoothstep, vec2, vec3

CAM = Camera(dist=4.6, tilt=103.0, azim=-64.0, fov=30.0, target=(-0.1, 0.0, -0.16),
             ban_fov=12.0, ban_shift=-0.25, ban_target=(-0.1, 0.0, -0.02),
             lens=0.02)
SPP = 512

BR = 0.22                         # growth: x4 per whorl
CPR = 1.0 / math.sqrt(1.0 + BR * BR)
WIDTH, THICK = 0.36, 0.02         # strip half-sizes over r
TWIST = 0.5                       # strip angle per radian of t
TOP = -0.74                       # plinth top; the band's end is set into it
GROUND = TOP - 0.62

SUN = vec3(0.85, -0.3, 0.45).normalized()
SUN_COS = math.cos(0.03)
SUN_E = vec3(3.4, 3.0, 2.5)       # irradiance


@ti.func
def local(p):
    """World to coil frame: the coil stands in the xz plane, its end at the
    lower left, where it rises out of the stone at 45 degrees."""
    return vec3(-0.7071 * (p.x + p.z), 0.7071 * (p.x - p.z), -p.y)


@ti.func
def strip(r, z, t):
    """(distance, across-coordinate) to the strip of whorl angle t."""
    rc = ti.exp(BR * t)
    a = (r - rc) * CPR
    th = TWIST * t
    su = a * ti.cos(th) + z * ti.sin(th)
    sv = -a * ti.sin(th) + z * ti.cos(th)
    q = vec2(ti.abs(su) - WIDTH * rc, ti.abs(sv) - THICK * rc)
    e = 0.6 * THICK * rc
    return ti.min(q.max(), 0.0) + ti.max(q + e, 0.0).norm() - e, su / (WIDTH * rc)


@ti.func
def band(p):
    """(distance, t, across) of the nearest whorl."""
    q = local(p)
    r = ti.sqrt(q.x * q.x + q.y * q.y)
    phi = ti.atan2(q.y, q.x)
    n0 = ti.round((ti.log(ti.max(r, 1e-30)) / BR - phi) / TAU)
    best = vec3(1e9, 0.0, 0.0)
    for i in ti.static(range(-1, 2)):
        t = phi + TAU * (n0 + i)
        d, s = strip(r, q.z, ti.min(t, 0.0))
        if t > 0.0:
            # past the end: the cut face in the plane y = 0
            d = ti.sqrt(ti.max(strip(q.x, q.z, 0.0)[0], 0.0) ** 2 + q.y * q.y)
        if d < best.x:
            best = vec3(d, ti.min(t, 0.0), s)
    return best


@ti.func
def plinth(p):
    q = ti.abs(p - vec3(-0.78, 0.0, TOP - 0.5)) - vec3(0.36, 0.3, 0.5)
    return ti.min(q.max(), 0.0) + ti.max(q, 0.0).norm() - 0.01


@ti.func
def scene(p):
    return ti.min(ti.min(band(p).x, plinth(p)), p.z - GROUND)


march, normal, _, _, visible = make_tracer(scene, steps=300, eps=1e-4, relax=0.85, far=60.0)


@ti.func
def sky(d, see_sun):
    h = ti.max(d.z, 0.0)
    col = mix(vec3(0.66, 0.8, 1.0), vec3(0.05, 0.2, 0.7), ti.pow(h, 0.35))
    # fair-weather cloud: sine ridges projected on a flat cloud deck
    x, y = 0.5 * d.x / (h + 0.05), 0.5 * d.y / (h + 0.05)
    c = 0.5 + 0.3 * ti.sin(1.7 * x + 0.9 * ti.sin(1.3 * y)) + 0.2 * ti.sin(2.9 * y - 1.1 * x + ti.sin(2.3 * x))
    cl = smoothstep(0.5, 0.8, c) * smoothstep(0.0, 0.12, h) * smoothstep(0.75, 0.25, h)
    col = mix(col, mix(vec3(0.75, 0.78, 0.85), vec3(1.15, 1.12, 1.08), smoothstep(0.55, 0.9, c)), 0.85 * cl)
    sd = d.dot(SUN)
    col += vec3(1.0, 0.85, 0.6) * 0.25 * ti.exp(-40.0 * (1.0 - sd))
    sun = SUN_E / (TAU * (1.0 - SUN_COS))
    return col * 0.9 + ti.select(sd > SUN_COS, see_sun, 0.0) * sun


@ti.func
def rust(p, s):
    """Weathering steel: mottled orange-brown, run-off streaks down it."""
    m = (0.5 * ti.sin(7.0 * p.x + 2.0 * ti.sin(5.0 * p.z + 1.0))
         + 0.3 * ti.sin(17.0 * p.z + 3.0 * ti.sin(13.0 * p.x))
         + 0.2 * ti.sin(37.0 * p.x + 29.0 * p.y + 4.0 * ti.sin(23.0 * p.z)))
    streak = ti.sin(140.0 * p.x + 3.0 * ti.sin(9.0 * p.z))
    base = mix(vec3(0.3, 0.11, 0.045), vec3(0.46, 0.19, 0.07), 0.5 + 0.35 * m + 0.1 * streak)
    return base * (0.9 + 0.1 * ti.sin(s * 9.0))


@ti.func
def ggx_brdf(n, wo, wi, a):
    """GGX D G / (4 n.wi n.wo), Fresnel left out, as pt.ggx samples it."""
    h = (wo + wi).normalized()
    nh = ti.max(n.dot(h), 0.0)
    dd = a * a / (PI * (nh * nh * (a * a - 1.0) + 1.0) ** 2)
    ni, no = ti.max(n.dot(wi), 1e-4), ti.max(n.dot(wo), 1e-4)
    k = a * 0.5
    return dd / ((ni * (1.0 - k) + k) * (no * (1.0 - k) + k) * 4.0)


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    see_sun = 1.0
    for _b in range(4):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            col += thr * sky(d, see_sun)
            break
        p = ro + d * t
        n = normal(p)
        wo = -d
        bd = band(p)
        st, u = pt.rand2(st)
        st, c = pt.rand(st)
        alb = vec3(0.0)
        rough = 1.0
        f0 = 0.04
        if bd.x < plinth(p) and bd.x < p.z - GROUND:
            alb, rough, f0 = rust(p, bd.z), 0.55, 0.025
        elif plinth(p) < p.z - GROUND:
            # honed limestone, darker toward the lawn
            alb, rough = vec3(0.44, 0.42, 0.39) * (0.8 + 0.2 * smoothstep(GROUND, TOP, p.z)), 0.6
        else:
            # mown lawn: stripes of light and dark green
            stripe = 0.8 + 0.2 * ti.sin(p.x * 3.0 + 0.3 * p.y)
            alb = vec3(0.09, 0.17, 0.05) * stripe
        ci = ti.max(n.dot(wo), 0.0)
        fc = pt.schlick(f0, ci)
        # the sun only by NEE, through both lobes: no sun fireflies
        st, v = pt.rand2(st)
        l = pt.cone(SUN, SUN_COS, v)
        nl = ti.max(n.dot(l), 0.0)
        spec = ti.select(rough < 1.0, fc * ggx_brdf(n, wo, l, rough), 0.0)
        col += thr * (alb * (1.0 - fc) / PI + spec) * SUN_E * nl * visible(p + n * 3e-4, l, 60.0)
        if rough < 1.0 and c < 0.3:
            d, w = pt.ggx(n, wo, rough, u)
            thr *= fc * w / 0.3
        else:
            thr *= alb * (1.0 - fc) / ti.select(rough < 1.0, 0.7, 1.0)
            d = pt.cosine(n, u)
        see_sun = 0.0
        ro = p + n * 3e-4
        if thr.max() < 0.01:
            break
    return col


@ti.func
def finish(c, uv, aspect):
    return filmic(c * 1.1)
