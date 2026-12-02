"""Shared camera, spiral geometry, tracer and output for the icon themes.

A theme is a Camera and a per-pixel function. Plain themes give
`pixel(eye, rd, uv, aspect) -> rgb`, traced at SS x SS samples a pixel.
Path-traced themes set SPP and give `pixel(eye, rd, uv, aspect, seed) ->
linear radiance`; the kernel averages SPP jittered (and, with a lens,
defocused) samples and hands the mean to `finish`. Each pixel is computed
on its own, from a hash of its coordinates: no pass reads another.
"""

import os

import numpy as np
import taichi as ti
from PIL import Image, ImageDraw

try:
    ti.init(arch=ti.gpu, default_fp=ti.f32, offline_cache=True)
except Exception:
    ti.init(arch=ti.cpu, default_fp=ti.f32)

vec2 = ti.types.vector(2, ti.f32)
vec3 = ti.types.vector(3, ti.f32)
vec4 = ti.types.vector(4, ti.f32)
PI = 3.14159265358979
TAU = 2.0 * PI

SIZE = 1024
INSET = 100          # macOS: 824 of artwork inside a 1024 canvas
RADIUS = 185
BAN_W, BAN_H = 1600, 480
BAN_SS = 2            # banner supersampling, on top of a theme's SPP
ICON = 256           # the shipped icon's size


# ---- the spiral -----------------------------------------------------------
class Spiral:
    """Logarithmic-spiral tube: centre line exp(b t) at polar angle t <= 0,
    cross-section k exp(b t), so whorls run into the pole without end and
    each is the last scaled by exp(2 pi b). k < tanh(pi b) leaves a gap
    between whorls. wall > 0 makes it a shell that thick (relative to the
    tube), open at the aperture t = 0 on +x; otherwise a solid, capped tube.
    `septa` chambers a whorl; `bow` is how far each septum dishes back."""

    def __init__(self, b, k, septa=11, wall=0.0, bow=0.38):
        cp = 1.0 / (1.0 + b * b) ** 0.5     # cos of the constant pitch
        dt = TAU / septa
        self.b, self.k, self.cp, self.dt, self.wall = b, k, cp, dt, wall

        @ti.func
        def near(p):
            """Nearest whorl: (t, radial offset, z, distance)."""
            r = ti.sqrt(p.x * p.x + p.y * p.y)
            phi = ti.atan2(p.y, p.x)
            n0 = ti.round((ti.log(ti.max(r, 1e-30)) / b - phi) / TAU)
            best = vec4(0.0, 0.0, 0.0, 1e9)
            for i in ti.static(range(-1, 2)):
                t = phi + TAU * (n0 + i)
                d = 0.0
                dr = 0.0
                if t > 0.0:
                    # past the aperture: its rim, or the end disc
                    q = ti.sqrt(((p.x - 1.0) * cp) ** 2 + p.z * p.z) - k
                    if ti.static(wall > 0.0):
                        a = ti.abs(q + 0.5 * wall * k) - 0.5 * wall * k
                        d = ti.sqrt(ti.max(a, 0.0) ** 2 + p.y * p.y)
                    else:
                        d = ti.sqrt(ti.max(q, 0.0) ** 2 + p.y * p.y) + ti.min(q, 0.0)
                    t = 0.0
                    dr = p.x - 1.0
                else:
                    rc = ti.exp(b * t)
                    dr = r - rc
                    d = ti.sqrt((dr * cp) ** 2 + p.z * p.z) - k * rc
                    if ti.static(wall > 0.0):
                        d = ti.abs(d + 0.5 * wall * k * rc) - 0.5 * wall * k * rc
                if d < best.w:
                    best = vec4(t, dr, p.z, d)
            return best

        @ti.func
        def chamber(s):
            """Septum coordinate u of a near() result -- integers on the
            septa, the last at u = -1 -- and the distance to that septum."""
            r = ti.exp(b * s.x)
            rho = k * r
            l2 = ti.min((s.y * s.y * cp * cp + s.z * s.z) / (rho * rho), 1.0)
            u = s.x / dt + bow * (1.0 - l2)
            j = ti.min(ti.round(u), -1.0)
            return u, ti.abs(u - j) * dt * r / cp * 0.55

        @ti.func
        def frame(t):
            """Centre, unit tangent and outward normal at t; binormal is +z."""
            c, s = ti.cos(t), ti.sin(t)
            out = vec3(c, s, 0.0)
            return ti.exp(b * t) * out, vec3(b * c - s, b * s + c, 0.0) * cp, out

        self.near, self.chamber, self.frame = near, chamber, frame


# ---- tracing helpers ------------------------------------------------------
def make_tracer(sdf, steps=300, eps=4e-4, relax=0.8, far=12.0):
    """march/normal/soft-shadow/AO/visibility closures around one SDF."""

    @ti.func
    def march(ro, rd):
        """(t, hit, closest approach of a miss, for outlines and glow)."""
        t = 0.0
        hit = 0
        dmin = 1e9
        for _ in range(steps):
            d = sdf(ro + rd * t)
            dmin = ti.min(dmin, d)
            if d < eps * (1.0 + t):
                hit = 1
                break
            t += d * relax
            if t > far:
                break
        return t, hit, dmin

    @ti.func
    def normal(p):
        e = 2e-4
        k1, k2 = vec3(1, -1, -1), vec3(-1, -1, 1)
        k3, k4 = vec3(-1, 1, -1), vec3(1, 1, 1)
        return (k1 * sdf(p + k1 * e) + k2 * sdf(p + k2 * e)
                + k3 * sdf(p + k3 * e) + k4 * sdf(p + k4 * e)).normalized()

    @ti.func
    def soft_shadow(ro, rd, k):
        res = 1.0
        t = 0.01
        for _ in range(96):
            h = sdf(ro + rd * t)
            res = ti.min(res, k * h / t)
            t += ti.min(ti.max(h, 0.004), 0.2)
            if res < 0.001 or t > 6.0:
                break
        return ti.max(res, 0.0)

    @ti.func
    def ao(p, n):
        occ = 0.0
        w = 1.0
        for i in range(5):
            h = 0.02 + 0.06 * i
            occ += ti.max(h - sdf(p + n * h), 0.0) * w
            w *= 0.7
        return ti.min(ti.max(1.0 - 2.5 * occ, 0.0), 1.0)

    @ti.func
    def visible(ro, rd, dist):
        """1 if nothing blocks ro + rd t for t < dist, else 0."""
        t = 0.0
        v = 1.0
        for _ in range(steps):
            d = sdf(ro + rd * t)
            if d < eps * (1.0 + t):
                v = 0.0
                break
            t += d * relax
            if t > dist:
                break
        return v

    return march, normal, soft_shadow, ao, visible


@ti.func
def smoothstep(a, b, x):
    t = ti.min(ti.max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


@ti.func
def mix(a, b, t):
    return a + (b - a) * t


@ti.func
def refract(i, n, eta):
    """GLSL refract(); a zero vector on total internal reflection."""
    k = 1.0 - eta * eta * (1.0 - n.dot(i) ** 2)
    r = vec3(0.0)
    if k >= 0.0:
        r = eta * i - (eta * n.dot(i) + ti.sqrt(k)) * n
    return r


@ti.func
def filmic(c):
    """ACES fit (Narkowicz 2015) to display sRGB-ish gamma."""
    x = ti.max(c, 0.0)
    y = x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14)
    return ti.pow(ti.min(ti.max(y, 0.0), 1.0), 1.0 / 2.2)


@ti.func
def default_finish(c, uv, aspect):
    return filmic(c)


# ---- camera and output ----------------------------------------------------
class Camera:
    """Orbit camera: eye at `dist` from `target`, `tilt` from +z, `azim`
    round it. fov is vertical; the banner reuses the orbit closer in.
    lens > 0 is a thin-lens aperture radius focused at `focus` (default:
    the target)."""

    def __init__(self, dist, tilt, azim, fov, target=(0.0, 0.0, 0.0),
                 ban_fov=None, ban_shift=-0.3, ban_target=None, roll=0.0,
                 ban_tilt=None, lens=0.0, focus=None):
        self.dist, self.tilt, self.azim, self.fov = dist, tilt, azim, fov
        self.target = np.array(target, float)
        self.ban_fov = ban_fov if ban_fov is not None else fov * 0.45
        self.ban_shift = ban_shift
        self.ban_target = np.array(ban_target if ban_target is not None else target, float)
        self.roll = roll
        self.ban_tilt = ban_tilt if ban_tilt is not None else tilt
        self.lens, self.focus = lens, focus if focus is not None else dist

    def basis(self, target, banner=False):
        t = np.radians(self.ban_tilt if banner else self.tilt)
        a = np.radians(self.azim)
        eye = target + self.dist * np.array(
            [np.sin(t) * np.cos(a), np.sin(t) * np.sin(a), np.cos(t)])
        fwd = target - eye
        fwd /= np.linalg.norm(fwd)
        right = np.cross(fwd, [0.0, 0.0, 1.0])
        right /= np.linalg.norm(right)
        up = np.cross(right, fwd)
        r = np.radians(self.roll)
        right, up = (np.cos(r) * right + np.sin(r) * up,
                     -np.sin(r) * right + np.cos(r) * up)
        return eye, fwd, right, up


def make_kernel(pixel):
    @ti.kernel
    def render(out: ti.types.ndarray(dtype=vec3, ndim=2), eye: vec3, fwd: vec3,
               right: vec3, up: vec3, tan_half: ti.f32, shift: ti.f32,
               y0: ti.i32, full_h: ti.i32):
        w = out.shape[1]
        aspect = ti.cast(w, ti.f32) / ti.cast(full_h, ti.f32)
        for y, x in out:
            yy = y + y0
            sx = 2.0 * (x + 0.5) / w - 1.0 + shift
            sy = 1.0 - 2.0 * (yy + 0.5) / full_h
            rd = (fwd + right * (sx * tan_half * aspect) + up * (sy * tan_half)).normalized()
            uv = vec2((x + 0.5) / w, (yy + 0.5) / full_h)
            out[y, x] = pixel(eye, rd, uv, aspect)
    return render


def make_pt_kernel(pixel, finish, clamp):
    from . import pt

    @ti.kernel
    def render(acc: ti.types.ndarray(dtype=vec3, ndim=2), eye: vec3, fwd: vec3,
               right: vec3, up: vec3, tan_half: ti.f32, shift: ti.f32,
               lens: ti.f32, focus: ti.f32, s0: ti.i32, n: ti.i32, total: ti.i32):
        h, w = acc.shape[0], acc.shape[1]
        aspect = ti.cast(w, ti.f32) / ti.cast(h, ti.f32)
        for y, x in acc:
            uv = vec2((x + 0.5) / w, (y + 0.5) / h)
            col = vec3(0.0)
            for k in range(n):
                st = pt.seed(x, y, s0 + k)
                st, j = pt.rand2(st)
                sx = 2.0 * (x + j.x) / w - 1.0 + shift
                sy = 1.0 - 2.0 * (y + j.y) / h
                d = fwd + right * (sx * tan_half * aspect) + up * (sy * tan_half)
                ro = eye
                if lens > 0.0:
                    st, l = pt.rand2(st)
                    o = right * ti.cos(TAU * l.x) + up * ti.sin(TAU * l.x)
                    ro = eye + o * lens * ti.sqrt(l.y)
                rd = (eye + d * focus - ro).normalized()
                c = ti.max(pixel(ro, rd, uv, aspect, st), 0.0)    # NaN -> 0 too
                c *= ti.min(1.0, clamp / ti.max(c.max(), 1e-8))     # fireflies
                col += c
            v = acc[y, x] + col
            if s0 + n == total:
                v = finish(v / total, uv, aspect)
            acc[y, x] = v
    return render


def rounded_mask(size):
    """The icon's alpha: the macOS square's corners, at `size` px."""
    s = 4
    m = Image.new("L", (size * s, size * s), 0)
    r = RADIUS / (SIZE - 2 * INSET) * size * s
    ImageDraw.Draw(m).rounded_rectangle([0, 0, size * s - 1, size * s - 1], radius=r, fill=255)
    return m.resize((size, size), Image.LANCZOS)


def view(cam, banner):
    target = cam.ban_target if banner else cam.target
    eye, fwd, right, up = cam.basis(target, banner)
    fov = cam.ban_fov if banner else cam.fov
    return (eye.tolist(), fwd.tolist(), right.tolist(), up.tolist(),
            float(np.tan(np.radians(fov) * 0.5)), cam.ban_shift if banner else 0.0)


def trace(kernel, cam, w, h, ss, banner):
    v = view(cam, banner)
    rgb = np.zeros((h, w, 3), np.float32)
    rows = max(1, (1 << 24) // (w * ss * ss))   # bounded GPU buffer per strip
    for y0 in range(0, h, rows):
        y1 = min(h, y0 + rows)
        buf = ti.ndarray(vec3, ((y1 - y0) * ss, w * ss))
        kernel(buf, *v, y0 * ss, h * ss)
        rgb[y0:y1] = buf.to_numpy().reshape(y1 - y0, ss, w, ss, 3).mean(axis=(1, 3))
    return rgb


def trace_pt(kernel, cam, w, h, spp, banner):
    acc = ti.ndarray(vec3, (h, w))
    acc.fill(0.0)
    # samples go in short launches: this GPU also drives the display
    chunk = max(1, (1 << 21) // (w * h))
    for s0 in range(0, spp, chunk):
        kernel(acc, *view(cam, banner), cam.lens, cam.focus, s0, min(chunk, spp - s0), spp)
    return acc.to_numpy()


def to_image(rgb):
    return Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8))


def render_theme(mod, preview=False):
    """(icon, banner) of one design: the icon ICON px square and rounded,
    cut from the macOS canvas past its inset; the banner BAN_W x BAN_H,
    traced at BAN_SS x BAN_SS a pixel. A preview traces at half size with
    a sixteenth of the samples."""
    spp = getattr(mod, "SPP", 0)
    if spp:
        kernel = make_pt_kernel(mod.pixel, getattr(mod, "finish", default_finish),
                                getattr(mod, "CLAMP", 16.0))
        n = max(4, spp // 16) if preview else spp
        run = lambda w, h, banner: trace_pt(kernel, mod.CAM, w, h, n, banner)
    else:
        kernel = make_kernel(mod.pixel)
        run = lambda w, h, banner: trace(kernel, mod.CAM, w, h, 1 if preview else 4, banner)
    size = SIZE // 2 if preview else SIZE
    inset = INSET * size // SIZE
    icon = to_image(run(size, size, False)).crop((inset, inset, size - inset, size - inset))
    icon = icon.resize((ICON, ICON), Image.LANCZOS).convert("RGBA")
    icon.putalpha(rounded_mask(ICON))
    scale = 0.5 if preview else BAN_SS
    ban = to_image(run(int(BAN_W * scale), int(BAN_H * scale), True))
    return icon, ban.resize((BAN_W, BAN_H), Image.LANCZOS)
