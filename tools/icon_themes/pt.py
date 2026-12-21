"""Monte Carlo helpers for the path-traced themes.

Random numbers are a PCG hash chain seeded from (pixel, sample), so every
render is the same render. A theme threads the state through:
`st, u = rand2(st)`.
"""

import taichi as ti

from .common import TAU, vec2, vec3, vec4


@ti.func
def _pcg(v):
    s = v * ti.u32(747796405) + ti.u32(2891336453)
    w = ((s >> ((s >> ti.u32(28)) + ti.u32(4))) ^ s) * ti.u32(277803737)
    return (w >> ti.u32(22)) ^ w


@ti.func
def seed(x, y, s):
    return _pcg(_pcg(_pcg(ti.cast(x, ti.u32)) ^ ti.cast(y, ti.u32)) ^ ti.cast(s, ti.u32))


@ti.func
def rand(st):
    n = _pcg(st)
    return n, ti.cast(n >> ti.u32(8), ti.f32) * (1.0 / 16777216.0)


@ti.func
def rand2(st):
    a, u = rand(st)
    b, v = rand(a)
    return b, vec2(u, v)


@ti.func
def cell(i, j, layer):
    """Four uniform numbers fixed to integer lattice cell (i, j)."""
    st, a = rand2(seed(ti.cast(i, ti.i32), ti.cast(j, ti.i32), layer))
    _st, b = rand2(st)
    return vec4(a.x, a.y, b.x, b.y)


@ti.func
def basis(n):
    """Two unit tangents completing n (Duff et al. 2017)."""
    sg = ti.select(n.z >= 0.0, 1.0, -1.0)
    a = -1.0 / (sg + n.z)
    b = n.x * n.y * a
    return (vec3(1.0 + sg * n.x * n.x * a, sg * b, -sg * n.x),
            vec3(b, sg + n.y * n.y * a, -n.y))


@ti.func
def around(n, cos_t, phi):
    t, b = basis(n)
    s = ti.sqrt(ti.max(1.0 - cos_t * cos_t, 0.0))
    return (t * (s * ti.cos(phi)) + b * (s * ti.sin(phi)) + n * cos_t).normalized()


@ti.func
def cosine(n, u):
    """Cosine-weighted direction about n."""
    return around(n, ti.sqrt(1.0 - u.x), TAU * u.y)


@ti.func
def cone(axis, cos_max, u):
    """Uniform direction within cos_max of axis: a disc light's NEE."""
    return around(axis, 1.0 - u.x * (1.0 - cos_max), TAU * u.y)


@ti.func
def ggx(n, wo, alpha, u):
    """Microfacet reflection about n for the view wo (toward the eye):
    (direction, weight G (wo.h) / ((n.wo)(n.h))); Fresnel is the caller's."""
    t2 = alpha * alpha * u.x / ti.max(1.0 - u.x, 1e-6)
    h = around(n, 1.0 / ti.sqrt(1.0 + t2), TAU * u.y)
    vh = ti.max(wo.dot(h), 0.0)
    wi = 2.0 * vh * h - wo
    ni, no = wi.dot(n), ti.max(wo.dot(n), 1e-4)
    k = alpha * 0.5
    g = (ni / (ni * (1.0 - k) + k)) * (no / (no * (1.0 - k) + k))
    w = ti.select(ni > 0.0, g * vh / (no * ti.max(n.dot(h), 1e-4)), 0.0)
    return wi, w


@ti.func
def fresnel(ci, eta):
    """Unpolarised dielectric reflectance; ci = cos incidence, eta = n1/n2."""
    s2 = eta * eta * (1.0 - ci * ci)
    f = 1.0
    if s2 < 1.0:
        ct = ti.sqrt(1.0 - s2)
        rs = (eta * ci - ct) / (eta * ci + ct)
        rp = (ci - eta * ct) / (ci + eta * ct)
        f = 0.5 * (rs * rs + rp * rp)
    return f


@ti.func
def schlick(f0, c):
    return f0 + (1.0 - f0) * ti.pow(1.0 - ti.min(ti.max(c, 0.0), 1.0), 5.0)


@ti.func
def film(ci, d, n):
    """Two-beam interference of a film of index n, d nm thick, at R/G/B
    (650/540/450 nm): 1 + cos of the phase between its two faces."""
    ct = ti.sqrt(ti.max(1.0 - (1.0 - ci * ci) / (n * n), 0.0))
    return 1.0 + ti.cos(TAU * 2.0 * n * d * ct / vec3(650.0, 540.0, 450.0))
