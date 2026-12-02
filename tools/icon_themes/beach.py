"""Beach: a Spirula shell washed up in the swash at golden hour.

The shell is a hollow logarithmic-spiral tube -- centre line exp(b t),
radius k exp(b t) -- open at the aperture, chambered by dished septa, and
with no first whorl: it runs into the pole without end. Its thin wall is
translucent, so each septum shows through as a soft band. It stands on
its aperture in the last film of a wave, which mirrors the sky by
Fresnel's law; landward the sand is wet, then dry and wind-rippled.
Path traced; the wall both reflects and transmits light diffusely.
"""

import math

import taichi as ti

from . import pt
from .common import PI, TAU, Camera, Spiral, filmic, make_tracer, mix, smoothstep, vec3

CAM = Camera(dist=4.6, tilt=82.0, azim=-90.0, fov=31.0, target=(-0.1, 0.0, 0.62),
             ban_fov=12.0, ban_shift=-0.25, ban_target=(-0.05, 0.0, 0.7), ban_tilt=85.5,
             lens=0.035)
SPP = 768

WALL = 0.12                        # shell wall over tube radius
SOLID = Spiral(0.17, 0.25, septa=10)
HOLLOW = Spiral(0.17, 0.25, septa=10, wall=WALL)
BETA = math.radians(50.0)          # coil plane tipped up off the sand...
GAMMA = math.radians(-140.0)       # ...resting on its aperture
SB, CB = math.sin(BETA), math.cos(BETA)
SG, CG = math.sin(GAMMA), math.cos(GAMMA)
CENTRE = vec3(0.0, 0.0, 0.66)

SUN = vec3(-0.85, -0.38, 0.15).normalized()    # low, front left
SUN_COS = math.cos(0.025)
SUN_E = vec3(9.5, 5.6, 2.4)
WL = 0.0                           # still-water level


@ti.func
def local(p):
    q = p - CENTRE
    y = q.y * CB + q.z * SB
    return vec3(CG * q.x + SG * y, -SG * q.x + CG * y, -q.y * SB + q.z * CB)


@ti.func
def shell(p):
    """(distance, nearest-whorl record of the solid tube)."""
    q = local(p)
    s = SOLID.near(q)
    d = HOLLOW.near(q).w
    w = 0.5 * WALL * SOLID.k * ti.exp(SOLID.b * s.x)
    return ti.min(d, ti.max(SOLID.chamber(s)[1] - w, s.w)), s


@ti.func
def shore(p):
    """Distance seaward from the swash line, which runs in lobes."""
    return p.y + 0.45 * p.x + 0.85 + 0.12 * ti.sin(1.4 * p.x + 0.5) + 0.06 * ti.sin(3.3 * p.x)


@ti.func
def sand_h(p):
    """The beach steepens landward, shelves gently under the film, then
    drops away under the sea."""
    w = shore(p)
    return -0.05 * w - 0.07 * ti.min(w, 0.0) - 0.12 * ti.max(w - 6.0, 0.0)


@ti.func
def ground(p):
    return p.z - ti.max(sand_h(p), WL)


@ti.func
def scene(p):
    return ti.min(shell(p)[0], ground(p))


march, normal, _, _, visible = make_tracer(scene, steps=320, eps=1e-4, relax=0.9, far=80.0)


@ti.func
def sky(d, see_sun):
    """Golden hour: the sun low on the left, its glow over the sea."""
    h = ti.max(d.z, 0.0)
    sd = d.dot(SUN)
    col = mix(vec3(1.5, 0.86, 0.42), vec3(0.34, 0.54, 0.95), smoothstep(0.02, 0.4, h))
    col += vec3(1.4, 0.72, 0.28) * (2.2 * ti.exp(-10.0 * (1.0 - sd)) + 0.7 * ti.exp(-2.0 * (1.0 - sd)))
    sun = SUN_E / (TAU * (1.0 - SUN_COS))
    return col * 0.42 + ti.select(sd > SUN_COS, see_sun, 0.0) * sun


@ti.func
def dune(x, y):
    """Wind-ripple height: crests across the sun that wander along their
    length, their wavelength drifting a little."""
    s = 0.94 * y - 0.33 * x                  # along the crests
    k = 30.0 * (1.0 + 0.1 * ti.sin(0.9 * x + 0.4 * y))
    ph = k * (x + 0.35 * y) + 2.2 * ti.sin(1.7 * s + 0.5) + 1.1 * ti.sin(3.1 * s + 0.8 * x)
    return ph, 0.0013 * ti.sin(ph + 0.4 * ti.sin(ph))


@ti.func
def wind(p):
    """(phase, height gradient) of the ripples, by central differences."""
    e = 2e-3
    ph = dune(p.x, p.y)[0]
    gx = dune(p.x + e, p.y)[1] - dune(p.x - e, p.y)[1]
    gy = dune(p.x, p.y + e)[1] - dune(p.x, p.y - e)[1]
    return ph, vec3(gx, gy, 0.0) / (2.0 * e)


@ti.func
def foam(p, w):
    """A thin bright line at the swash edge with lace trailing seaward,
    and the surf breaking far out."""
    u, v = 0.8 * p.x + 0.6 * p.y, 0.6 * p.x - 0.8 * p.y
    l1 = ti.sin(23.7 * u + 3.1 * ti.sin(7.3 * v)) * ti.sin(17.9 * v + 2.7 * ti.sin(5.9 * u))
    l2 = ti.sin(31.3 * p.x + 2.3 * ti.sin(9.1 * p.y)) * ti.sin(13.7 * p.y - 4.1 * ti.sin(3.7 * p.x))
    lace = smoothstep(0.25, 0.6, 0.5 * (l1 + l2) + 0.35) * smoothstep(0.24, 0.02, w) * smoothstep(-0.01, 0.03, w)
    edge = smoothstep(0.028, 0.0, ti.abs(w - 0.01))
    surf = w - 22.0 - 1.5 * ti.sin(0.15 * p.x + 1.0)
    streak = 0.7 + 0.3 * ti.sin(9.0 * p.x + 2.0 * ti.sin(1.7 * p.y))
    return ti.max(ti.max(edge, 0.8 * lace), smoothstep(3.0, 0.0, ti.abs(surf)) * streak)


@ti.func
def ripple(p):
    """Wavelets on the water, as a normal tilt."""
    a = 1.9 * p.x + 0.6 * ti.sin(0.8 * p.y) + 2.6 * p.y
    b = 5.0 * p.y + 1.3 * ti.sin(1.7 * p.x)
    return vec3(0.04 * ti.cos(a), 0.03 * ti.cos(a) + 0.03 * ti.cos(b), 0.0)


@ti.func
def nee(p, n, alb_r, alb_t, st):
    """Sun through a wall that reflects alb_r and transmits alb_t."""
    st, v = pt.rand2(st)
    l = pt.cone(SUN, SUN_COS, v)
    c = n.dot(l)
    o = p + ti.select(c > 0.0, n, -n) * 3e-4
    f = ti.select(c > 0.0, alb_r, alb_t)
    return st, f * SUN_E / PI * ti.abs(c) * visible(o, l, 80.0)


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    see_sun = 1.0
    for _b in range(5):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            col += thr * sky(d, see_sun)
            break
        p = ro + d * t
        n = normal(p)
        wo = -d
        st, u = pt.rand2(st)
        st, c = pt.rand(st)
        ds, s = shell(p)
        if ds < ground(p):
            uu = SOLID.chamber(s)[0]
            f = ti.abs(uu - ti.round(uu))
            rc = ti.exp(SOLID.b * s.x)
            outer = ti.select(s.w > -0.5 * WALL * SOLID.k * rc, 1.0, 0.0)
            # each septum seen through the wall, its suture, broad growth bands
            through = ti.exp(-(f / 0.13) ** 2) * outer
            sut = smoothstep(0.035, 0.0, f) * outer
            band = 0.94 + 0.06 * ti.sin(3.0 * s.x + 1.5 * ti.sin(1.3 * s.x))
            alb = vec3(0.92, 0.88, 0.8) * band
            alb = mix(alb, vec3(0.78, 0.66, 0.54), 0.42 * through + 0.35 * sut)
            fc = pt.schlick(0.04, ti.max(n.dot(wo), 0.0))
            nn = n
            if c < 0.15:
                d, w = pt.ggx(n, wo, 0.22, u)
                thr *= fc * w / 0.15
                see_sun = 1.0
            else:
                # light through the wall comes out warmer
                ar, at = alb * 0.62 * (1.0 - fc), alb * vec3(0.4, 0.33, 0.25) * (1.0 - fc)
                st, e = nee(p, n, ar, at, st)
                col += thr * e / 0.85
                st, c2 = pt.rand(st)
                if c2 >= 0.62:
                    nn = -n
                thr *= ti.select(c2 < 0.62, ar / 0.62, at / 0.38) / 0.85
                d = pt.cosine(nn, u)
                see_sun = 0.0
            ro = p + nn * 3e-4
        else:
            w = shore(p)
            hs = sand_h(p)
            fo = foam(p, w)
            if hs < WL:
                # the film and the sea: a mirror over sand, deepening to teal
                nw = (vec3(0.0, 0.0, 1.0) + ripple(p) * (0.5 + 0.5 * smoothstep(0.0, 6.0, w))).normalized()
                fr = pt.fresnel(ti.max(nw.dot(wo), 0.0), 1.0 / 1.33) * (1.0 - fo)
                pf = ti.min(ti.max(fr, 0.08), 0.9)
                if c < pf:
                    d, wt = pt.ggx(nw, wo, 0.02, u)
                    thr *= fr * wt / pf
                    see_sun = 1.0
                else:
                    alb = mix(vec3(0.36, 0.27, 0.18), vec3(0.03, 0.09, 0.1), smoothstep(0.0, 0.5, WL - hs))
                    alb = mix(alb, vec3(0.9, 0.88, 0.84), fo)
                    body = alb * (1.0 - fr) / (1.0 - pf)
                    st, e = nee(p, n, body, vec3(0.0), st)
                    col += thr * e
                    thr *= body
                    d = pt.cosine(n, u)
                    see_sun = 0.0
            else:
                # wet sand darkens toward the water; dry sand is wind-rippled
                wet = smoothstep(0.07, 0.01, hs)
                ph, g = wind(p)
                ns = (n - g * (1.0 - wet)).normalized()
                trough = 0.97 + 0.03 * ti.sin(ph + 0.4 * ti.sin(ph))
                alb = mix(vec3(0.8, 0.64, 0.44) * mix(trough, 1.0, wet), vec3(0.4, 0.3, 0.2), wet)
                alb = mix(alb, vec3(0.9, 0.88, 0.84), fo)
                fs = pt.schlick(0.03, ti.max(ns.dot(wo), 0.0)) * wet
                if c < 0.25 * wet:
                    d, wt = pt.ggx(ns, wo, 0.3, u)
                    thr *= fs * wt / (0.25 * wet)
                    see_sun = 1.0
                else:
                    body = alb * (1.0 - fs) / (1.0 - 0.25 * wet)
                    st, e = nee(p, ns, body, vec3(0.0), st)
                    col += thr * e
                    thr *= body
                    d = pt.cosine(ns, u)
                    see_sun = 0.0
            ro = p + n * 3e-4
        if thr.max() < 0.01:
            break
    return col


@ti.func
def finish(c, uv, aspect):
    return filmic(c * 1.25)
