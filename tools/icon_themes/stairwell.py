"""Stairwell: looking down a stair that winds into the earth forever.

Step j turns j D about the axis at scale g = exp(b j D): its tread is at
height c g and spans radii 0.45 g to g. Height and radius both grow by
exp(2 pi b) a turn, so the wall is a cone, the treads trace a conical
spiral, and every turn is the turn above scaled about the apex -- the
stair narrows and descends without end into the pole. Path traced: sun
through the opening above, the rest plaster bounce light.
"""

import math

import taichi as ti

from . import pt
from .common import TAU, Camera, filmic, make_tracer, mix, vec3

CAM = Camera(dist=2.7, tilt=7.0, azim=-100.0, fov=56.0, target=(0.0, 0.0, 0.0),
             ban_fov=26.0, ban_shift=-0.25, ban_target=(0.0, 0.0, 0.0))
SPP = 1024

BW = 0.11                      # growth: x2 per turn
DS = TAU / 20.0                # one step every DS of turn
C = 1.35                       # tread height over wall radius
RIN = 0.45                     # open well, over wall radius
TAU_S = 0.11                   # slab depth under a tread
TOP = 2.55                     # the well opens to the sky here
TH_TOP = math.log(TOP / C) / BW    # the last step's turn

SUN = vec3(0.55, 0.38, 0.74).normalized()
SUN_COS = math.cos(0.012)
SUN_E = vec3(2.6, 2.2, 1.65) / (2.0 * (1.0 - SUN_COS))


@ti.func
def box(dr, da, dz):
    m = ti.max(dr, ti.max(da, dz))
    return ti.sqrt(ti.max(dr, 0.0) ** 2 + ti.max(da, 0.0) ** 2 + ti.max(dz, 0.0) ** 2) + ti.min(m, 0.0)


@ti.func
def stair(p):
    """(distance, part): part 0 the steps, 1 the parapet, 2 the wall."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    tz = ti.log(ti.max(p.z, 1e-30) / C) / BW
    n0 = ti.round((tz - phi) / TAU)
    best, part = 1e9, 0
    for i in ti.static(range(-1, 2)):
        th = phi + TAU * (n0 + i)
        j0 = ti.floor(th / DS)
        for dj in ti.static(range(-1, 2)):
            j = ti.min(j0 + dj, ti.floor(TH_TOP / DS))
            g = ti.exp(BW * DS * j)
            dz = ti.max(p.z - C * g, C * g * (1.0 - TAU_S) - p.z)
            da = ti.max(DS * j - th, th - DS * (j + 1.0)) * r
            d = box(ti.max(RIN * g - r, r - 1.02 * g), da, dz)
            if d < best:
                best, part = d, 0
        # parapet: a smooth band on the inner edge, rising with the stair
        g = ti.exp(BW * th)
        dr = ti.abs(r - (RIN + 0.02) * g) - 0.02 * g
        d = box(dr, (th - TH_TOP) * r, ti.max(p.z - (C + 0.16) * g, (C - TAU_S) * g - p.z))
        if d < best:
            best, part = d, 1
    # the wall: everything outside the cone r = z / C, up to the opening
    w = ti.max((p.z / C - r) / ti.sqrt(1.0 + 1.0 / (C * C)), p.z - TOP)
    if w < best:
        best, part = w, 2
    return best, part


@ti.func
def scene(p):
    return stair(p)[0]


march, normal, _, _, visible = make_tracer(scene, steps=320, eps=6e-5, relax=0.8, far=12.0)


@ti.func
def sky(d):
    return mix(vec3(0.9, 0.95, 1.05), vec3(0.35, 0.55, 0.95), ti.max(d.z, 0.0)) * 0.35


@ti.func
def albedo(p, n, part):
    col = vec3(0.86, 0.83, 0.78)                      # lime plaster
    if part == 0 and n.z > 0.7:
        # terracotta treads, each tile a slightly different fire
        r = ti.sqrt(p.x * p.x + p.y * p.y)
        j = ti.floor(ti.atan2(p.y, p.x) / DS + 0.5 * ti.log(r) / BW)
        col = vec3(0.62, 0.3, 0.17) * (0.9 + 0.1 * ti.sin(j * 12.9898))
    elif part == 2:
        # coursed stone: rings and joints in log-radius, so they scale too
        lz = ti.log(ti.max(p.z, 1e-30)) / (BW * DS)
        joint = ti.min(ti.abs(lz - ti.round(lz)), 1.0)
        col *= 0.92 + 0.08 * ti.min(joint * 8.0, 1.0)
    return col


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    for bounce in range(6):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            sun = ti.select(d.dot(SUN) > SUN_COS and bounce == 0, 1.0, 0.0)
            col += thr * (sky(d) + SUN_E * sun)
            break
        p = ro + d * t
        n = normal(p)
        part = stair(p)[1]
        a = albedo(p, n, part)
        o = p + n * 3e-4
        st, u = pt.rand2(st)
        l = pt.cone(SUN, SUN_COS, u)
        e = SUN_E * (2.0 * (1.0 - SUN_COS)) * ti.max(n.dot(l), 0.0) * visible(o, l, 12.0)
        col += thr * a * e
        thr *= a
        st, v = pt.rand2(st)
        d = pt.cosine(n, v)
        ro = o
        if thr.max() < 0.02:
            break
    return col


@ti.func
def finish(c, uv, aspect):
    return filmic(c * 1.0)
