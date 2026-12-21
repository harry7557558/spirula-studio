"""Armillary: a brass wire model of the spiral, on a turned walnut stand.

Rings mark the septa, eight wires run along the tube surface and a spine
follows the centre line exp(b t); every wire is as thick as its whorl is
large, so the model is self-similar and winds into the pole without end.
Equal steps in t space the rings, so the gaps grow by exp(b dt) ring to
ring. Path traced: GGX brass under a desk lamp in a dim study, with
the cool fill of a mullioned window.
"""

import math

import taichi as ti

from . import pt
from .common import PI, TAU, Camera, make_tracer, mix, smoothstep, vec2, vec3

CAM = Camera(dist=5.0, tilt=79.0, azim=-90.0, fov=30.0, target=(0.1, 0.0, -0.17),
             ban_fov=11.5, ban_shift=-0.25, ban_target=(0.1, 0.0, -0.05),
             lens=0.04)
SPP = 1536

BA, KA = 0.16, 0.32
CPA = 1.0 / math.sqrt(1.0 + BA * BA)
DTA = TAU / 12.0                  # septa per whorl: 12
NW = 8.0                          # wires along the tube
ALPHA, GAMMA = math.radians(18.0), math.radians(20.0)
LY = vec3(0.0, math.sin(ALPHA), math.cos(ALPHA))
LZ = vec3(0.0, -math.cos(ALPHA), math.sin(ALPHA))
CG, SG = math.cos(GAMMA), math.sin(GAMMA)
ROD = vec3(0.118, -0.23, -0.708)  # lowest point of the spine: the support
BASE_Z = -1.45
TABLE_Z = BASE_Z - 0.13
WALL_Y = 1.7
BOUND = vec3(0.25, -0.03, -0.19)   # centre of the model's bounding sphere

LAMP = vec3(-1.5, -2.4, 2.3)      # a shaded desk lamp, aimed at the model
LAMP_R = 0.55
LAMP_L = vec3(42.0, 31.0, 19.0)   # radiance
AXIS = (vec3(0.2, 0.0, -0.5) - LAMP).normalized()
SPOT_OUT, SPOT_IN = math.cos(0.42), math.cos(0.22)
WIN = vec3(-0.95, -0.1, 0.3).normalized()
WIN_COS = math.cos(0.3)
WIN_E = vec3(0.7, 0.9, 1.2)       # a cool window fill from the left
BRASS = vec3(0.92, 0.72, 0.38)


@ti.func
def local(p):
    x, y = p.x, p.dot(LY)
    return vec3(CG * x + SG * y, -SG * x + CG * y, p.dot(LZ))


@ti.func
def model(p):
    """(distance, part): 0 spine, 1 ring, 2 wire."""
    q = local(p)
    r = ti.sqrt(q.x * q.x + q.y * q.y)
    phi = ti.atan2(q.y, q.x)
    n0 = ti.round((ti.log(ti.max(r, 1e-30)) / BA - phi) / TAU)
    best, part = 1e9, 0.0
    for i in ti.static(range(-1, 2)):
        t = phi + TAU * (n0 + i)
        tc = ti.min(t, 0.0)
        rc = ti.exp(BA * tc)
        rho = KA * rc
        # cross-section coordinates; past the end, also how far beyond it
        a = ti.select(t > 0.0, q.x - 1.0, r - rc) * CPA
        z = q.z
        past = ti.select(t > 0.0, q.y, 0.0)
        l = ti.sqrt(a * a + z * z)
        spine = ti.sqrt(l * l + past * past) - 0.07 * rho
        j = ti.min(ti.round(tc / DTA), 0.0)
        s = ti.select(t > 0.0, past, (tc - j * DTA) * rc / CPA)
        ring = ti.sqrt(s * s + (l - rho) ** 2) - 0.05 * rho
        psi = ti.round(ti.atan2(z, a) * NW / TAU) * TAU / NW
        wire = ti.sqrt((a - rho * ti.cos(psi)) ** 2 + (z - rho * ti.sin(psi)) ** 2 + past * past) - 0.035 * rho
        if spine < best:
            best, part = spine, 0.0
        if ring < best:
            best, part = ring, 1.0
        if wire < best:
            best, part = wire, 2.0
    return best, part


@ti.func
def stand(p):
    """(distance, is brass): a rod on a turned walnut foot."""
    q = p - ROD
    rod = ti.max(ti.sqrt(q.x * q.x + q.y * q.y) - 0.024, ti.max(q.z, BASE_Z - p.z))
    c = vec2(p.x - ROD.x, p.y - ROD.y).norm()
    # foot: a disc with a cove, its profile a quarter sine
    h = p.z - (TABLE_Z + 0.13 * ti.sin(0.5 * PI * ti.min(ti.max((0.42 - c) / 0.12, 0.0), 1.0)))
    foot = ti.max(ti.max(h, c - 0.42), TABLE_Z - p.z) * 0.7
    return ti.min(rod, foot), ti.select(rod < foot, 1.0, 0.0)


@ti.func
def scene(p):
    # the wire model only near its bounding sphere: most rays never reach it
    b = (p - BOUND).norm() - 1.25
    m = ti.select(b > 0.05, b, 0.0)
    if b <= 0.05:
        m = model(p)[0]
    return ti.min(ti.min(m, stand(p)[0]), ti.min(p.z - TABLE_Z, WALL_Y - p.y))


march, normal, _, _, visible = make_tracer(scene, steps=260, eps=1.2e-4, relax=0.9, far=40.0)


@ti.func
def window(d):
    """Four panes: light from WIN, minus its glazing bars."""
    t1 = vec3(-WIN.y, WIN.x, 0.0).normalized()
    t2 = WIN.cross(t1)
    u, v = d.dot(t1) / 0.3, d.dot(t2) / 0.3
    bars = ti.select(ti.min(ti.abs(u), ti.abs(v)) < 0.05, 0.0, 1.0)
    return ti.select(d.dot(WIN) > WIN_COS, bars, 0.0)


@ti.func
def spot(p):
    """The lamp's shade: a soft-edged cone about AXIS."""
    return smoothstep(SPOT_OUT, SPOT_IN, (p - LAMP).normalized().dot(AXIS))


@ti.func
def room(d):
    """The rest of the study, nearly dark."""
    return mix(vec3(0.01, 0.008, 0.006), vec3(0.07, 0.055, 0.04), smoothstep(-0.3, 0.4, d.z))


@ti.func
def lamp_hit(ro, d):
    """Radiance of the lamp bulb if the ray meets it."""
    oc = ro - LAMP
    h = oc.dot(d) ** 2 - oc.dot(oc) + LAMP_R * LAMP_R
    return ti.select(h > 0.0 and oc.dot(d) < 0.0, LAMP_L, vec3(0.0))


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
def lamp_nee(p, n, st):
    """(state, direction, irradiance n.l-weighted) of one lamp sample."""
    w = LAMP - p
    dist = w.norm()
    cm = ti.sqrt(ti.max(1.0 - (LAMP_R / dist) ** 2, 0.0))
    st, u = pt.rand2(st)
    l = pt.cone(w / dist, cm, u)
    vis = visible(p + n * 3e-4, l, dist - LAMP_R)
    return st, l, LAMP_L * TAU * (1.0 - cm) * ti.max(n.dot(l), 0.0) * spot(p) * vis


@ti.func
def direct(p, n, st):
    """Lamp and window, one sample each: diffuse radiance over albedo."""
    o = p + n * 3e-4
    st, l, e = lamp_nee(p, n, st)
    e /= PI
    st, v = pt.rand2(st)
    m = pt.cone(WIN, WIN_COS, v)
    e += WIN_E / PI * window(m) * ti.max(n.dot(m), 0.0) * visible(o, m, 40.0)
    return st, e


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    see = 1.0
    diffuse = 0.0        # lights seen past a diffuse bounce are NEE's: no caustics
    eye_ray = 1.0        # the lamp is always NEE's, but for the eye
    for _b in range(5):
        t, hit, dmin = march(ro, d)
        if hit == 0:
            col += thr * (room(d) + lamp_hit(ro, d) * eye_ray + WIN_E / (TAU * (1.0 - WIN_COS)) * window(d) * see)
            break
        p = ro + d * t
        n = normal(p)
        wo = -d
        st, u = pt.rand2(st)
        dm, part = model(p)
        ds, brass_rod = stand(p)
        dt = p.z - TABLE_Z
        if dm < ds and dm < dt and dm < WALL_Y - p.y or (ds < dt and brass_rod > 0.5 and ds < WALL_Y - p.y):
            # brass, the spine a little darker with handling
            f0 = BRASS * ti.select(part < 0.5, 0.9, 1.0)
            f = f0 + (1.0 - f0) * ti.pow(1.0 - ti.max(n.dot(wo), 0.0), 5.0)
            a = ti.select(part < 0.5, 0.22, 0.14)
            st, l, e = lamp_nee(p, n, st)
            col += thr * f * ggx_brdf(n, wo, l, a) * e
            d, w = pt.ggx(n, wo, a, u)
            thr *= f * w
            see = 1.0 - diffuse
        else:
            alb = vec3(0.0)
            gloss = 0.0
            if ds < dt and ds < WALL_Y - p.y:
                # walnut end grain: rings about the turning axis
                c = vec2(p.x - ROD.x, p.y - ROD.y).norm()
                g = 0.5 + 0.5 * ti.sin(60.0 * c + 3.0 * ti.sin(9.0 * p.x))
                alb, gloss = mix(vec3(0.09, 0.05, 0.03), vec3(0.16, 0.09, 0.05), g), 0.3
            elif dt < WALL_Y - p.y:
                g = 0.5 + 0.5 * ti.sin(16.0 * p.y + 3.0 * ti.sin(1.5 * p.x + 2.0 * p.y))
                alb, gloss = mix(vec3(0.06, 0.035, 0.02), vec3(0.11, 0.065, 0.035), g), 0.6
            else:
                # the far wall: dark green plaster
                alb = vec3(0.05, 0.075, 0.065)
            fc = pt.schlick(0.04, ti.max(n.dot(wo), 0.0)) * gloss * 4.0
            st, c = pt.rand(st)
            if c < fc:
                d, w = pt.ggx(n, wo, 0.18, u)
                thr *= w
                see = 1.0 - diffuse
            else:
                st, e = direct(p, n, st)
                col += thr * alb * e
                thr *= alb
                d = pt.cosine(n, u)
                see = 0.0
                diffuse = 1.0
        ro = p + n * 2e-4
        eye_ray = 0.0
        if thr.max() < 0.005:
            break
    return col
