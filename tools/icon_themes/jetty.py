"""Jetty: a basalt causeway coiled out into a shallow salt lake, from the air.

The berm follows r = exp(b t) and is k exp(b t) wide, so it narrows into
the pole without end and every whorl is the last scaled by exp(2 pi b).
Its boulders sit on lattices in the berm's own coordinates -- arc length
and offset, both in berm widths -- so they shrink with it; each is seven
planes, jittered by a hash of its cell. Path traced: sun and sky, rippled
brine (n = 1.33) and Beer-Lambert absorption that turns it turquoise.
"""

import math

import taichi as ti

from . import pt
from .common import (TAU, Camera, filmic, make_tracer, mix, refract, smoothstep,
                     vec2, vec3, vec4)

CAM = Camera(dist=4.6, tilt=38.0, azim=-120.0, fov=32.0, target=(0.05, -0.05, 0.0),
             ban_fov=11.0, ban_shift=-0.24, ban_target=(0.0, 0.0, 0.0))
SPP = 512

B, K = 0.17, 0.14              # growth x2.9 a whorl; half-width of the berm
CP = 1.0 / math.sqrt(1.0 + B * B)
FLAT = 0.42                    # berm height over half-width
CORE = 0.75                    # the gravel core's height, of the full berm's
CELLS = (0.85, 0.5)            # boulder lattices, in berm widths
SIG = vec3(9.0, 2.2, 1.3)      # absorption of the brine per unit
ETA = 1.33
SUN = vec3(0.05, 0.85, 0.52).normalized()
SUN_COS = math.cos(0.02)
SUN_E = vec3(1.0, 0.94, 0.85) * 4200.0
T0 = vec3(B, 1.0, 0.0).normalized()      # tangent at the end, which runs ashore
ALONG = math.sqrt(1.0 + B * B) / K       # arc length in berm widths per unit t
ROCK_A = 0.35                  # roughness of the basalt's sheen
SALT = vec3(0.86, 0.85, 0.81)
UP = vec3(0.0, 0.0, 1.0)
BEVEL = [(math.cos(e), math.sin(e)) for e in (0.3, -0.2)]   # sides lean up, down
# waves(): golden-angle directions at rising frequencies
WAVE = [(math.cos(2.39996 * i), math.sin(2.39996 * i), 1.0 + 0.41 * i) for i in range(8)]
GRIT = []
for _i in range(5):
    _k = (math.sin(1.3 * _i + 0.4), math.cos(2.1 * _i), math.sin(0.9 * _i + 2.0))
    _n = math.sqrt(sum(c * c for c in _k))
    GRIT.append((_k[0] / _n, _k[1] / _n, _k[2] / _n, 1.0 + 0.53 * _i))


@ti.func
def frame(p):
    """The nearest whorl: (t, offset across, half-width, distance to the
    smooth berm), and how far p lies beyond the berm's edge, which stays
    continuous where the nearest whorl changes."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    n0 = ti.round((ti.log(ti.max(r, 1e-30)) / B - phi) / TAU)
    best = vec4(0.0, 0.0, 1.0, 1e9)
    edge = 1e9
    for i in ti.static(range(-1, 2)):
        t = phi + TAU * (n0 + i)
        a, ar, rc = 0.0, 0.0, 1.0
        if t > 0.0:
            q = p - vec3(1.0, 0.0, 0.0)
            along = ti.max(q.dot(T0), 0.0)
            v = q - T0 * along
            ar = (v.x - B * v.y) * CP              # signed, outward like the coil
            # behind the start, a rounded cap; its rocks stay the coil's
            a = ti.select(ar >= 0.0, 1.0, -1.0) * ti.sqrt(ar * ar + v.dot(T0) ** 2)
            t = along / (K * ALONG)
        else:
            rc = ti.exp(B * t)
            a = (r - rc) * CP
            ar = a
        w = K * rc
        edge = ti.min(edge, ti.abs(a) - w)
        e = ti.max(ti.abs(a) - 0.3 * w, 0.0)
        d = (ti.sqrt(e * e + (p.z / (FLAT * CORE)) ** 2) - 0.7 * w) * FLAT * CORE * 0.9
        if d < best.w:
            best = vec4(t, ar, w, d)
    return best, edge


@ti.func
def crown(v):
    """Height of the gravel core at offset v, in berm widths."""
    e = ti.max(ti.abs(v) - 0.3, 0.0)
    return FLAT * CORE * ti.sqrt(ti.max(0.49 - e * e, 0.0))


@ti.func
def block(q, e, th, ph):
    """A boulder: a top and six sides, bevelled up and down in turn, at
    distances drifting with sin(ph); q is from its centre, e its half-size."""
    c, s = ti.cos(th), ti.sin(th)
    q = vec3(c * q.x + s * q.y, -s * q.x + c * q.y, q.z) / e
    d = ti.max(q.z - (0.75 + 0.2 * ti.sin(ph)), -q.z - 1.0)
    for k in ti.static(range(6)):
        a = k * TAU / 6.0 + 0.3 * ti.sin(1.7 * ph + 2.1 * k)
        ce, se = ti.static(BEVEL[k % 2])
        n = vec3(ti.cos(a) * ce, ti.sin(a) * ce, se)
        d = ti.max(d, q.dot(n) - (0.82 + 0.16 * ti.sin(2.3 * ph + 1.3 * k)))
    return d * ti.min(e.x, ti.min(e.y, e.z))


@ti.func
def boulders(u, v, h):
    """(distance, tag) of the nearest boulder at (along, across, up), all in
    berm widths. Each lattice's nearest 2 x 2 cells suffice: no boulder
    reaches a whole cell from its own centre."""
    best, tag = 1e9, 0.0
    for L in ti.static(range(len(CELLS))):
        S = CELLS[L]
        i0 = ti.cast(ti.floor(u / S - 0.5), ti.i32)
        j0 = ti.cast(ti.floor(v / S - 0.5), ti.i32)
        for di, dj in ti.static(ti.ndrange(2, 2)):
            i, j = i0 + di, j0 + dj
            hc = pt.cell(i, j, L)
            cu = (i + 0.5 + 0.3 * (hc.x - 0.5)) * S
            cv = (j + 0.5 + 0.3 * (hc.y - 0.5)) * S
            if ti.abs(cv) < 0.85:
                e = vec3(0.36 + 0.14 * hc.z, 0.3 + 0.14 * hc.w, 0.22 + 0.1 * hc.x) * S
                ch = crown(cv) + 0.15 * e.z
                d = block(vec3(u - cu, v - cv, h - ch), e, TAU * hc.w, 9.0 * hc.z + 5.0 * hc.y)
                if d < best:
                    best, tag = d, hc.z
    return best, tag


@ti.func
def berm(p):
    """(distance, tag, half-width), tag < 0 on the gravel core, and the
    distance past the edge."""
    f, edge = frame(p)
    w = f.z
    d, tag = f.w, -1.0
    if d < 0.6 * w:
        db, tg = boulders(f.x * ALONG, f.y / w, p.z / w)
        if db * w < d:
            d, tag = db * w, tg
    else:
        d -= 0.45 * w              # no boulder stands that far off the core
    return d, tag, w, edge


@ti.func
def past(p, edge):
    """Distance beyond the berm's edge in berm widths at p's own radius."""
    return edge / (K * ti.max(ti.sqrt(p.x * p.x + p.y * p.y), 1e-30))


@ti.func
def bed(p, edge):
    """Lake bed: shallow along each whorl, falling to a trough between,
    on the whorl coordinate xi = (ln r / b - phi) / 2 pi, integer on the
    berm; it deepens with r, and past the coil to open water."""
    r = ti.sqrt(p.x * p.x + p.y * p.y)
    phi = ti.atan2(p.y, p.x)
    xi = (ti.log(ti.max(r, 1e-30)) / B - phi) / TAU
    out = smoothstep(0.2, 0.6, xi + smoothstep(0.0, 1.2, phi))
    trough = mix(ti.sin(3.14159265 * xi) ** 2, 1.0, out)
    shelf = smoothstep(1.6, 0.2, past(p, edge))    # along the berm's end too
    return -r * (0.012 + 0.09 * trough * (1.0 - shelf))


@ti.func
def scene(p):
    d, _t, _w, edge = berm(p)
    return ti.min(d, (p.z - bed(p, edge)) * 0.6)


march, normal, _, _, visible = make_tracer(scene, steps=320, eps=1e-4, relax=0.85, far=20.0)


@ti.func
def waves(q, n: ti.template()):
    """n sines in golden-angle directions at rising frequencies: (value
    in about [-1, 1], gradient), a lattice-free mottle."""
    s, g = 0.0, vec2(0.0)
    for i in ti.static(range(n)):
        cx, cy, f = ti.static(WAVE[i])
        k = vec2(cx, cy) * f
        x = k.dot(q) + 1.7 * i
        s += ti.sin(x) / f
        g += k * ti.cos(x) / f
    return s / n ** 0.5, g / n ** 0.5


@ti.func
def grit(n, p, scale, amp):
    """n tilted by the slope of sines over p * scale: rough stone."""
    g = vec3(0.0)
    for i in ti.static(range(len(GRIT))):
        kx, ky, kz, f = ti.static(GRIT[i])
        k = vec3(kx, ky, kz) * (scale * f)
        g += k * ti.cos(k.dot(p) + 2.3 * i) / (scale * f)
    g -= n * g.dot(n)
    return (n - amp * g).normalized()


@ti.func
def wind(p):
    """The brine's roughness: glassy, with patches the breeze has ruffled."""
    m, _g = waves(p.xy * 1.3 + 0.7, 6)
    return 0.025 + 0.06 * smoothstep(0.0, 0.8, m)


@ti.func
def sky(d, seen):
    s = mix(vec3(0.78, 0.82, 0.88), vec3(0.24, 0.42, 0.78), smoothstep(0.0, 0.6, d.z))
    return s * 0.75 + ti.select(d.dot(SUN) > SUN_COS, 1.0, 0.0) * SUN_E * seen


@ti.func
def ggx_eval(n, l, wo, a):
    """GGX reflectance over Fresnel, times n.l: D G / (4 n.wo)."""
    h = (l + wo).normalized()
    a2 = a * a
    nh = ti.max(n.dot(h), 0.0)
    dd = a2 / (math.pi * (nh * nh * (a2 - 1.0) + 1.0) ** 2)
    nl, no = ti.max(n.dot(l), 0.0), ti.max(n.dot(wo), 1e-3)
    k = a * 0.5
    g = (nl / (nl * (1.0 - k) + k)) * (no / (no * (1.0 - k) + k))
    return dd * g / (4.0 * no)


@ti.func
def sunlight(p, ng):
    """(direction, radiance arriving) of the sun at p, bent down through
    the surface if p is under it."""
    l, e, far = SUN, SUN_E * 2.0 * (1.0 - SUN_COS), 20.0
    if p.z < 0.0:
        l = -refract(-SUN, UP, 1.0 / ETA)
        far = -p.z / l.z
        e *= (1.0 - pt.fresnel(SUN.z, 1.0 / ETA)) * ti.exp(-SIG * far)
    vis = 0.0
    if ng.dot(l) > 0.0:
        vis = visible(p + ng * 2e-4, l, far)
    return l, e * vis


@ti.func
def look(p, n):
    """(albedo, shading normal, specular layer) where a path meets the scene."""
    db, tag, w, edge = berm(p)
    alb, ns, spec = vec3(0.0), n, 0.0
    q = p / w
    m, _g = waves(q.xy * 5.0 + 3.0 * tag, 5)
    if db < (p.z - bed(p, edge)) * 0.6:
        hz = p.z / w
        if tag >= 0.0:
            # basalt, each boulder its own shade, salt in a ring at the waterline
            alb = mix(vec3(0.05, 0.047, 0.044), vec3(0.15, 0.13, 0.11), tag)
            ns = grit(n, q, 130.0, 0.12)
            crust = smoothstep(0.6, 0.95, n.z) * smoothstep(0.35, 0.9, m)
            salt = ti.max(smoothstep(0.12, 0.03, hz), 0.6 * crust)
            alb = mix(alb, SALT, salt)
            spec = 1.0 - salt
        else:
            alb = mix(vec3(0.34, 0.31, 0.27), SALT, 0.45 + 0.35 * m)
            ns = grit(n, q, 160.0, 0.25)
    else:
        mb, _gb = waves(p.xy * 16.0, 7)
        salt = smoothstep(0.9, 0.0, past(p, edge) + 0.5 * mb)
        alb = mix(vec3(0.55, 0.5, 0.42), SALT, salt) * (0.9 + 0.1 * mb)
    if ns.dot(n) < 0.3:
        ns = n
    return alb, ns, spec


@ti.func
def pixel(eye, rd, uv, aspect, seed):
    st = seed
    col = vec3(0.0)
    thr = vec3(1.0)
    ro, d = eye, rd
    seen = 1.0
    wet = 0
    for _b in range(7):
        t, hit, dmin = march(ro, d)
        tw = ti.select(ti.abs(d.z) > 1e-6, -ro.z / d.z, -1.0)
        st, c = pt.rand(st)
        st, u = pt.rand2(st)
        if tw > 1e-5 and (hit == 0 or tw < t):
            if wet == 1:
                thr *= ti.exp(-SIG * tw)
            p = ro + d * tw
            n, wa = UP, wind(p)
            if wet == 0:
                f = pt.fresnel(-n.dot(d), 1.0 / ETA)
                l, e = sunlight(p + UP * 1e-4, UP)
                col += thr * f * e * math.pi * ggx_eval(n, l, -d, wa)
                if c < f:
                    d, w = pt.ggx(n, -d, wa, u)
                    thr *= w
                    seen = 0.0
                else:
                    d = refract(d, n, 1.0 / ETA)
                    wet = 1
            else:
                f = pt.fresnel(n.dot(d), ETA)
                if c < f:
                    d = d - 2.0 * n.dot(d) * n
                else:
                    d = refract(d, -n, ETA)
                    wet = 0
            ro = p + d * 1e-4
            continue
        if hit == 0:
            col += thr * sky(d, seen)
            break
        if wet == 1:
            thr *= ti.exp(-SIG * t)
        p = ro + d * t
        n = normal(p)
        wo = -d
        alb, ns, spec = look(p, n)
        l, e = sunlight(p, n)
        fc = pt.schlick(0.04, ns.dot(wo))
        col += thr * e * ((1.0 - fc) * alb * ti.max(ns.dot(l), 0.0)
                          + spec * fc * math.pi * ggx_eval(ns, l, wo, ROCK_A))
        pick = 0.25 * spec
        if c < pick:
            d, w = pt.ggx(ns, wo, ROCK_A, u)
            thr *= spec * fc * w / pick
        else:
            thr *= (1.0 - fc) * alb / (1.0 - pick)
            d = pt.cosine(ns, u)
        if d.dot(n) < 0.0:
            break
        seen = 0.0
        ro = p + n * 2e-4
        if thr.max() < 0.01:
            break
    return col


@ti.func
def finish(c, uv, aspect):
    return filmic(c * 0.8)
