"""Abyss: Spirula as it lives -- coil upright, aperture down, in deep water.

The thin shell lets a share of the light through each wall, so its septa
show inside it. Sunlight comes through a surface whose swell and ripples
(cosines, three of them 120 degrees apart) focus it into beams and a web;
the pattern is constant along the light, so it hangs in the water as
shafts, scattered toward the eye by a Henyey-Greenstein lobe and dimmed
per channel by Beer-Lambert. The photophore at the posterior tip tints the
coil, its light in the water integrated in closed form. b = 0.18, k = 0.3; the
whorls run into the pole without end.
"""

import math

import taichi as ti

from . import pt
from .common import TAU, Camera, Spiral, filmic, make_tracer, mix, smoothstep, vec3

CAM = Camera(dist=5.8, tilt=97.0, azim=-78.0, fov=30.0, target=(0.12, 0.0, 0.05),
             ban_fov=11.0, ban_shift=-0.26, ban_target=(0.1, 0.0, 0.42),
             lens=0.04)
SPP = 1024
CLAMP = 6.0

SP = Spiral(0.18, 0.3, septa=11, wall=0.09)
SUN = vec3(-0.45, -0.1, 0.89).normalized()      # toward the sun
SUN_COS = math.cos(0.06)
SUN_E = vec3(16.0, 15.0, 13.0)                  # irradiance under the surface
ZS = 3.5                                        # height of the surface
SIG_A = vec3(0.3, 0.11, 0.03)                   # water absorption, per unit
SIG_S = 0.03                                    # and scattering
G = 0.5                                         # Henyey-Greenstein asymmetry
WALL_T = 0.35                                   # light a wall passes
PHOTO = vec3(-0.02, -0.3, 0.86)                 # photophore: the posterior tip
PHOTO_E = vec3(0.75, 1.0, 0.3) * 0.4
PHOTO_R = 0.025                                # its radius


@ti.func
def shell(p):
    q = vec3(p.x, -p.z, p.y)          # coil in the xz plane, aperture down
    s = SP.near(q)
    rc = ti.exp(SP.b * s.x)
    solid = ti.sqrt((s.y * SP.cp) ** 2 + s.z * s.z) - SP.k * rc
    return ti.min(s.w, ti.max(SP.chamber(s)[1] - 0.025 * SP.k * rc, solid))


march, normal, _, _, _ = make_tracer(shell, steps=220, eps=1.5e-4, relax=0.9, far=14.0)


@ti.func
def through(o, l, far):
    """Share of light reaching o along l: WALL_T per wall crossed."""
    t = 0.0
    tr = 1.0
    inside = 0
    for _i in range(160):
        d = shell(o + l * t)
        if d < 0.0:
            if inside == 0:
                tr *= WALL_T
                inside = 1
            t += ti.max(-d, 2e-4)
        else:
            inside = 0
            t += ti.max(d * 0.9, 2e-4)
        if t > far or tr < 0.01:
            break
    return tr


@ti.func
def caustic(x):
    """Ripple focus at the surface point above x, fading with depth."""
    depth = ZS - x.z
    s = x + SUN * (depth / SUN.z) - SUN * (ZS / SUN.z)     # 0 above the shell
    a = 0.0
    for i in ti.static(range(3)):
        k = vec3(ti.cos(TAU * i / 3.0 + 0.3), ti.sin(TAU * i / 3.0 + 0.3), 0.0)
        a += ti.cos(7.0 * s.dot(k) + 1.3 * ti.sin(2.1 * s.dot(vec3(-k.y, k.x, 0.0))))
    web = mix(1.0, 0.25 + ti.exp(3.0 * (a / 3.0 - 1.0)) * 3.2, ti.exp(-depth / 9.0))
    # broad beams from the long swell, a few units apart
    b = 0.5 + 0.5 * ti.cos(2.0 * s.x + 0.7 * ti.sin(1.3 * s.y)) * ti.cos(1.6 * s.y + 0.5 * ti.sin(1.1 * s.x))
    return web * (0.05 + 4.5 * ti.pow(b, 4.0))


@ti.func
def sunlight(x):
    depth = ti.max(ZS - x.z, 0.0)
    return SUN_E * ti.exp(-(SIG_A + SIG_S) * depth / SUN.z) * caustic(x)


@ti.func
def water(d):
    """The water itself, seen to infinity: brighter toward the surface."""
    up = smoothstep(-0.6, 1.0, d.z)
    bright = ti.exp(-6.0 * (1.0 - d.dot(SUN)))
    return mix(vec3(0.0, 0.002, 0.009), vec3(0.0, 0.022, 0.08), up) + vec3(0.02, 0.1, 0.16) * bright


@ti.func
def hg(c):
    return (1.0 - G * G) / (4.0 * 3.14159265 * ti.pow(1.0 + G * G - 2.0 * G * c, 1.5))


@ti.func
def glow(o, d, tend):
    """The photophore seen along o + d t, t < tend: its disc, and its light
    scattered by the water -- the closed-form integral of 1/distance^2."""
    tc = (PHOTO - o).dot(d)
    h0 = (o + d * tc - PHOTO).norm()
    h = ti.sqrt(h0 * h0 + PHOTO_R * PHOTO_R)
    halo = PHOTO_E * SIG_S * 4.0 / (4.0 * 3.14159) * (ti.atan2(tend - tc, h) - ti.atan2(-tc, h)) / h
    core = PHOTO_E / (3.14159 * PHOTO_R * PHOTO_R) * smoothstep(PHOTO_R, 0.3 * PHOTO_R, h0)
    return halo + ti.select(tc < tend, core, vec3(0.0))


@ti.func
def snow(o, d, tend):
    """A few lit motes on planes across the view, each in its own cell."""
    c = vec3(0.0)
    for i in ti.static(range(7)):
        y = -2.4 + 0.9 * i
        t = (y - o.y) / d.y
        if t > 0.0 and t < tend:
            x = o + d * t
            cell = ti.floor(vec3(x.x, x.z, 0.0) / 0.55)
            h = ti.sin(cell.x * 127.1 + cell.y * 311.7 + i * 74.7) * 43758.5453
            h = h - ti.floor(h)
            h2 = ti.sin(cell.x * 269.5 + cell.y * 183.3 + i * 21.1) * 43758.5453
            h2 = h2 - ti.floor(h2)
            m = (cell + vec3(0.2 + 0.6 * h, 0.2 + 0.6 * h2, 0.0)) * 0.55
            r = (vec3(x.x, x.z, 0.0) - m).norm()
            if h * 7.3 - ti.floor(h * 7.3) < 0.35:
                c += sunlight(x) * 0.02 * smoothstep(0.012, 0.004, r) * ti.exp(-(SIG_A + SIG_S) * t)
    return c


@ti.func
def light_at(p, n, back, st):
    """Sun and photophore at a wall point; diffuse irradiance over pi,
    taken on the side facing the light (back = 1 for transmission)."""
    st, u = pt.rand2(st)
    l = pt.cone(SUN, SUN_COS, u)
    o = p + n * ti.select(back == 1, -4e-4, 4e-4)
    side = ti.select(back == 1, -1.0, 1.0)
    e = sunlight(p) / 3.14159 * ti.max(side * n.dot(l), 0.0) * through(o, l, 8.0)
    lp = PHOTO - p
    dl = lp.norm()
    lp /= dl
    e += PHOTO_E / 3.14159 * ti.max(side * n.dot(lp), 0.0) / (dl * dl + PHOTO_R * PHOTO_R) * through(o, lp, dl)
    return st, e


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    t, hit, dmin = march(eye, rd)
    tend = ti.select(hit == 1, t, 14.0)
    st, u = pt.rand(st)
    s = u * tend
    x = eye + rd * s
    tr = ti.exp(-(SIG_A + SIG_S) * s)
    col = tr * SIG_S * hg(rd.dot(SUN)) * sunlight(x) * through(x, SUN, 8.0) * tend
    col += glow(eye, rd, tend) + snow(eye, rd, tend)
    t_cam = ti.exp(-(SIG_A + SIG_S) * tend)
    if hit == 0:
        col += water(rd)
    else:
        # thin translucent shell: reflect, scatter through, or pass straight
        ls = vec3(0.0)
        thr = vec3(1.0)
        ro, d = eye + rd * t, rd
        for _b in range(5):
            p = ro
            n = normal(p)
            if n.dot(d) > 0.0:
                n = -n
            st, v = pt.rand2(st)
            st, c = pt.rand(st)
            f = pt.schlick(0.03, -n.dot(d))
            q = vec3(p.x, -p.z, p.y)
            u = SP.chamber(SP.near(q))[0]
            alb = vec3(0.95, 0.9, 0.82) * (1.0 - 0.35 * ti.exp(-(((u - ti.round(u)) / 0.05) ** 2)))
            if c < f:
                d = d - 2.0 * n.dot(d) * n
                ro = p + n * 4e-4
            elif c < f + 0.4:
                st, e = light_at(p, n, 0, st)
                ls += thr * alb * 0.85 * e
                thr *= alb * 0.85
                d = pt.cosine(n, v)
                ro = p + n * 4e-4
            elif c < f + 0.65:
                st, e = light_at(p, n, 1, st)
                ls += thr * alb * 0.85 * e
                thr *= alb * 0.85
                d = pt.cosine(-n, v)
                ro = p - n * 4e-4
            else:
                thr *= vec3(0.95, 0.93, 0.88)
                ro = p - n * 4e-4
            tt, h2, dm2 = march(ro, d)
            thr *= ti.exp(-(SIG_A + SIG_S) * ti.min(tt, 6.0))
            if h2 == 0:
                ls += thr * water(d)
                break
            ro = ro + d * tt
            if thr.max() < 0.01:
                break
        col += t_cam * ls + (1.0 - t_cam) * water(rd)
    return col


@ti.func
def finish(c, uv, aspect):
    x = (uv.x - 0.5) * aspect
    y = uv.y - 0.5
    v = 1.0 - 0.35 * smoothstep(0.3, 1.0, ti.sqrt(x * x + y * y))
    return filmic(c * 0.8 * v)
