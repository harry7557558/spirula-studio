"""Specimen: a Spirula shell sawn through its coiling plane and stood on edge.

The coil is open -- the tube's radius k exp(b t) stays below the gap
exp(b t) tanh(pi b) between whorls -- so each whorl is its own ring of
chambers, every one the last scaled by exp(2 pi b), on into the pole.
The cut lays open the watch-glass septa and the siphuncle threading them
along the inner margin. Path traced: nacre inside (a thin film, its
thickness drifting along the spiral), polished porcelain on the cut.
"""

import math

import taichi as ti

from . import pt
from .common import (TAU, Camera, Spiral, filmic, make_tracer, smoothstep, vec2,
                     vec3, vec4)

BSP, KSP = 0.17, 0.34          # growth x2.9 a whorl; k < tanh(pi b) = 0.49
WALL = 0.07                    # wall over tube radius
SHELL = Spiral(BSP, KSP, septa=10)
HOLLOW = Spiral(BSP, KSP, septa=10, wall=WALL)
ROT = math.radians(175.0)      # coil turned so the aperture opens down and left
CR, SR = math.cos(ROT), math.sin(ROT)


def _rest():
    """Height of the pole above the floor when the outer whorl rests on it."""
    lo = 0.0
    for i in range(4000):
        t = -TAU * i / 2000.0
        r = math.exp(BSP * t)
        vr = SR * math.cos(t) + CR * math.sin(t)
        vt = CR * math.cos(t) - SR * math.sin(t)
        a, b = KSP * r * math.sqrt(1.0 + BSP * BSP), KSP * r
        lo = min(lo, r * vr - math.sqrt((a * vr) ** 2 + (b * vt) ** 2))
    return -lo


Z0 = _rest()
CAM = Camera(dist=6.0, tilt=76.0, azim=-110.0, fov=28.5, target=(-0.3, 0.13, Z0 + 0.23),
             ban_fov=8.6, ban_shift=-0.3, ban_target=(0.1, 0.0, Z0 - 0.05))
SPP = 1024

KEY = vec3(-0.78, -0.3, 0.55).normalized()
KEY_COS, KEY_E = math.cos(0.16), vec3(24.0, 23.0, 21.0)
FILL = vec3(0.4, -0.85, 0.35).normalized()
FILL_COS, FILL_E = math.cos(0.5), vec3(1.0, 1.05, 1.12)
BACK = vec3(0.25, 0.75, 0.62).normalized()
BACK_COS, BACK_E = math.cos(0.18), vec3(6.0, 6.0, 6.4)
YB, RB = 1.6, 1.4              # backdrop: wall at y = YB, swept into the floor


@ti.func
def local(q):
    """World to shell: the coil plane is the wall-facing plane y = 0."""
    x, z = q.x, q.z - Z0
    return vec3(CR * x + SR * z, -SR * x + CR * z, q.y)


@ti.func
def shell(q):
    """(distance, solid near() result) of the sawn shell."""
    p = local(q)
    s = vec4(0.0)
    d = ti.max(p.norm() - 1.45, -p.z)           # bound: skip the coil when far
    if d < 0.05:
        s = SHELL.near(p)
        r = ti.exp(BSP * s.x)
        rho = KSP * r
        u, dsep = SHELL.chamber(s)
        d = ti.abs(s.w + 0.5 * WALL * rho) - 0.5 * WALL * rho
        if s.x > -1e-6:
            d = HOLLOW.near(p).w                 # the open aperture's rim
        d = ti.min(d, ti.max(dsep - 0.012 * r, s.w))                      # septa
        sy = s.y * SHELL.cp + 0.6 * rho
        siph = ti.abs(ti.sqrt(sy * sy + s.z * s.z) - 0.1 * rho) - 0.018 * rho
        d = ti.min(d, ti.max(ti.max(siph, s.w), (u + 1.0) * SHELL.dt * r))
        d = ti.max(d, -p.z)
    return d, s


@ti.func
def backdrop(q):
    qq = RB - vec2(YB - q.y, q.z)
    return RB - ti.max(qq, 0.0).norm() - ti.min(qq.max(), 0.0)


@ti.func
def scene(q):
    return ti.min(shell(q)[0], backdrop(q))


march, normal, _, _, visible = make_tracer(scene, steps=360, eps=5e-5, relax=0.85, far=30.0)


@ti.func
def lights(d):
    e = ti.select(d.dot(KEY) > KEY_COS, 1.0, 0.0) * KEY_E
    e += ti.select(d.dot(FILL) > FILL_COS, 1.0, 0.0) * FILL_E
    return e + ti.select(d.dot(BACK) > BACK_COS, 1.0, 0.0) * BACK_E


@ti.func
def nee(o, n, wo, axis, cos_max, e, rough, st):
    """One light, one sample: (diffuse, glossy) radiance per unit albedo."""
    st, u = pt.rand2(st)
    l = pt.cone(axis, cos_max, u)
    nl = n.dot(l)
    le = e * (2.0 * (1.0 - cos_max)) * visible(o, l, 30.0) * ti.select(nl > 0.0, 1.0, 0.0)
    h = (l + wo).normalized()
    a2 = rough * rough
    dh = a2 / (math.pi * ((n.dot(h) ** 2) * (a2 - 1.0) + 1.0) ** 2)
    no = ti.max(n.dot(wo), 1e-4)
    k = rough * 0.5
    g = (nl / (nl * (1.0 - k) + k)) * (no / (no * (1.0 - k) + k))
    return st, le * nl, le * math.pi * dh * g / (4.0 * no)


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    seen = 1.0                # only camera rays see the lights; bounces use NEE
    for _b in range(4):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            col += thr * (vec3(0.1, 0.1, 0.11) + lights(d) * seen)
            break
        p = ro + d * t
        n = normal(p)
        wo = -d
        ci = ti.max(n.dot(wo), 0.0)
        ds, s = shell(p)
        gloss, rough, body, tint = 0.0, 0.3, vec3(0.36, 0.47, 0.5), vec3(1.0)
        if ds < backdrop(p):
            pl = local(p)
            rho = KSP * ti.exp(BSP * s.x)
            inner = SHELL.near(local(p + n * 0.25 * WALL * rho)).w < 0.0
            if pl.z < 2e-4:
                # the polished cut
                gloss, rough, body = 0.5, 0.05, vec3(0.93, 0.9, 0.84)
            elif inner:
                th = 300.0 + 40.0 * ti.sin(0.7 * s.x) + 15.0 * ti.sin(SHELL.chamber(s)[0] * 2.1)
                gloss, rough = 0.6, 0.1
                body = vec3(0.72, 0.7, 0.7) * (0.9 + 0.05 * pt.film(ci, th, 1.6))
                tint = 0.65 + 0.35 * pt.film(ci, th, 1.6)
            else:
                suture = smoothstep(0.03, 0.0, SHELL.chamber(s)[1] / ti.exp(BSP * s.x))
                gloss, rough, body = 0.2, 0.35, vec3(0.9, 0.86, 0.78) * (1.0 - 0.22 * suture)
        fc = pt.schlick(0.04, ci)
        spec = ti.min(fc + 0.3 * gloss, 1.0) * tint
        o = p + n * 2e-4
        st, a1, b1 = nee(o, n, wo, KEY, KEY_COS, KEY_E, rough, st)
        st, a2, b2 = nee(o, n, wo, FILL, FILL_COS, FILL_E, rough, st)
        st, a3, b3 = nee(o, n, wo, BACK, BACK_COS, BACK_E, rough, st)
        col += thr * ((1.0 - fc) * body * (a1 + a2 + a3)
                      + ti.select(gloss > 0.0, spec, vec3(0.0)) * (b1 + b2 + b3))
        st, u = pt.rand2(st)
        st, c = pt.rand(st)
        if c < gloss:
            d, w = pt.ggx(n, wo, rough, u)
            thr *= spec * w / gloss
        else:
            thr *= (1.0 - fc) * body / (1.0 - gloss)
            d = pt.cosine(n, u)
        seen = 0.0
        ro = o
        if thr.max() < 0.02:
            break
    return col


@ti.func
def finish(c, uv, aspect):
    return filmic(c * 0.85)
