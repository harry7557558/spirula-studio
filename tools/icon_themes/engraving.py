"""Engraving: a naturalist's copperplate of an uncoiled spire, seen apex-on.

The coil also descends: its centre line is exp(b t) (cos t, sin t, -T),
so every whorl sits on one cone, each the last scaled by exp(2 pi b) about
the apex. The whorls run into the apex without end. Hatching is the
shading: lines follow the tube's own coordinates (round it by psi, along
it by chamber), a line's width is how dark the surface is lit, and the
sutures are the septa where they meet the wall.
"""

import math

import taichi as ti

from .common import TAU, Camera, make_tracer, mix, smoothstep, vec3, vec4

CAM = Camera(dist=6.0, tilt=21.0, azim=-60.0, fov=27.0, target=(0.05, -0.1, -1.1),
             ban_fov=8.0, ban_shift=-0.25, ban_target=(0.0, -0.05, -0.5), ban_tilt=24.0)

B, K, T = 0.1, 0.27, 1.8       # growth x1.9 a whorl; tube; descent per radius
WALL = 0.14                    # shell thickness over the tube radius
DT = TAU / 9.0                 # chamber length in polar angle
SQ = math.sqrt(1.0 + T * T)
CPH = 1.0 / math.sqrt(1.0 + B * B * (1.0 + T * T))   # pitch: meridian -> 3D distance
KEY = vec3(-0.55, 0.35, 0.76).normalized()
GROUND = -T - K                # it stands on its last whorl
PAPER = vec3(0.925, 0.885, 0.795)
INK = vec3(0.17, 0.12, 0.085)


@ti.func
def near(p):
    """Nearest whorl: (t, radial offset, axial offset, distance)."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    z = -p.z
    tt = ti.log(ti.max((r + T * z) / SQ, 1e-30) / SQ) / B
    n0 = ti.round((tt - phi) / TAU)
    best = vec4(0.0, 0.0, 0.0, 1e9)
    for i in ti.static(range(-1, 2)):
        t = phi + TAU * (n0 + i)
        d, dr, dz = 0.0, 0.0, 0.0
        if t > 0.0:
            # past the aperture: its cut face, an annulus in the plane y = 0
            q = ti.sqrt((p.x - 1.0) ** 2 + (z - T) ** 2) - K
            a = ti.abs(q + 0.5 * WALL * K) - 0.5 * WALL * K
            d = ti.sqrt(ti.max(a, 0.0) ** 2 + p.y * p.y)
            t, dr, dz = 0.0, p.x - 1.0, z - T
        else:
            rc = ti.exp(B * t)
            dr, dz = r - rc, z - T * rc
            d = (ti.sqrt(dr * dr + dz * dz) - K * rc) * CPH
            d = ti.abs(d + 0.5 * WALL * K * rc) - 0.5 * WALL * K * rc
        if d < best.w:
            best = vec4(t, dr, dz, d)
    return best


@ti.func
def shell(p):
    return ti.min(near(p).w, p.z - GROUND)


march, normal, soft_shadow, ao, _ = make_tracer(shell, steps=400, eps=1.5e-4, relax=0.8)


@ti.func
def line(x, width):
    """Ink coverage of a line every unit of x, `width` of a period wide."""
    f = ti.abs(x - ti.round(x))
    return smoothstep(width * 0.5 + 0.06, width * 0.5 - 0.06, f)


@ti.func
def paper(uv, aspect):
    x = (uv.x - 0.5) * aspect
    y = uv.y - 0.5
    return PAPER - vec3(0.0, 0.025, 0.06) * smoothstep(0.2, 1.2, ti.sqrt(x * x + y * y))


@ti.func
def pixel(eye, rd, uv, aspect):
    t, hit, dmin = march(eye, rd)
    ink = 0.0
    p = eye + rd * t
    if hit == 1 and p.z - GROUND < near(p).w:
        # the cast shadow, hatched level across the plate
        sh = soft_shadow(p + vec3(0.0, 0.0, 0.003), KEY, 10.0)
        ink = line((0.866 * p.y - 0.5 * p.x) * 70.0, (1.0 - sh) * 0.3) * smoothstep(0.1, 0.3, 1.0 - sh) * 0.6
    elif hit == 1:
        n = normal(p)
        s = near(p)
        rho = K * ti.exp(B * s.x)
        l = ti.sqrt(s.y * s.y + s.z * s.z)
        inner = smoothstep(0.97, 0.9, l / rho)       # the inside of the wall
        sh = soft_shadow(p + n * 0.003, KEY, 14.0)
        lum = (0.5 + 0.5 * n.dot(KEY)) * (0.3 + 0.7 * sh) * (0.55 + 0.45 * ao(p, n))
        dark = mix(1.0 - lum, 0.9, inner)
        psi = ti.atan2(s.z, s.y)
        u = s.x / DT + 0.38 * (1.0 - ti.min(l * l / (rho * rho), 1.0))
        a = line(psi / TAU * 56.0, ti.min(dark * 0.95, 0.9))
        c = line(u * 6.0, ti.min(ti.max(dark - 0.55, 0.0) * 1.2, 0.45))
        sut = line(u, 0.08) * (1.0 - inner) * 0.7
        rim = smoothstep(0.3, 0.16, ti.abs(n.dot(rd)))
        ink = ti.max(ti.max(ti.max(a, c), sut * 0.9), rim)
        # where the lines pass below a pixel apart, print their tone instead
        ink = mix(ti.max(dark, rim) * 0.85, ink, smoothstep(0.8, 1.8, TAU * rho / 56.0 / (6e-4 * t)))
    else:
        ink = smoothstep(0.012, 0.005, dmin)
    return mix(paper(uv, aspect), INK, ink * 0.92)
