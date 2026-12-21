"""Paperweight: a cobalt glass shell cast inside a clear glass dome.

Shell and dome are one glass, one index: the shell has no surface of its
own, only colour -- light keeps exp(-sigma L) of itself over the length L
it spends in the cobalt (Beer-Lambert), so the walls darken where a ray
grazes them and the septa show as fine lines. The dome is a sphere cut
flat; it bends and magnifies the coil, whose whorls (b = 0.2) run into the
pole without end, and focuses the window light into a caustic on the letter.
"""

import math

import taichi as ti

from . import pt
from .common import Camera, Spiral, mix, refract, vec3

CAM = Camera(dist=4.8, tilt=62.0, azim=-100.0, fov=27.0, target=(0.0, -0.1, 0.5),
             ban_fov=10.5, ban_shift=-0.24, ban_target=(0.02, 0.0, 0.5),
             lens=0.02)
SPP = 4096
CLAMP = 8.0

R, ZC = 1.0, 0.28            # dome: sphere about (0, 0, ZC), cut at the desk
IOR = 1.5
C = vec3(0.0, 0.0, ZC)
SP = Spiral(0.2, 0.3, septa=9, wall=0.22)
SC = 0.34                    # spiral units to world
SC_C = vec3(-0.04, 0.0, 0.42)
TILT = math.radians(34.0)    # the coil's plane, leaned toward the eye
SPIN = math.radians(15.0)   # and turned in that plane
COBALT = vec3(26.0, 13.0, 1.4)   # absorption per world unit, at the aperture
FILL = 0.22                  # the tube's core: a paler cobalt
# air bubbles caught in the glass: (centre, radius)
BUBBLES = [((0.55 * math.cos(2.4 * i + 0.5), 0.55 * math.sin(2.4 * i + 0.5) - 0.1,
             0.16 + 0.07 * i), 0.016 + 0.006 * (i % 2)) for i in range(4)]

WIN = vec3(-0.7, 0.45, 0.55).normalized()
WIN_COS = math.cos(0.3)
WIN_E = vec3(13.0, 12.6, 11.7)


@ti.func
def shell(p):
    """World distances to the cobalt walls and septa, and to the tube's
    core, and the whorl's scale there."""
    q = (p - SC_C) / SC
    q = vec3(q.x, q.y * ti.cos(TILT) + q.z * ti.sin(TILT),
             -q.y * ti.sin(TILT) + q.z * ti.cos(TILT))
    q = vec3(q.x * ti.cos(SPIN) - q.y * ti.sin(SPIN), q.x * ti.sin(SPIN) + q.y * ti.cos(SPIN), q.z)
    s = SP.near(q)
    rc = ti.exp(SP.b * s.x)
    solid = ti.sqrt((s.y * SP.cp) ** 2 + s.z * s.z) - SP.k * rc
    sep = ti.max(SP.chamber(s)[1] - 0.03 * SP.k * rc, solid)
    return ti.min(s.w, sep) * SC, solid * SC, rc


@ti.func
def depth(a, d, length):
    """Optical depth through the cobalt along a + d t, 0 < t < length."""
    t = 0.0
    od = 0.0
    for _i in range(300):
        x, core, rc = shell(a + d * t)
        step = ti.min(ti.max(ti.min(ti.abs(x), ti.abs(core)) * 0.9, 6e-4), length - t)
        # denser dye in the smaller whorls keeps them as dark as the large
        dye = ti.select(x < 0.0, 1.0, ti.select(core < 0.0, FILL, 0.0))
        od += step * dye / ti.pow(rc, 0.6)
        t += step
        if t >= length - 1e-5:
            break
    return COBALT * od


@ti.func
def sphere(ro, d, c, r):
    oc = ro - c
    b = oc.dot(d)
    h = b * b - (oc.dot(oc) - r * r)
    t0, t1 = 1e9, 1e9
    if h > 0.0:
        t0, t1 = -b - ti.sqrt(h), -b + ti.sqrt(h)
    return t0, t1


@ti.func
def bubble(ro, d, far):
    """Nearest bubble hit before far: (t, centre, radius)."""
    tb, cb, rb = far, vec3(0.0), 1.0
    for i in ti.static(range(len(BUBBLES))):
        c = vec3(*BUBBLES[i][0])
        t0, _t1 = sphere(ro, d, c, BUBBLES[i][1])
        if t0 > 1e-5 and t0 < tb:
            tb, cb, rb = t0, c, BUBBLES[i][1]
    return tb, cb, rb


@ti.func
def window(d):
    """The window, a 2 x 2 pane, as seen in direction d."""
    t, b = pt.basis(WIN)
    c = ti.max(d.dot(WIN), 1e-3)
    u, v = d.dot(t) / c, d.dot(b) / c
    pane = ti.abs(u) < 0.24 and ti.abs(v) < 0.29 and ti.abs(u) > 0.01 and ti.abs(v) > 0.01
    return ti.select(d.dot(WIN) > WIN_COS and pane, 1.0, 0.0) * WIN_E


@ti.func
def room(d):
    """Warm walls at eye level under a darker ceiling: the glass's edge
    reflections need both."""
    wall = mix(vec3(0.34, 0.29, 0.24), vec3(0.05, 0.045, 0.04), ti.min(ti.max(d.z * 1.8, 0.0), 1.0))
    return wall + vec3(0.6, 0.56, 0.5) * ti.exp(-5.0 * (1.0 - d.dot(WIN)))


@ti.func
def desk(p):
    """A ruled letter, turned a little, on walnut cut along x."""
    a = ti.cos(0.2) * p.x + ti.sin(0.2) * p.y + 0.15
    b = -ti.sin(0.2) * p.x + ti.cos(0.2) * p.y + 0.25
    # rings of a tapering log, sawn through below its axis: cathedral arches
    y = p.y - 0.3 + 0.08 * ti.sin(2.1 * p.x)
    z = 0.35 + 0.12 * p.x + 0.05 * ti.sin(1.3 * p.x + 2.0)
    rr = ti.sqrt(y * y + z * z)
    g = rr * 7.0 + 0.9 * ti.sin(rr * 5.3) + 0.5 * ti.sin(rr * 13.1) + 0.12 * ti.sin(5.0 * p.x + 2.0 * y)
    ring = ti.pow(0.5 + 0.5 * ti.sin(6.2832 * g), 6.0) * (0.6 + 0.4 * ti.sin(rr * 3.1))
    fine = 0.93 + 0.07 * ti.sin(500.0 * (p.y + 0.01 * ti.sin(9.0 * p.x)))
    col = mix(vec3(0.19, 0.095, 0.05), vec3(0.1, 0.045, 0.022), ring) * fine
    if ti.abs(a) < 1.15 and ti.abs(b) < 1.55:
        rule = ti.abs(b / 0.13 - ti.round(b / 0.13))
        col = mix(vec3(0.86, 0.82, 0.72), vec3(0.45, 0.55, 0.7), 0.6 * ti.select(rule < 0.025, 1.0, 0.0))
    return col


@ti.func
def sun(p, st, under):
    """Window light on the desk at p, over albedo. Under the dome it is
    taken straight through the glass -- Fresnel and cobalt, no bending --
    so the shade there is smooth; the window is then not counted again."""
    st, v = pt.rand2(st)
    l = pt.cone(WIN, WIN_COS, v)
    e = window(l) * (2.0 * (1.0 - WIN_COS)) * l.z
    t0, t1 = sphere(p, l, C, R)
    if under == 1:
        n = (p + l * t1 - C) / R
        e *= (1.0 - pt.fresnel(l.dot(n), IOR)) * ti.exp(-depth(p, l, t1))
    elif t0 > 1e-4 and t0 < 1e8 and (p + l * t0).z > 0.0:
        e *= 0.0
    return st, e


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    medium = 0                # 0 air, 1 glass, 2 inside a bubble
    bc, br = vec3(0.0), 1.0
    see_win = 1.0             # no window NEE was taken for this segment
    skip = 0.0                # 1 after the straight-through NEE under the dome
    for _b in range(12):
        st, u = pt.rand2(st)
        st, c = pt.rand(st)
        if medium == 0:
            t0, t1 = sphere(ro, d, C, R)
            tp = ti.select(d.z < 0.0, -ro.z / ti.min(d.z, -1e-6), 1e9)
            if t0 > 1e-4 and t0 < tp:
                p = ro + d * t0
                n = (p - C) / R
                f = pt.fresnel(-n.dot(d), 1.0 / IOR)
                if c < f:
                    d = d - 2.0 * n.dot(d) * n
                    ro = p + n * 1e-4
                else:
                    d = refract(d, n, 1.0 / IOR)
                    ro = p - n * 1e-4
                    medium = 1
                see_win = 1.0 - skip
            elif tp < 1e8:
                p = ro + d * tp
                n = vec3(0.0, 0.0, 1.0)
                f = pt.schlick(0.04, -d.z)
                if c < 0.25:
                    d, w = pt.ggx(n, -d, 0.12, u)
                    thr *= f * w / 0.25
                    see_win, skip = 1.0, 0.0
                else:
                    alb = desk(p) * (1.0 - f) / 0.75
                    st, e = sun(p, st, 0)
                    col += thr * alb * e
                    thr *= alb
                    d = pt.cosine(n, u)
                    see_win, skip = 0.0, 0.0
                ro = p + n * 1e-4
            else:
                col += thr * (room(d) + window(d) * see_win)
                break
        elif medium == 1:
            t0, t1 = sphere(ro, d, C, R)
            tp = ti.select(d.z < 0.0, -ro.z / ti.min(d.z, -1e-6), 1e9)
            tx = ti.min(t1, tp)
            tb, cb, rb = bubble(ro, d, tx)
            thr *= ti.exp(-depth(ro, d, tb)) * vec3(0.985, 0.99, 0.985)
            p = ro + d * tb
            if tb < tx:
                n = (p - cb) / rb
                f = pt.fresnel(-n.dot(d), IOR)
                if c < f:
                    d = d - 2.0 * n.dot(d) * n
                    ro = p + n * 1e-5
                else:
                    d = refract(d, n, IOR)
                    ro = p - n * 1e-5
                    medium, bc, br = 2, cb, rb
                see_win = 1.0 - skip
            elif t1 < tp:
                n = -(p - C) / R
                f = pt.fresnel(-n.dot(d), IOR)
                if c < f:
                    d = d - 2.0 * n.dot(d) * n
                    ro = p + n * 1e-4
                else:
                    d = refract(d, n, IOR)
                    ro = p - n * 1e-4
                    medium = 0
                see_win = 1.0 - skip
            else:
                # the desk seen through the glass base, in optical contact
                alb = desk(p) * 0.9
                st, e = sun(p, st, 1)
                col += thr * alb * e
                thr *= alb
                d = pt.cosine(vec3(0.0, 0.0, 1.0), u)
                ro = vec3(p.x, p.y, 1e-4)
                see_win, skip = 0.0, 1.0
        else:
            _t0, t1 = sphere(ro, d, bc, br)
            p = ro + d * t1
            n = -(p - bc) / br
            f = pt.fresnel(-n.dot(d), 1.0 / IOR)
            if c < f:
                d = d - 2.0 * n.dot(d) * n
                ro = p + n * 1e-5
            else:
                d = refract(d, n, 1.0 / IOR)
                ro = p - n * 1e-5
                medium = 1
        if thr.max() < 0.005:
            break
    return col
