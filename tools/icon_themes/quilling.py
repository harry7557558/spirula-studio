"""Quilling: the shell's section cut from paper strips stood on edge.

One strip follows r = exp(b t); successive turns are the walls of the
tube, so every turn is the last scaled by exp(2 pi b). Bowed septum strips
cross the tube 13.5 times a turn, staggered half a chamber each whorl.
Strip height and thickness scale with r too, so the paper runs into the
pole without end. Path traced: each chamber is lined in its own pastel,
and the white card between catches the colour the walls bounce.
"""

import math

import taichi as ti

from . import pt
from .common import TAU, Camera, filmic, make_tracer, mix, vec2, vec3

CAM = Camera(dist=4.0, tilt=38.0, azim=-112.0, fov=26.0, target=(0.06, -0.06, 0.0),
             ban_fov=11.0, ban_shift=-0.24, ban_target=(0.04, -0.03, 0.0),
             lens=0.025)
SPP = 1024

BQ = 0.14                      # growth: x2.4 per whorl
CP = 1.0 / math.sqrt(1.0 + BQ * BQ)
DQ = TAU / 13.5                # chamber length, in turn
LAST = -0.9 - TAU              # inner turn angle of the last septum
BOW = 0.3                      # septa dish back toward the apex, in turn
H = 0.21                       # strip height at r = 1
TH = 0.009                     # strip thickness at r = 1

WIN = vec3(-0.75, 0.45, 0.48).normalized()
WIN_COS = math.cos(0.3)
WIN_E = vec3(6.0, 5.6, 5.0)


@ti.func
def band(p):
    """(inner turn angle, fraction across the tube) of the band at p."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    v = (ti.log(ti.max(r, 1e-30)) / BQ - phi) / TAU
    n0 = ti.floor(v)
    return phi + TAU * n0, v - n0


@ti.func
def chamber(th, f):
    """Septum coordinate: integers on the septa."""
    return (th + BOW * ti.sin(math.pi * f)) / DQ


@ti.func
def paper(p):
    """Distance to the strips, measured in the plane, and the strip height."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    th, f = band(p)
    d = 1e9
    for i in ti.static(range(2)):
        t = th + TAU * i
        e = 0.0
        if t <= 0.0:
            e = ti.abs(r - ti.exp(BQ * t)) * CP
        else:
            e = (p.xy - vec2(1.0, 0.0)).norm()
        d = ti.min(d, e)
    if th + TAU <= 0.0:
        u = chamber(th, f)
        j = ti.min(ti.round(u), ti.floor(LAST / DQ))
        d = ti.min(d, ti.abs(u - j) * DQ * r * 0.7)
    return d - 0.5 * TH * r, H * r


@ti.func
def scene(p):
    d, h = paper(p)
    w = ti.max(d, p.z - h)
    return ti.min(w, p.z)


march, normal, _, _, visible = make_tracer(scene, steps=300, eps=4e-5, relax=0.85, far=20.0)


@ti.func
def tint(p):
    """Pastel of the chamber at p, graded along the spiral; 0 outside."""
    th, f = band(p)
    c = vec3(0.0)
    u = ti.min(ti.floor(chamber(th, f)), ti.floor(LAST / DQ))
    if th + TAU <= 0.0:
        c = 0.72 + 0.22 * ti.cos(TAU * (u * 0.045 + vec3(0.0, 0.33, 0.67)))
    return c


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    for bounce in range(6):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            room = mix(vec3(0.5, 0.48, 0.46), vec3(0.62, 0.66, 0.74), ti.max(d.z, 0.0)) * 0.36
            win = ti.select(d.dot(WIN) > WIN_COS and bounce == 0, 1.0, 0.0)
            col += thr * (room + WIN_E * win)
            break
        p = ro + d * t
        n = normal(p)
        a = vec3(0.92, 0.89, 0.84)                       # card
        if p.z > 1e-3:
            c = tint(p + n * 0.02 * ti.sqrt(p.x * p.x + p.y * p.y))
            a = ti.select(c.max() > 0.0, c, vec3(0.95, 0.93, 0.9))
        o = p + n * 2e-4
        st, u = pt.rand2(st)
        l = pt.cone(WIN, WIN_COS, u)
        e = WIN_E * (2.0 * (1.0 - WIN_COS)) * ti.max(n.dot(l), 0.0) * visible(o, l, 20.0)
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
    return filmic(c * 1.05)
