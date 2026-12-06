# SPDX-License-Identifier: GPL-3.0-or-later
"""
Spirula Camera Import
=====================

Imports the camera animation of a Spirula Studio render project
(``autosave.json``, format ``spirula-render``) into Blender as a real,
editable camera animation.

What the source stores
----------------------
Per key: ``time``, ``position``, ``rotation`` (camera-to-world quaternion,
``w x y z``), optionally ``look_at`` + ``roll``, optionally ``lens``
(``focal`` normalised so that ``lens_mm = 36 * focal``) and optionally
``hold``.  The whole move runs on one shared curve parameter ``u`` -- the key
time, or the arc length when ``constant_speed`` is on -- and every channel is
a cubic through the keys on that parameter:

* ``spline``      C2 cubic Hermite; the slopes come from a tridiagonal (or,
                  for a loop with no stop, cyclic) system.  ``ease`` with
                  ``loop == false`` clamps the first and last slope to zero,
                  so the move starts and ends at rest.
* ``catmull_rom`` C1 and local; ``tension`` 0 is loose, 1 stops at every key.
                  A monotone cap (3x the slower chord, faded by the turn
                  cosine) keeps a doubling-back path from overshooting.
* ``linear``      straight lines, with the end segments eased when ``ease``.

Rotation is a cubic on the four quaternion components followed by a
normalisation -- *not* slerp (except for ``linear``).  Keys are brought onto
one side of the double cover first, so the curve always turns the short way.
Focal length is interpolated in ``log`` space, so zooming is geometric.

Why Bezier keys reproduce it exactly
------------------------------------
A cubic Blender F-curve whose handles sit on the line through the key is the
same polynomial as the cubic Hermite: place the handles at ``t +- du/3`` and
``v +- m*du/3`` and the Bezier's x stays linear in the parameter, which is
exactly the Hermite form.

Where a cubic cannot express the source (``constant_speed`` time warp,
``linear`` rotation which is slerp, ``look_at`` keys, duplicate key times,
geometric interpolation of the focal length) the affected channels are baked
per frame instead, and the report says so.

Lens mapping: Blender ``lens = 36 * focal`` with ``sensor_width = 36`` and
``sensor_fit = 'HORIZONTAL'`` gives ``angle_x = 2*atan(0.5/focal)``, which is
Spirula's ``lens_fov`` exactly.  Orthographic is ``ortho_scale =
ortho_distance / focal``.

Scene scale
-----------
A model that arrives at the wrong size is rescaled with ``object.scale = s``,
which multiplies every vertex about the object's origin -- the world origin.
The camera gets the same similarity so the framing is unchanged:
``position *= s``, rotation untouched (a uniform scale does not turn
anything), focal untouched (the field of view does not change).  A cubic
stays the same polynomial under that scaling, so the keys remain exact.
Clip start/end are scaled with it, otherwise a 1000x scene falls outside the
camera's default 0.1..100 clip range.
"""

import bisect
import json
import math
from typing import List, Sequence, Tuple

import bpy
from bpy.props import (
    BoolProperty,
    EnumProperty,
    FloatProperty,
    IntProperty,
    PointerProperty,
    StringProperty,
)
from bpy.types import Operator, Panel, PropertyGroup

bl_info = {
    "name": "Spirula Camera Import",
    "author": "DSH",
    "version": (1, 0, 0),
    "blender": (3, 6, 0),
    "location": "3D Viewport > Sidebar (N) > Spirula",
    "description": "Import a Spirula Studio render project's camera animation (autosave.json)",
    "category": "Import-Export",
}


# ===========================================================================
# 1. Small maths
# ===========================================================================

def _clamp(x, lo, hi):
    return lo if x < lo else (hi if x > hi else x)


def _norm3(v):
    return math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])


def _dot3(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross3(a, b):
    return [a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0]]


def _normalize3_inplace(v):
    n = _norm3(v)
    if n <= 1e-300:
        return False
    for i in range(3):
        v[i] /= n
    return True


def _normalize4(q):
    n = math.sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3])
    if n <= 1e-300:
        return [1.0, 0.0, 0.0, 0.0]
    return [q[0] / n, q[1] / n, q[2] / n, q[3] / n]


def quat_mul(a, b):
    return [
        a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
        a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
        a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1],
        a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0],
    ]


def quat_to_matrix3(q):
    w, x, y, z = q
    return [
        [1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
        [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
        [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)],
    ]


def quat_from_matrix3(R):
    m00, m01, m02 = R[0]
    m10, m11, m12 = R[1]
    m20, m21, m22 = R[2]
    tr = m00 + m11 + m22
    if tr > 0.0:
        s = math.sqrt(tr + 1.0) * 2.0
        w, x, y, z = 0.25 * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s
    elif m00 > m11 and m00 > m22:
        s = math.sqrt(max(1.0 + m00 - m11 - m22, 1e-300)) * 2.0
        w, x, y, z = (m21 - m12) / s, 0.25 * s, (m01 + m10) / s, (m02 + m20) / s
    elif m11 > m22:
        s = math.sqrt(max(1.0 + m11 - m00 - m22, 1e-300)) * 2.0
        w, x, y, z = (m02 - m20) / s, (m01 + m10) / s, 0.25 * s, (m12 + m21) / s
    else:
        s = math.sqrt(max(1.0 + m22 - m00 - m11, 1e-300)) * 2.0
        w, x, y, z = (m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, 0.25 * s
    return _normalize4([w, x, y, z])


def quat_from_columns(x, y, z):
    """Quaternion (w, x, y, z) of the rotation whose matrix columns are x, y, z."""
    return quat_from_matrix3([[x[0], y[0], z[0]],
                              [x[1], y[1], z[1]],
                              [x[2], y[2], z[2]]])


def slerp(a, b, u):
    d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]
    sgn = -1.0 if d < 0.0 else 1.0
    d = abs(d)
    ka, kb = 1.0 - u, u
    if d < 0.9999:
        th = math.acos(_clamp(d, -1.0, 1.0))
        s = math.sin(th)
        ka = math.sin((1.0 - u) * th) / s
        kb = math.sin(u * th) / s
    return _normalize4([ka * a[k] + kb * sgn * b[k] for k in range(4)])


def hermite(p0, p1, m0, m1, u):
    u2 = u * u
    u3 = u2 * u
    return ((2 * u3 - 3 * u2 + 1) * p0 + (u3 - 2 * u2 + u) * m0 +
            (-2 * u3 + 3 * u2) * p1 + (u3 - u2) * m1)


def smoothstep(u):
    return u * u * (3.0 - 2.0 * u)


def aim_rotation(pos, target, up, roll):
    f = [target[0] - pos[0], target[1] - pos[1], target[2] - pos[2]]
    if not _normalize3_inplace(f):
        return [1.0, 0.0, 0.0, 0.0]
    u = [up[0], up[1], up[2]]
    if not _normalize3_inplace(u):
        u = [0.0, 0.0, 1.0]
    x = _cross3(f, u)
    if not _normalize3_inplace(x):
        x = _cross3(f, [0.0, 1.0, 0.0])
        if not _normalize3_inplace(x):
            x = [1.0, 0.0, 0.0]
    y = _cross3(x, f)
    a = math.radians(roll)
    c, s = math.cos(a), math.sin(a)
    xr = [c * x[k] + s * y[k] for k in range(3)]
    yr = [-s * x[k] + c * y[k] for k in range(3)]
    return quat_from_columns(xr, yr, [-f[0], -f[1], -f[2]])


# ===========================================================================
# 2. Project file
# ===========================================================================

DEFAULT_FOCAL = 0.8660254          # 60 deg horizontal FOV
PROJECTIONS = ("perspective", "fisheye", "equisolid", "equirect", "orthographic")
CURVES = ("spline", "catmull_rom", "linear")


class Lens:
    __slots__ = ("projection", "focal", "ortho_distance", "tier", "dist")

    def __init__(self, projection="perspective", focal=DEFAULT_FOCAL,
                 ortho_distance=1.0, tier=0, dist=None):
        self.projection = projection
        self.focal = focal
        self.ortho_distance = ortho_distance
        self.tier = tier
        self.dist = list(dist) if dist else [0.0] * 8

    def copy(self):
        return Lens(self.projection, self.focal, self.ortho_distance,
                    self.tier, self.dist)


class Key:
    __slots__ = ("time", "pos", "rot", "aim", "target", "roll",
                 "own_lens", "lens", "hold")

    def __init__(self):
        self.time = 0.0
        self.pos = [0.0, 0.0, 0.0]
        self.rot = [1.0, 0.0, 0.0, 0.0]
        self.aim = False
        self.target = [0.0, 0.0, 0.0]
        self.roll = 0.0
        self.own_lens = False
        self.lens = Lens()
        self.hold = False


class Motion:
    __slots__ = ("curve", "ease", "constant_speed", "loop", "tension")

    def __init__(self):
        self.curve = "spline"
        self.ease = True
        self.constant_speed = False
        self.loop = False
        self.tension = 0.0


class Project:
    def __init__(self):
        self.up = [0.0, 0.0, 1.0]
        self.end = 0.0
        self.width = 1920
        self.height = 1080
        self.fps = 30.0
        self.motion = Motion()
        self.keys: List[Key] = []
        self.placement = None
        self.warnings: List[str] = []

    def looped(self):
        return self.motion.loop

    def duration(self):
        if not self.keys:
            return 0.0
        t = self.keys[-1].time
        if not self.looped():
            return t
        if self.end > t + 1e-6:
            return self.end
        spacing = (t - self.keys[0].time) / float(len(self.keys) - 1)
        return t + max(spacing, 0.1)

    def lens_at(self, i):
        """The lens of key i, inheriting the nearest key that owns one."""
        if not self.keys:
            return Lens()
        n = len(self.keys)
        i = int(_clamp(i, 0, n - 1))
        a = i
        while a > 0 and not self.keys[a].own_lens:
            a -= 1
        la = self.keys[a].lens
        if a == i:
            return la.copy()
        b = i + 1
        while b < n and not self.keys[b].own_lens:
            b += 1
        if b < n:
            tb = self.keys[b].time
        elif self.looped():
            b = 0
            tb = self.duration()
        else:
            return la.copy()
        lb = self.keys[b].lens
        if lb.projection != la.projection:
            return la.copy()
        ta = self.keys[a].time
        span = tb - ta
        w = _clamp((self.keys[i].time - ta) / span, 0.0, 1.0) if span > 1e-9 else 0.0
        out = la.copy()
        fa = math.log(max(la.focal, 1e-6))
        fb = math.log(max(lb.focal, 1e-6))
        out.focal = math.exp(fa + (fb - fa) * w)
        da = math.log(max(la.ortho_distance, 1e-12))
        db = math.log(max(lb.ortho_distance, 1e-12))
        out.ortho_distance = math.exp(da + (db - da) * w)
        if la.tier == lb.tier:
            out.dist = [la.dist[d] + (lb.dist[d] - la.dist[d]) * w for d in range(8)]
        return out


def _num(d, key, default):
    try:
        v = float(d.get(key, default))
    except (TypeError, ValueError):
        return default
    return v if math.isfinite(v) else default


def _vec(d, key, n, default):
    v = d.get(key)
    if not isinstance(v, (list, tuple)) or len(v) < n:
        return list(default)
    out = []
    for i in range(n):
        try:
            out.append(float(v[i]))
        except (TypeError, ValueError):
            return list(default)
    return out


def read_lens(d):
    proj = d.get("projection", "perspective")
    if proj not in PROJECTIONS:
        proj = "perspective"
    l = Lens(projection=proj)
    l.focal = max(_num(d, "focal", l.focal), 1e-4)
    l.ortho_distance = max(_num(d, "ortho_distance", 1.0), 1e-12)
    l.tier = int(_clamp(_num(d, "distortion", 0), 0, 2))
    l.dist = list(_vec(d, "coefficients", 8, [0.0] * 8))
    if proj == "orthographic":
        l.tier = 0
        l.dist = [0.0] * 8
    return l


def load_project(path):
    with open(path, "r", encoding="utf-8-sig") as fh:
        root = json.load(fh)
    if not isinstance(root, dict):
        raise ValueError("not a Spirula render project")
    if root.get("format") != "spirula-render":
        raise ValueError("format is %r, expected 'spirula-render'"
                         % (root.get("format"),))

    p = Project()
    p.up = _vec(root, "up", 3, [0.0, 0.0, 1.0])
    p.end = max(0.0, _num(root, "end", 0.0))

    out = root.get("output")
    if isinstance(out, dict):
        p.width = int(_clamp(_num(out, "width", 1920), 16, 16384))
        p.height = int(_clamp(_num(out, "height", 1080), 16, 16384))
        p.fps = _clamp(_num(out, "fps", 30.0), 1.0, 240.0)

    mo = root.get("motion")
    if isinstance(mo, dict):
        curve = mo.get("curve")
        if isinstance(curve, str) and curve in CURVES:
            p.motion.curve = curve
        elif curve is None:
            p.motion.curve = "catmull_rom" if mo.get("smooth", True) else "linear"
        p.motion.ease = bool(mo.get("ease", True))
        p.motion.constant_speed = bool(mo.get("constant_speed", False))
        p.motion.loop = bool(mo.get("loop", False))
        p.motion.tension = _clamp(_num(mo, "tension", 0.0), 0.0, 1.0)
        if p.motion.tension > 0.0 and p.motion.curve != "catmull_rom":
            p.warnings.append("tension only affects the Catmull-Rom curve; ignored")

    pl = root.get("placement")
    if isinstance(pl, (list, tuple)) and len(pl) >= 12:
        try:
            p.placement = [float(v) for v in pl[:12]]
        except (TypeError, ValueError):
            p.placement = None

    for o in root.get("keyframes") or []:
        if not isinstance(o, dict):
            continue
        k = Key()
        k.time = max(0.0, _num(o, "time", 0.0))
        k.pos = _vec(o, "position", 3, [0.0, 0.0, 0.0])
        k.rot = _normalize4(_vec(o, "rotation", 4, [1.0, 0.0, 0.0, 0.0]))
        k.target = _vec(o, "look_at", 3, [0.0, 0.0, 0.0])
        k.aim = isinstance(o.get("look_at"), (list, tuple))
        k.roll = _num(o, "roll", 0.0)
        if isinstance(o.get("lens"), dict):
            k.own_lens = True
            k.lens = read_lens(o["lens"])
        k.hold = bool(o.get("hold", False))
        p.keys.append(k)

    p.keys.sort(key=lambda k: k.time)
    if p.keys:
        # Spirula's sort_keys(): the first key always owns a resolved lens.
        if not p.keys[0].own_lens:
            p.keys[0].lens = p.lens_at(0)
            p.keys[0].own_lens = True
        for k in p.keys:
            if k.aim:
                k.rot = aim_rotation(k.pos, k.target, p.up, k.roll)

    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]
    if p.placement is not None and any(
            abs(p.placement[i] - ident[i]) > 1e-12 for i in range(12)):
        _apply_placement(p)
    return p


def _apply_placement(p):
    a = p.placement
    M = [[a[r * 4 + c] for c in range(3)] for r in range(3)]
    t = [a[r * 4 + 3] for r in range(3)]
    det = (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1])
           - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
           + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]))
    s = abs(det) ** (1.0 / 3.0)
    if not (s > 1e-300):
        p.warnings.append("placement matrix is singular; ignored")
        p.placement = None
        return
    a0 = [M[0][c] / s for c in range(3)]
    b0 = [M[1][c] / s for c in range(3)]
    n = _norm3(a0)
    if n > 1e-300:
        a0 = [v / n for v in a0]
    d = _dot3(a0, b0)
    b0 = [b0[i] - d * a0[i] for i in range(3)]
    n = _norm3(b0)
    if n > 1e-300:
        b0 = [v / n for v in b0]
    c0 = _cross3(a0, b0)
    rq = quat_from_matrix3([a0, b0, c0])
    for k in p.keys:
        k.pos = [s * _dot3([a0, b0, c0][r], k.pos) + t[r] for r in range(3)]
        k.target = [s * _dot3([a0, b0, c0][r], k.target) + t[r] for r in range(3)]
        k.rot = quat_mul(rq, k.rot)
        k.lens.ortho_distance *= s
    p.placement = None
    p.warnings.append("placement (similarity) folded into the keys")


# ===========================================================================
# 3. Trajectory -- a faithful port of Spirula's Trajectory.cpp
# ===========================================================================

def _thomas(a, b, c, d):
    m = len(b)
    b = list(b)
    d = list(d)
    for i in range(1, m):
        w = a[i] / b[i - 1]
        b[i] -= w * c[i - 1]
        d[i] -= w * d[i - 1]
    d[m - 1] /= b[m - 1]
    for i in range(m - 2, -1, -1):
        d[i] = (d[i] - c[i] * d[i + 1]) / b[i]
    return d


def _cyclic(a, b, c, alpha, beta, d):
    """A tridiagonal system with the two off-corners filled (m >= 3)."""
    m = len(b)
    b = list(b)
    gamma = -b[0]
    b[0] -= gamma
    b[m - 1] -= alpha * beta / gamma
    z = [0.0] * m
    z[0] = gamma
    z[m - 1] = alpha
    d = _thomas(a, b, c, d)
    z = _thomas(a, b, c, z)
    fact = (d[0] + beta * d[m - 1] / gamma) / (1.0 + z[0] + beta * z[m - 1] / gamma)
    return [d[i] - fact * z[i] for i in range(m)]


def _spline_piece(u, y, rest_a, rest_b):
    """C2 slopes through the knots; ends at rest or natural (zero 2nd derivative)."""
    k = len(u)
    a = [0.0] * k
    b = [0.0] * k
    c = [0.0] * k
    d = [0.0] * k

    def h(j):
        return u[j + 1] - u[j]

    def delta(j):
        return (y[j + 1] - y[j]) / h(j)

    for j in range(k):
        if (j == 0 and rest_a) or (j == k - 1 and rest_b):
            b[j] = 1.0
            continue
        if j == 0:
            b[j] = 2.0 / h(0)
            c[j] = 1.0 / h(0)
            d[j] = 3.0 * delta(0) / h(0)
            continue
        if j == k - 1:
            a[j] = 1.0 / h(j - 1)
            b[j] = 2.0 / h(j - 1)
            d[j] = 3.0 * delta(j - 1) / h(j - 1)
            continue
        a[j] = 1.0 / h(j - 1)
        c[j] = 1.0 / h(j)
        b[j] = 2.0 * (a[j] + c[j])
        d[j] = 3.0 * (delta(j - 1) / h(j - 1) + delta(j) / h(j))
    return _thomas(a, b, c, d)


def _segment_of(knots, x):
    n = len(knots)
    if x <= knots[0]:
        return 0, 0.0
    if x >= knots[n - 1]:
        return max(0, n - 2), 1.0
    i = max(0, bisect.bisect_right(knots, x) - 1)
    j = min(i, n - 2)
    d = knots[j + 1] - knots[j]
    f = _clamp((x - knots[j]) / d, 0.0, 1.0) if d > 1e-12 else 1.0
    return j, f


class Trajectory:
    """Spirula's camera curve, evaluated exactly the way the app does."""

    def __init__(self, p):
        self.p = p
        self.keys = p.keys
        self.n = len(self.keys)
        self.K = 0
        self.closed = p.looped()
        self.u = []
        self.t = []
        self.src = []
        self.rest = []
        self.lens = []
        self.cum_u = []
        self.cum_len = []
        self.length = 0.0
        self.identity_param = True
        self.visit = []
        if self.n == 0:
            return

        k = self.keys
        n = self.n
        K = self.K = n + 1 if self.closed else n
        self.lens = [p.lens_at(i) for i in range(n)]
        self.src = [i if i < n else 0 for i in range(K)]
        self.t = [k[i].time if i < n else p.duration() for i in range(K)]

        pos = [0.0] * (K * 3)
        tgt = [0.0] * (K * 3)
        rot = [0.0] * (K * 4)
        roll = [0.0] * K
        logf = [0.0] * K
        logo = [0.0] * K
        for i in range(K):
            ki = k[self.src[i]]
            for d in range(3):
                pos[i * 3 + d] = ki.pos[d]
                tgt[i * 3 + d] = ki.target[d]
            q = list(ki.rot)
            if i > 0:
                prev = rot[(i - 1) * 4:(i - 1) * 4 + 4]
                if (q[0] * prev[0] + q[1] * prev[1]
                        + q[2] * prev[2] + q[3] * prev[3]) < 0.0:
                    q = [-v for v in q]
            for c in range(4):
                rot[i * 4 + c] = q[c]
            roll[i] = ki.roll
            lk = self.lens[self.src[i]]
            logf[i] = math.log(max(lk.focal, 1e-6))
            logo[i] = math.log(max(lk.ortho_distance, 1e-12))

        rot_sign = 1.0
        if self.closed:
            if (rot[n * 4] * rot[0] + rot[n * 4 + 1] * rot[1]
                    + rot[n * 4 + 2] * rot[2] + rot[n * 4 + 3] * rot[3]) < 0.0:
                rot_sign = -1.0

        # ---- the parameter ------------------------------------------------
        self.u = list(self.t)
        if p.motion.constant_speed and K >= 2:
            chord = [0.0] * (K - 1)
            total = 0.0
            for i in range(K - 1):
                chord[i] = math.dist(pos[i * 3:i * 3 + 3], pos[(i + 1) * 3:(i + 1) * 3 + 3])
                total += chord[i]
            if total > 1e-12:
                floor = 1e-4 * total / (K - 1)
                self.u[0] = 0.0
                for i in range(K - 1):
                    self.u[i + 1] = self.u[i] + max(chord[i], floor)
        period = (self.u[n] - self.u[0]) if self.closed else 0.0

        # ---- holds and eased ends -----------------------------------------
        rest = [bool(k[self.src[i]].hold) for i in range(K)]
        if not self.closed and p.motion.ease:
            rest[0] = rest[K - 1] = True
        self.rest = rest

        curve = p.motion.curve
        tension = p.motion.tension

        def solve(dims, val, joined_raw, sign, monotone):
            out = [0.0] * (K * dims)
            if K < 2 or curve == "linear":
                return out

            def joined(i):
                if i + 1 >= K:
                    return False
                return (self.u[i + 1] - self.u[i]) > 1e-9 and joined_raw(i)

            def value(knot, d):
                return val[knot * dims + d]

            if curve == "catmull_rom":
                for i in range(K):
                    if rest[i]:
                        continue
                    has_prev = joined(i - 1) if i > 0 else (self.closed and joined(n - 1))
                    has_next = joined(i) if i < K - 1 else (self.closed and joined(0))
                    if not has_prev and not has_next:
                        continue
                    pk = i - 1 if i > 0 else n - 1
                    nk = i + 1 if i < K - 1 else 1
                    pu = self.u[pk] if i > 0 else self.u[pk] - period
                    nu = self.u[nk] if i < K - 1 else self.u[nk] + period
                    ps = 1.0 if i > 0 else sign
                    ns = 1.0 if i < K - 1 else sign
                    d0 = self.u[i] - pu
                    d1 = nu - self.u[i]
                    v0 = v1 = dot = mm = 0.0
                    for d in range(dims):
                        s0 = (value(i, d) - ps * value(pk, d)) / d0 if has_prev else 0.0
                        s1 = (ns * value(nk, d) - value(i, d)) / d1 if has_next else 0.0
                        m = ((s0 * d1 + s1 * d0) / (d0 + d1) if (has_prev and has_next)
                             else (s0 if has_prev else s1))
                        out[i * dims + d] = (1.0 - tension) * m
                        v0 += s0 * s0
                        v1 += s1 * s1
                        dot += s0 * s1
                        mm += out[i * dims + d] * out[i * dims + d]
                    if not monotone or not has_prev or not has_next:
                        continue
                    cap = 3.0 * math.sqrt(min(v0, v1))
                    cosine = (dot / math.sqrt(v0 * v1)) if (v0 > 0.0 and v1 > 0.0) else 1.0
                    scale = _clamp(1.0 + cosine, 0.0, 1.0)
                    if mm > cap * cap:
                        scale *= cap / math.sqrt(mm)
                    for d in range(dims):
                        out[i * dims + d] *= scale
                return out

            # ---- spline ---------------------------------------------------
            if self.closed:
                start = -1
                for i in range(n):
                    if rest[i] or not joined(i - 1 if i > 0 else n - 1):
                        start = i
                        break
                if start < 0:
                    for d in range(dims):
                        a = [0.0] * n
                        b = [0.0] * n
                        c = [0.0] * n
                        r = [0.0] * n

                        def h(j):
                            return self.u[j + 1] - self.u[j]

                        for j in range(n):
                            pj = j - 1 if j > 0 else n - 1
                            dp = ((value(j, d) - value(pj, d)) / h(pj) if j > 0
                                  else (value(0, d) - sign * value(n - 1, d)) / h(n - 1))
                            nv = value(j + 1, d) if j + 1 < n else sign * value(0, d)
                            dn = (nv - value(j, d)) / h(j)
                            a[j] = 1.0 / h(pj)
                            c[j] = 1.0 / h(j)
                            b[j] = 2.0 * (a[j] + c[j])
                            r[j] = 3.0 * (dp / h(pj) + dn / h(j))
                        if n == 2:
                            m00, m01 = b[0], c[0] + sign * a[0]
                            m10, m11 = a[1] + sign * c[1], b[1]
                            det = m00 * m11 - m01 * m10
                            if abs(det) > 1e-300:
                                r = [(r[0] * m11 - m01 * r[1]) / det,
                                     (m00 * r[1] - m10 * r[0]) / det]
                        else:
                            r = _cyclic(a, b, c, sign * c[n - 1], sign * a[0], r)
                        for j in range(n):
                            out[j * dims + d] = r[j]
                        out[n * dims + d] = sign * r[0]
                    return out

                seq = [(i, self.u[i], 1.0) for i in range(start, n + 1)]
                seq += [(i, self.u[i] + period, sign) for i in range(1, start + 1)]

                def seq_joined(j):
                    return joined(0 if seq[j][0] == n else seq[j][0])

                j = 0
                while j + 1 < len(seq):
                    if not seq_joined(j):
                        j += 1
                        continue
                    e = j + 1
                    while e + 1 < len(seq) and seq_joined(e) and not rest[seq[e][0]]:
                        e += 1
                    piece = seq[j:e + 1]
                    us = [el[1] for el in piece]
                    for d in range(dims):
                        y = [el[2] * value(el[0], d) for el in piece]
                        m = _spline_piece(us, y, rest[piece[0][0]], rest[piece[-1][0]])
                        for q, el in enumerate(piece):
                            out[el[0] * dims + d] = el[2] * m[q]
                    j = e
                if start > 0:
                    for d in range(dims):
                        out[d] = sign * out[n * dims + d]
                return out

            i = 0
            while i + 1 < K:
                if not joined(i):
                    i += 1
                    continue
                e = i + 1
                while e + 1 < K and joined(e) and not rest[e]:
                    e += 1
                us = [self.u[q] for q in range(i, e + 1)]
                for d in range(dims):
                    y = [value(q, d) for q in range(i, e + 1)]
                    m = _spline_piece(us, y, rest[i], rest[e])
                    for q in range(len(m)):
                        out[(i + q) * dims + d] = m[q]
                i = e
            return out

        always = lambda i: True
        aimed = lambda i: k[i].aim and k[i + 1].aim
        same_projection = lambda i: (self.lens[self.src[i]].projection
                                     == self.lens[self.src[i + 1]].projection)

        self.pos = pos
        self.tgt = tgt
        self.rot = rot
        self.roll = roll
        self.logf = logf
        self.logo = logo
        self.dpos = solve(3, pos, always, 1.0, True)
        self.drot = solve(4, rot, always, rot_sign, False)
        self.dtgt = solve(3, tgt, aimed, 1.0, True)
        self.droll = solve(1, roll, aimed, 1.0, False)
        self.dlogf = solve(1, logf, same_projection, 1.0, True)
        self.dlogo = solve(1, logo, same_projection, 1.0, True)

        # ---- arc length ---------------------------------------------------
        self.identity_param = (self.u == self.t)
        self.visit = list(self.t)
        if self.identity_param and not p.motion.constant_speed:
            return
        per = 48
        u0, u1 = self.u[0], self.u[-1]
        self.cum_u = [u0]
        self.cum_len = [0.0]
        steps = max(1, (K - 1) * per)
        last = [pos[0], pos[1], pos[2]]
        if u1 > u0:
            for s in range(1, steps + 1):
                c = self.eval(u0 + (u1 - u0) * s / steps)
                self.length += math.dist(c[0], last)
                last = list(c[0])
                self.cum_u.append(u0 + (u1 - u0) * s / steps)
                self.cum_len.append(self.length)
        if self.identity_param or not (self.length > 1e-12) or K < 2:
            return
        t0, t1 = self.t[0], self.t[-1]
        for i in range(1, n):
            if not self.closed and i == n - 1:
                self.visit[i] = t1
                continue
            u = self.u[i]
            idx = bisect.bisect_left(self.cum_u, u)
            if idx == 0:
                ln = 0.0
            elif idx >= len(self.cum_u):
                ln = self.length
            else:
                g = ((u - self.cum_u[idx - 1])
                     / max(self.cum_u[idx] - self.cum_u[idx - 1], 1e-300))
                ln = self.cum_len[idx - 1] + g * (self.cum_len[idx] - self.cum_len[idx - 1])
            f = ln / self.length
            if p.motion.ease and not self.closed:
                lo, hi = 0.0, 1.0
                for _ in range(50):
                    mid = 0.5 * (lo + hi)
                    if smoothstep(mid) < f:
                        lo = mid
                    else:
                        hi = mid
                f = 0.5 * (lo + hi)
            self.visit[i] = t0 + f * (t1 - t0)

    # -----------------------------------------------------------------------
    def warp(self, t):
        if self.K < 2:
            return self.u[0] if self.u else 0.0
        t0, t1 = self.t[0], self.t[-1]
        if self.identity_param:
            return _clamp(t, t0, t1)
        if t <= t0 or t1 <= t0:
            return self.u[0]
        if t >= t1:
            return self.u[-1]
        f = (t - t0) / (t1 - t0)
        if self.p.motion.ease and not self.closed:
            f = smoothstep(f)
        if not (self.length > 1e-12):
            return self.u[0] + f * (self.u[-1] - self.u[0])
        s = f * self.length
        idx = bisect.bisect_left(self.cum_len, s)
        if idx == 0:
            return self.cum_u[0]
        if idx >= len(self.cum_u):
            return self.cum_u[-1]
        l0, l1 = self.cum_len[idx - 1], self.cum_len[idx]
        g = (s - l0) / (l1 - l0) if l1 > l0 else 0.0
        return self.cum_u[idx - 1] + g * (self.cum_u[idx] - self.cum_u[idx - 1])

    def at(self, t):
        return self.eval(self.warp(t))

    def eval(self, u):
        """-> (position[3], quaternion[4], lens)"""
        if self.K == 0:
            return ([0.0, 0.0, 0.0], [1.0, 0.0, 0.0, 0.0], Lens())
        if self.K == 1:
            k0 = self.keys[0]
            return (list(k0.pos), list(k0.rot), self.lens[0].copy())
        i, f = _segment_of(self.u, u)
        ka, kb = self.src[i], self.src[i + 1]
        a, b = self.keys[ka], self.keys[kb]
        du = self.u[i + 1] - self.u[i]
        lines = self.p.motion.curve == "linear"
        v = f
        if (lines and self.p.motion.ease and not self.p.motion.constant_speed
                and not self.closed and (i == 0 or i + 2 == self.K)):
            first, last = (i == 0), (i + 2 == self.K)
            if first and last:
                v = smoothstep(f)
            elif first:
                v = f * f * (2.0 - f)
            elif last:
                v = f * (1.0 + f - f * f)

        def channel(y, m, dims, d):
            p0 = y[i * dims + d]
            p1 = y[(i + 1) * dims + d]
            if lines:
                return p0 + (p1 - p0) * v
            return hermite(p0, p1, m[i * dims + d] * du,
                           m[(i + 1) * dims + d] * du, f)

        pos = [channel(self.pos, self.dpos, 3, d) for d in range(3)]
        if a.aim and b.aim:
            tgt = [channel(self.tgt, self.dtgt, 3, d) for d in range(3)]
            rl = channel(self.roll, self.droll, 1, 0)
            rot = aim_rotation(pos, tgt, self.p.up, rl)
        elif not lines:
            rot = _normalize4([channel(self.rot, self.drot, 4, d) for d in range(4)])
        else:
            rot = slerp(self.rot[i * 4:i * 4 + 4], self.rot[(i + 1) * 4:(i + 1) * 4 + 4], v)

        la, lb = self.lens[ka], self.lens[kb]
        lens = (lb if f >= 1.0 else la).copy()
        if la.projection == lb.projection:
            lens.focal = math.exp(channel(self.logf, self.dlogf, 1, 0))
            lens.ortho_distance = math.exp(channel(self.logo, self.dlogo, 1, 0))
            if la.tier == lb.tier:
                lens.dist = [la.dist[d] + (lb.dist[d] - la.dist[d]) * smoothstep(f)
                             for d in range(8)]
        return (pos, rot, lens)

    def knots(self):
        """Per knot: time, value and slope of each channel, plus the segment spans."""
        out = []
        for i in range(self.K):
            out.append({
                "t": self.t[i],
                "pos": self.pos[i * 3:i * 3 + 3],
                "dpos": self.dpos[i * 3:i * 3 + 3],
                "rot": self.rot[i * 4:i * 4 + 4],
                "drot": self.drot[i * 4:i * 4 + 4],
                "du_r": (self.u[i + 1] - self.u[i]) if i + 1 < self.K else 0.0,
                "du_l": (self.u[i] - self.u[i - 1]) if i > 0 else 0.0,
            })
        return out


# ===========================================================================
# 4. Writing the animation into Blender
# ===========================================================================

def _layered_fcurves(id_block):
    """F-curves of an ID's action, for slotted (4.4+) and legacy actions alike."""
    ad = getattr(id_block, "animation_data", None)
    act = getattr(ad, "action", None) if ad else None
    if act is None:
        return []
    layers = getattr(act, "layers", None)
    if layers:
        found = []
        for layer in layers:
            for strip in getattr(layer, "strips", []):
                for bag in (getattr(strip, "channelbags", None) or []):
                    found.extend(bag.fcurves)
        if found:
            return found
    legacy = getattr(act, "fcurves", None)
    return list(legacy) if legacy is not None else []


def _find_fcurve(fcurves, data_path, index):
    for fc in fcurves:
        if fc.data_path == data_path and fc.array_index == index:
            return fc
    return None


def _apply_fcurve(id_block, data_path, index, samples):
    fc = _find_fcurve(_layered_fcurves(id_block), data_path, index)
    if fc is None:
        return False
    kps = fc.keyframe_points
    if hasattr(kps, "clear"):
        kps.clear()
    else:
        for i in range(len(kps) - 1, -1, -1):
            kps.remove(kps[i], fast=True)
    fc.update()
    # Re-fetch after every mutation: an RNA collection pointer does not
    # survive the array being reallocated.
    kps = fc.keyframe_points
    kps.add(len(samples))
    for i, s in enumerate(samples):
        kp = kps[i]
        kp.co = (s[0], s[1])
        kp.handle_left = (s[2], s[3])
        kp.handle_right = (s[4], s[5])
        kp.interpolation = s[6]
        kp.handle_left_type = s[7]
        kp.handle_right_type = s[8]
    # Only now: update() sorts and deduplicates keys, and every point is
    # still at (0, 0) until the loop above has run.
    fc.update()
    return True


def _bezier_samples(xs, ys, slopes, du_l, du_r):
    """Bezier keys equal to the cubic Hermite on the same knots.

    Handle x is a third of the way into the segment and handle y a third of
    the way along the slope; that keeps the Bezier's x linear in the
    parameter, which is precisely the Hermite form.
    """
    out = []
    for i in range(len(xs)):
        x, y, m = xs[i], ys[i], slopes[i]
        sx, sy = x - du_l[i] / 3.0, y - m * du_l[i] / 3.0
        ex, ey = x + du_r[i] / 3.0, y + m * du_r[i] / 3.0
        if du_l[i] <= 1e-12:
            sx, sy = x - 1.0 / 3.0, y
        if du_r[i] <= 1e-12:
            ex, ey = x + 1.0 / 3.0, y
        out.append((x, y, sx, sy, ex, ey, 'BEZIER', 'FREE', 'FREE'))
    return out


def _auto_samples(xs, ys):
    return [(xs[i], ys[i], xs[i], ys[i], xs[i], ys[i],
             'BEZIER', 'AUTO_CLAMPED', 'AUTO_CLAMPED') for i in range(len(xs))]


def _fps_pair(fps):
    for base, rate in ((1.001, 23.976), (1.001, 29.97), (1.001, 59.94), (1.001, 47.952)):
        if abs(fps - rate) < 1.0e-2:
            return int(round(rate)), base
    return max(1, int(round(fps))), 1.0


def _camera_from_lens(cam_data, lens, notes, scale=1.0):
    if lens.projection == "orthographic":
        cam_data.type = 'ORTHO'
        cam_data.sensor_fit = 'HORIZONTAL'
        cam_data.sensor_width = 36.0
        cam_data.ortho_scale = lens.ortho_distance / max(lens.focal, 1e-6) * scale
        notes.append("orthographic lens: ortho_scale = ortho_distance / focal")
        return
    cam_data.type = 'PERSP'
    cam_data.sensor_fit = 'HORIZONTAL'
    cam_data.sensor_width = 36.0
    cam_data.sensor_height = 36.0 * 9.0 / 16.0
    cam_data.lens = 36.0 * lens.focal
    if lens.projection != "perspective":
        notes.append("projection %r has no Blender equivalent: imported as a "
                     "perspective camera with the same focal" % lens.projection)


def import_camera(scene, project, *, camera_name="SpirulaCam", start_frame=1,
                  mode='AUTO', reuse_camera=True,
                  set_scene=True, set_range=True,
                  scene_scale=1.0):
    """Build (or rebuild) the camera animation.  Returns a report dict.

    ``scene_scale`` scales the whole move about the world origin -- the same
    similarity an imported model gets from ``object.scale = s``, so the
    framing does not change when model and camera are scaled together.
    """
    rep = {"notes": [], "mode": mode, "keys": 0,
           "frames": (start_frame, start_frame), "error": ""}
    notes = rep["notes"]
    if not project.keys:
        rep["error"] = "the project has no keyframes"
        return rep
    traj = Trajectory(project)
    fps = project.fps
    dur = project.duration()

    s = float(scene_scale)
    if not (s > 0.0) or not math.isfinite(s):
        notes.append("scene scale %r is not a positive number; used 1.0" % (scene_scale,))
        s = 1.0
    if abs(s - 1.0) > 1e-12:
        notes.append("scene scale %.6g: positions and clip planes scaled about "
                     "the world origin; rotation and focal left alone" % s)
    rep["scale"] = s

    fps_int, fps_base = _fps_pair(fps)
    if abs(fps_int / fps_base - fps) > 1.0e-3:
        notes.append("fps %.3f rounded to %.3f" % (fps, fps_int / fps_base))

    first = int(start_frame)
    last = first + int(round(dur * fps))
    rep["frames"] = (first, last)
    if set_scene:
        scene.render.fps = fps_int
        scene.render.fps_base = fps_base
        scene.render.resolution_x = project.width
        scene.render.resolution_y = project.height
        scene.render.resolution_percentage = 100
    if set_range:
        scene.frame_start = first
        scene.frame_end = max(first + 1, last)
    else:
        rep["range_kept"] = (scene.frame_start, scene.frame_end)
        notes.append("timeline range left alone (%d..%d); the camera's keys sit "
                     "on %d..%d" % (scene.frame_start, scene.frame_end, first, last))

    # ---- camera object ----------------------------------------------------
    obj = bpy.data.objects.get(camera_name) if reuse_camera else None
    if obj is not None and obj.type != 'CAMERA':
        obj = None
    if obj is None:
        cam_data = bpy.data.cameras.new(camera_name)
        obj = bpy.data.objects.new(camera_name, cam_data)
        scene.collection.objects.link(obj)
    else:
        cam_data = obj.data
    if obj.animation_data:
        obj.animation_data_clear()
    if cam_data.animation_data:
        cam_data.animation_data_clear()
    obj.rotation_mode = 'QUATERNION'

    base_lens = project.lens_at(0)
    _camera_from_lens(cam_data, base_lens, notes, s)
    cam_data.clip_start = 0.0            # Blender clamps this to its hard min, 1e-6
    cam_data.clip_end = 100.0 * s
    cam_data.passepartout_alpha = 1.0    # solid surround in camera view
    if any(l.projection != base_lens.projection for l in traj.lens):
        notes.append("the projection differs between keys; Blender cannot switch "
                     "it mid-animation, the first key's was used")
    if any(l.tier != 0 for l in traj.lens):
        notes.append("lens distortion is not imported: Blender cameras have no "
                     "intrinsic distortion")

    any_aim = any(k.aim for k in project.keys)
    dup = any(abs(project.keys[i + 1].time - project.keys[i].time) < 1e-9
              for i in range(len(project.keys) - 1))
    needs_bake = (project.motion.constant_speed or project.motion.curve == "linear"
                  or any_aim or dup)
    if mode == 'AUTO':
        use_bake = needs_bake
    elif mode == 'BAKE':
        use_bake = True
    else:
        use_bake = False
        if needs_bake:
            notes.append("kept one key per source key, but this project needs a "
                         "per-frame bake to match Spirula exactly")
    if dup:
        notes.append("two keys share a time; Blender cannot hold both, so the "
                     "per-frame bake was used")
    rep["mode"] = "baked every frame" if use_bake else "keys at the source keyframes"

    # ---- the channels -----------------------------------------------------
    if use_bake:
        count = last - first + 1
        loc = [[0.0] * count for _ in range(3)]
        rot = [[0.0] * count for _ in range(4)]
        lens_mm = [0.0] * count
        for i in range(count):
            pos, q, lens = traj.at(i / fps)
            for d in range(3):
                loc[d][i] = pos[d] * s
            for d in range(4):
                rot[d][i] = q[d]
            lens_mm[i] = 36.0 * lens.focal
        xs = [first + i for i in range(count)]
        obj.location = (loc[0][0], loc[1][0], loc[2][0])
        obj.rotation_quaternion = tuple(rot[d][0] for d in range(4))
        obj.keyframe_insert(data_path="location", frame=first, group="Spirula")
        obj.keyframe_insert(data_path="rotation_quaternion", frame=first, group="Spirula")
        for d in range(3):
            _apply_fcurve(obj, "location", d, _auto_samples(xs, loc[d]))
        for d in range(4):
            _apply_fcurve(obj, "rotation_quaternion", d, _auto_samples(xs, rot[d]))
        rep["keys"] = count
    else:
        kn = traj.knots()
        xs = [first + k["t"] * fps for k in kn]
        du_l = [k["du_l"] * fps for k in kn]
        du_r = [k["du_r"] * fps for k in kn]
        pos_y = [[kn[i]["pos"][d] * s for i in range(len(kn))] for d in range(3)]
        pos_m = [[kn[i]["dpos"][d] / fps * s for i in range(len(kn))] for d in range(3)]
        rot_y = [[kn[i]["rot"][d] for i in range(len(kn))] for d in range(4)]
        rot_m = [[kn[i]["drot"][d] / fps for i in range(len(kn))] for d in range(4)]
        obj.location = (pos_y[0][0], pos_y[1][0], pos_y[2][0])
        obj.rotation_quaternion = tuple(rot_y[d][0] for d in range(4))
        obj.keyframe_insert(data_path="location", frame=xs[0], group="Spirula")
        obj.keyframe_insert(data_path="rotation_quaternion", frame=xs[0], group="Spirula")
        for d in range(3):
            _apply_fcurve(obj, "location", d,
                          _bezier_samples(xs, pos_y[d], pos_m[d], du_l, du_r))
        for d in range(4):
            _apply_fcurve(obj, "rotation_quaternion", d,
                          _bezier_samples(xs, rot_y[d], rot_m[d], du_l, du_r))
        rep["keys"] = len(kn)

    # ---- focal length -----------------------------------------------------
    focal_mm = [36.0 * project.lens_at(i).focal for i in range(traj.n)]
    if (max(focal_mm) - min(focal_mm)) > 1e-9 * max(1.0, max(focal_mm)):
        if not use_bake:
            notes.append("focal length varies and Spirula interpolates it in log "
                         "space; the lens channel was baked per frame")
        xs = [first + i for i in range(last - first + 1)]
        ys = [36.0 * traj.at(i / fps)[2].focal for i in range(len(xs))]
        cam_data.lens = ys[0]
        cam_data.keyframe_insert(data_path="lens", frame=int(xs[0]))
        _apply_fcurve(cam_data, "lens", 0, _auto_samples(xs, ys))
    else:
        notes.append("focal length is constant at %.3f mm" % focal_mm[0])

    if project.motion.loop:
        notes.append("the project loops; one cycle was imported (no cyclic modifier)")
    for w in project.warnings:
        notes.append(w)

    rep["notes"] = notes
    # Console only: nothing is written into the .blend.
    print("\n".join(_report_lines(project, traj, rep, camera_name)))
    return rep


def _report_lines(project, traj, rep, camera_name):
    mo = project.motion
    times = ", ".join("%.3f" % k.time for k in project.keys[:12])
    if len(project.keys) > 12:
        times += " ..."
    lines = [
        "Spirula camera import",
        "---------------------",
        "camera:        %s" % camera_name,
        "curve:         %s  (ease=%s, constant_speed=%s, loop=%s, tension=%.2f)"
        % (mo.curve, mo.ease, mo.constant_speed, mo.loop, mo.tension),
        "keys:          %d  (%s)" % (len(project.keys), times),
        "duration:      %.3f s @ %.3f fps" % (project.duration(), project.fps),
        "frames:        %d .. %d" % rep["frames"],
        "written as:    %s (%d keys per channel)" % (rep["mode"], rep["keys"]),
        "scene scale:   %g  (about the world origin)" % rep.get("scale", 1.0),
    ]
    if rep.get("range_kept"):
        lines.append("timeline:      left alone at %d .. %d"
                     % rep["range_kept"])
    else:
        lines.append("timeline:      set to %d .. %d" % rep["frames"])
    if traj.length > 0.0:
        lines.append("path length:   %.4f" % (traj.length * rep.get("scale", 1.0)))
    for i in range(traj.n):
        l = project.lens_at(i)
        lines.append("lens key %d:   focal %.6f  (%.3f mm, horizontal fov %.3f deg)"
                     % (i, l.focal, 36.0 * l.focal,
                        2.0 * math.degrees(math.atan(0.5 / max(l.focal, 1e-9)))))
    if rep["notes"]:
        lines.append("notes:")
        lines.extend("  - " + s for s in rep["notes"])
    return lines


# ===========================================================================
# 5. UI
# ===========================================================================

class SpirulaImportSettings(PropertyGroup):
    json_path: StringProperty(
        name="Project",
        description=("Spirula render project file, the autosave.json from the "
                     "model's renders/ folder. The file name does not matter; it "
                     "is recognised by its \"format\": \"spirula-render\" field"),
        subtype='FILE_PATH', default="")
    camera_name: StringProperty(
        name="Camera",
        description=("Name of the camera to write. With Reuse on, a camera that "
                     "already has this name is reused, so give a second clip its "
                     "own name to keep both"),
        default="SpirulaCam")
    start_frame: IntProperty(
        name="Start Frame",
        description=("Blender frame for the project's time 0. Every later key is "
                     "placed at Start Frame + time x project fps, whatever the "
                     "scene frame rate is"),
        default=1, min=-100000, max=100000)
    mode: EnumProperty(
        name="Curve",
        items=(
            ('AUTO', "Automatic",
             "Keys only at the source keyframes, with Bezier handles chosen so the "
             "curve equals Spirula's. Switches to one key per frame by itself where "
             "a Bezier cannot express the source: constant speed, linear curve, "
             "look-at keys, duplicate key times"),
            ('KEYS', "Keys only",
             "Keys only at the source keyframes, always, even when that is an "
             "approximation of what Spirula shows"),
            ('BAKE', "Bake every frame",
             "One key per frame on every channel. Exact at each frame, but the "
             "motion is no longer editable per key"),
        ),
        default='AUTO')
    reuse_camera: BoolProperty(
        name="Reuse",
        description=("On: replace the animation of the camera called Camera, or "
                     "create it if there is none. Off: always create a new camera, "
                     "so a second clip does not wipe the first"),
        default=True)
    scene_scale: FloatProperty(
        name="Scale",
        description=("Multiplies every camera position by this, about the world "
                     "origin, matching what object.scale does to an imported model. "
                     "Use it when the model had to be rescaled (100, 1000 ...). "
                     "Rotation and field of view stay as they are; clip end is "
                     "scaled with it"),
        default=1.0, min=1e-6, max=1e9, soft_min=0.001, soft_max=1000.0,
        precision=6)
    set_scene: BoolProperty(
        name="Scene",
        description=("On: apply the project's frame rate and resolution to the "
                     "Blender scene (30 fps, 1920x1080 at 100%).\n"
                     "Off: leave the render settings as they are"),
        default=True)
    set_range: BoolProperty(
        name="Range",
        description=("On: set the timeline start/end to the frames this camera "
                     "occupies. Off: keep the current timeline range, which is what "
                     "you want when splicing several clips into one timeline"),
        default=True)


class SPIRULA_OT_import_camera(Operator):
    bl_idname = "spirula.import_camera"
    bl_label = "Import Camera Animation"
    bl_description = "Import the camera animation of a Spirula render project"
    bl_options = {'REGISTER', 'UNDO'}

    def execute(self, context):
        st = context.scene.spirula_import
        path = bpy.path.abspath(st.json_path)
        if not path:
            self.report({'ERROR'}, "No project file set")
            return {'CANCELLED'}
        try:
            project = load_project(path)
        except Exception as ex:                     # noqa: BLE001
            self.report({'ERROR'}, "Cannot read project: %s" % ex)
            return {'CANCELLED'}
        try:
            rep = import_camera(
                context.scene, project,
                camera_name=st.camera_name, start_frame=st.start_frame,
                mode=st.mode, reuse_camera=st.reuse_camera,
                set_scene=st.set_scene, set_range=st.set_range,
                scene_scale=st.scene_scale)
        except Exception as ex:                     # noqa: BLE001
            import traceback
            traceback.print_exc()
            self.report({'ERROR'}, "Import failed: %s" % ex)
            return {'CANCELLED'}
        if rep["error"]:
            self.report({'WARNING'}, rep["error"])
            return {'CANCELLED'}
        self.report({'INFO'}, "Spirula camera: %s, frames %d..%d"
                    % (rep["mode"], rep["frames"][0], rep["frames"][1]))
        return {'FINISHED'}


class SPIRULA_PT_panel(Panel):
    bl_label = "Spirula Camera"
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = "Spirula"

    def draw(self, context):
        layout = self.layout
        st = context.scene.spirula_import
        col = layout.column(align=True)
        col.prop(st, "json_path")
        row = layout.row(align=True)
        row.prop(st, "camera_name")
        row.prop(st, "reuse_camera", toggle=True)
        layout.prop(st, "scene_scale")
        layout.prop(st, "mode")
        row = layout.row(align=True)
        row.prop(st, "start_frame")
        row = layout.row(align=True)
        row.prop(st, "set_scene", toggle=True)
        row.prop(st, "set_range", toggle=True)
        layout.separator()
        layout.operator(SPIRULA_OT_import_camera.bl_idname, icon='IMPORT')


classes = (SpirulaImportSettings, SPIRULA_OT_import_camera, SPIRULA_PT_panel)


def register():
    for c in classes:
        bpy.utils.register_class(c)
    bpy.types.Scene.spirula_import = PointerProperty(type=SpirulaImportSettings)


def unregister():
    del bpy.types.Scene.spirula_import
    for c in reversed(classes):
        bpy.utils.unregister_class(c)


if __name__ == "__main__":
    register()
