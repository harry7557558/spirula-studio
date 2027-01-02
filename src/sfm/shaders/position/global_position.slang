[[vk::push_constant]] cbuffer PC {
    uint nc; uint np; uint no; uint mode;
    float f0; float f1; float f2; float f3;
    uint u4; uint u5; uint u6; uint u7;
};

[[vk::binding(0)]] StructuredBuffer<uint2> obs;
[[vk::binding(1)]] StructuredBuffer<float4> ray;
[[vk::binding(2)]] RWStructuredBuffer<float> vars;
[[vk::binding(3)]] RWStructuredBuffer<float4> delta_scale;
[[vk::binding(4)]] RWStructuredBuffer<float4> residual_weight;
[[vk::binding(5)]] StructuredBuffer<uint> ranges;
[[vk::binding(6)]] StructuredBuffer<uint> adjacency;
[[vk::binding(7)]] RWStructuredBuffer<float> vec;
[[vk::binding(8)]] RWStructuredBuffer<float4> partial;
[[vk::binding(9)]] RWStructuredBuffer<float4> cg_state;
[[vk::binding(10)]] RWStructuredBuffer<uint4> cg_dispatch;
[[vk::binding(11)]] StructuredBuffer<uint> prior_camera;
[[vk::binding(12)]] StructuredBuffer<float4> prior;
[[vk::binding(13)]] StructuredBuffer<uint> prior_ranges;
[[vk::binding(14)]] StructuredBuffer<uint> prior_adjacency;
[[vk::binding(15)]] RWStructuredBuffer<float> pt_hinv;
[[vk::binding(16)]] RWStructuredBuffer<float> pt_rhs;
[[vk::binding(17)]] RWStructuredBuffer<float> pt_w;
[[vk::binding(18)]] RWStructuredBuffer<float> cam_precond;

groupshared float4 sum64[64];

struct Sym3 {
    float a00, a01, a02, a11, a12, a22;
};

Sym3 symZero() {
    Sym3 s = {0, 0, 0, 0, 0, 0};
    return s;
}
Sym3 symIdentity() {
    Sym3 s = {1, 0, 0, 1, 0, 1};
    return s;
}
void symAdd(inout Sym3 a, Sym3 b) {
    a.a00 += b.a00; a.a01 += b.a01; a.a02 += b.a02;
    a.a11 += b.a11; a.a12 += b.a12; a.a22 += b.a22;
}
void symSub(inout Sym3 a, Sym3 b) {
    a.a00 -= b.a00; a.a01 -= b.a01; a.a02 -= b.a02;
    a.a11 -= b.a11; a.a12 -= b.a12; a.a22 -= b.a22;
}
float3 mulSym3(Sym3 m, float3 v) {
    return float3(m.a00 * v.x + m.a01 * v.y + m.a02 * v.z,
                  m.a01 * v.x + m.a11 * v.y + m.a12 * v.z,
                  m.a02 * v.x + m.a12 * v.y + m.a22 * v.z);
}
Sym3 symSand(Sym3 m, Sym3 h) {
    float3 c0 = float3(m.a00, m.a01, m.a02);
    float3 c1 = float3(m.a01, m.a11, m.a12);
    float3 c2 = float3(m.a02, m.a12, m.a22);
    float3 hc0 = mulSym3(h, c0);
    float3 hc1 = mulSym3(h, c1);
    float3 hc2 = mulSym3(h, c2);
    Sym3 r;
    r.a00 = dot(c0, hc0); r.a01 = dot(c0, hc1); r.a02 = dot(c0, hc2);
    r.a11 = dot(c1, hc1); r.a12 = dot(c1, hc2); r.a22 = dot(c2, hc2);
    return r;
}
Sym3 invertSym3(Sym3 a) {
    float s = max(max(abs(a.a00), abs(a.a11)), abs(a.a22));
    if (!(s > 0.0) || !isfinite(s)) return symZero();
    float is = 1.0 / s;
    float b00 = a.a00 * is, b01 = a.a01 * is, b02 = a.a02 * is;
    float b11 = a.a11 * is, b12 = a.a12 * is, b22 = a.a22 * is;
    float c00 = b11 * b22 - b12 * b12;
    float c01 = b02 * b12 - b01 * b22;
    float c02 = b01 * b12 - b02 * b11;
    float c11 = b00 * b22 - b02 * b02;
    float c12 = b01 * b02 - b00 * b12;
    float c22 = b00 * b11 - b01 * b01;
    float det = b00 * c00 + b01 * c01 + b02 * c02;
    Sym3 inv = symZero();
    if (det > 1e-11 && isfinite(det) && c00 > 0.0 && c11 > 0.0 && c22 > 0.0) {
        float id = is / det;
        inv.a00 = c00 * id; inv.a01 = c01 * id; inv.a02 = c02 * id;
        inv.a11 = c11 * id; inv.a12 = c12 * id; inv.a22 = c22 * id;
        return inv;
    }
    inv.a00 = a.a00 > 1e-12 ? 1.0 / a.a00 : 0.0;
    inv.a11 = a.a11 > 1e-12 ? 1.0 / a.a11 : 0.0;
    inv.a22 = a.a22 > 1e-12 ? 1.0 / a.a22 : 0.0;
    return inv;
}

uint groupIndex(uint3 g) { return g.x + 65535 * g.y; }
uint camDim() { return 3 * nc; }
uint scaleBase() { return 3 * (nc + np); }
uint offset(uint slot, uint i) { return slot * camDim() + i; }
uint groupCount(uint count) { return (count + 63) / 64; }
uint4 dispatchCount(uint count) {
    return uint4(min(count, 65535), (count + 65534) / 65535, 1, 0);
}
void setCgDispatches(bool active) {
    cg_dispatch[0] = dispatchCount(active ? groupCount(np) : 0);
    cg_dispatch[1] = dispatchCount(active ? nc : 0);
    cg_dispatch[2] = dispatchCount(active ? groupCount(camDim()) : 0);
    cg_dispatch[3] = dispatchCount(active ? groupCount(nc) : 0);
    cg_dispatch[4] = dispatchCount(active ? groupCount(camDim()) : 0);
    cg_dispatch[5] = dispatchCount(active ? groupCount(nc) : 0);
    cg_dispatch[6] = dispatchCount(active ? 1 : 0);
}
float3 read3(uint i) { return float3(vars[i], vars[i + 1], vars[i + 2]); }
float3 readPt(RWStructuredBuffer<float> buf, uint p) {
    uint i = 3 * p;
    return float3(buf[i], buf[i + 1], buf[i + 2]);
}
void putPt(RWStructuredBuffer<float> buf, uint p, float3 v) {
    uint i = 3 * p;
    buf[i] = v.x; buf[i + 1] = v.y; buf[i + 2] = v.z;
}
Sym3 readSym3(RWStructuredBuffer<float> buf, uint idx) {
    uint i = 6 * idx;
    Sym3 s = {buf[i], buf[i + 1], buf[i + 2], buf[i + 3], buf[i + 4], buf[i + 5]};
    return s;
}
void putSym3(RWStructuredBuffer<float> buf, uint idx, Sym3 s) {
    uint i = 6 * idx;
    buf[i] = s.a00; buf[i + 1] = s.a01; buf[i + 2] = s.a02;
    buf[i + 3] = s.a11; buf[i + 4] = s.a12; buf[i + 5] = s.a22;
}
float3 vec3(uint slot, uint i) {
    return float3(vec[offset(slot, i)], vec[offset(slot, i + 1)], vec[offset(slot, i + 2)]);
}
void put3(uint slot, uint i, float3 v) {
    vec[offset(slot, i)] = v.x; vec[offset(slot, i + 1)] = v.y; vec[offset(slot, i + 2)] = v.z;
}
float4 reduce64(float4 v, uint lane) {
    sum64[lane] = v;
    GroupMemoryBarrierWithGroupSync();
    for (uint stride = 32; stride > 0; stride >>= 1) {
        if (lane < stride) sum64[lane] += sum64[lane + stride];
        GroupMemoryBarrierWithGroupSync();
    }
    return sum64[0];
}
float scaleDiagonal(float4 ds, float4 rw) {
    float h = rw.w * ds.w * ds.w * dot(ds.xyz, ds.xyz);
    return h + f0 * max(h, 1e-8);
}
// Unit-direction projection avoids FP32 cancellation when damping is tiny relative to h.
float3 reducedProduct(uint i, float4 ds, float4 rw, float3 diff) {
    float wss = rw.w * ds.w * ds.w;
    if (i != 0 || u4 != 0) {
        float r2 = dot(ds.xyz, ds.xyz);
        if (r2 > 0.0) {
            float h = wss * r2;
            float hd = f0 * max(h, 1e-8);
            float q = hd / (h + hd);
            float3 u = ds.xyz * rsqrt(r2);
            float proj = dot(u, diff);
            diff = (diff - u * proj) + u * (q * proj);
        }
    }
    return wss * diff;
}
float3 obsRhs(uint i, float4 ds, float4 rw) {
    float ws = rw.w * ds.w;
    float3 r = rw.xyz;
    if (i != 0 || u4 != 0) {
        float wss = ws * ds.w;
        float r2 = dot(ds.xyz, ds.xyz);
        if (r2 > 0.0) {
            float h = wss * r2;
            float hd = f0 * max(h, 1e-8);
            float q = hd / (h + hd);
            float3 u = ds.xyz * rsqrt(r2);
            float proj = dot(u, r);
            r = (r - u * proj) + u * (q * proj);
        }
    }
    return ws * r;
}
Sym3 obsMat(uint i, float4 ds, float4 rw) {
    float wss = rw.w * ds.w * ds.w;
    float r2 = dot(ds.xyz, ds.xyz);
    Sym3 m = symZero();
    if ((i == 0 && u4 == 0) || !(r2 > 0.0)) {
        m.a00 = wss; m.a11 = wss; m.a22 = wss;
        return m;
    }
    float h = wss * r2;
    float hd = f0 * max(h, 1e-8);
    float beta = h / (h + hd);
    float q = hd / (h + hd);
    float3 u = ds.xyz * rsqrt(r2);
    // u.y^2 + u.z^2 replaces (1 - u.x^2) so diagonal entries stay non-negative in FP32.
    m.a00 = wss * (u.y * u.y + u.z * u.z + q * u.x * u.x);
    m.a11 = wss * (u.x * u.x + u.z * u.z + q * u.y * u.y);
    m.a22 = wss * (u.x * u.x + u.y * u.y + q * u.z * u.z);
    m.a01 = -wss * beta * u.x * u.y;
    m.a02 = -wss * beta * u.x * u.z;
    m.a12 = -wss * beta * u.y * u.z;
    return m;
}
float3 priorResidual(uint i, float3 c) {
    float4 x = prior[4 * i], y = prior[4 * i + 1], z = prior[4 * i + 2];
    return float3(dot(x.xyz, c) - x.w, dot(y.xyz, c) - y.w, dot(z.xyz, c) - z.w);
}
float priorWeight(float s, float cauchy) {
    return cauchy > 0 ? 1.0 / (1.0 + s / (cauchy * cauchy)) :
                         (s <= f0 * f0 ? 1.0 : f0 / sqrt(s));
}
float priorCost(float s, float cauchy) {
    return cauchy > 0 ? cauchy * cauchy * log(1.0 + s / (cauchy * cauchy)) :
                         (s <= f0 * f0 ? s : 2.0 * f0 * sqrt(s) - f0 * f0);
}
float3 priorJTr(uint i, float3 r) {
    float4 x = prior[4 * i], y = prior[4 * i + 1], z = prior[4 * i + 2];
    return x.xyz * r.x + y.xyz * r.y + z.xyz * r.z;
}
float3 priorDiag(uint i) {
    float4 x = prior[4 * i], y = prior[4 * i + 1], z = prior[4 * i + 2];
    return x.xyz * x.xyz + y.xyz * y.xyz + z.xyz * z.xyz;
}
Sym3 priorSym3(uint i, float w) {
    float4 x = prior[4 * i], y = prior[4 * i + 1], z = prior[4 * i + 2];
    Sym3 s;
    s.a00 = w * (x.x * x.x + y.x * y.x + z.x * z.x);
    s.a01 = w * (x.x * x.y + y.x * y.y + z.x * z.y);
    s.a02 = w * (x.x * x.z + y.x * y.z + z.x * z.z);
    s.a11 = w * (x.y * x.y + y.y * y.y + z.y * z.y);
    s.a12 = w * (x.y * x.z + y.y * y.z + z.y * z.z);
    s.a22 = w * (x.z * x.z + y.z * y.z + z.z * z.z);
    return s;
}
float3 priorJTJ(uint i, float3 v) {
    float4 x = prior[4 * i], y = prior[4 * i + 1], z = prior[4 * i + 2];
    return priorJTr(i, float3(dot(x.xyz, v), dot(y.xyz, v), dot(z.xyz, v)));
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_linearize(uint3 gid : SV_GroupID, uint3 lid : SV_GroupThreadID) {
    uint i = groupIndex(gid) * 64 + lid.x;
    if (i >= no) return;
    uint2 o = obs[i];
    float3 d = read3(3 * (nc + o.y)) - read3(3 * o.x) - ray[2 * i + 1].xyz;
    float s = exp(vars[scaleBase() + i]);
    float3 r = ray[2 * i].xyz - s * d;
    float length_r = length(r);
    float w = ray[2 * i].w * (length_r > f0 ? f0 / length_r : 1.0);
    delta_scale[i] = float4(d, s);
    residual_weight[i] = float4(r, w);
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_points(uint3 gid : SV_GroupID, uint3 lid : SV_GroupThreadID) {
    if (mode == 1 && cg_state[1].x > 0.5) return;
    uint point = groupIndex(gid) * 64 + lid.x;
    if (point >= np) return;
    uint node = nc + point;
    if (mode == 3) {
        float3 dp = readPt(pt_w, point);
        uint base = 3 * node;
        vars[base] += dp.x; vars[base + 1] += dp.y; vars[base + 2] += dp.z;
        return;
    }
    if (mode == 0) {
        float3 gp = float3(0, 0, 0);
        float diag_w = 0.0;
        Sym3 hpp = symZero();
        for (uint j = ranges[node]; j < ranges[node + 1]; j++) {
            uint i = adjacency[j];
            float4 ds = delta_scale[i], rw = residual_weight[i];
            gp += obsRhs(i, ds, rw);
            diag_w += rw.w * ds.w * ds.w;
            symAdd(hpp, obsMat(i, ds, rw));
        }
        if (!(diag_w > 0.0)) {
            putSym3(pt_hinv, point, symZero());
            putPt(pt_rhs, point, float3(0, 0, 0));
            return;
        }
        float damp = f0 * max(diag_w, 1e-8);
        hpp.a00 += damp; hpp.a11 += damp; hpp.a22 += damp;
        putSym3(pt_hinv, point, invertSym3(hpp));
        putPt(pt_rhs, point, gp);
        return;
    }
    // mode 1: w_p = H_pp^-1 * sum(M_i * p_c); mode 2: dp_p = H_pp^-1 * (g_p + sum(M_i * dx_c)).
    uint slot = mode == 1 ? 5 : 2;
    float3 acc = mode == 2 ? readPt(pt_rhs, point) : float3(0, 0, 0);
    for (uint j = ranges[node]; j < ranges[node + 1]; j++) {
        uint i = adjacency[j];
        uint2 o = obs[i];
        float3 c = vec3(slot, 3 * o.x);
        acc += reducedProduct(i, delta_scale[i], residual_weight[i], c);
    }
    putPt(pt_w, point, mulSym3(readSym3(pt_hinv, point), acc));
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_nodes(uint3 gid : SV_GroupID, uint3 lid : SV_GroupThreadID) {
    if (mode == 1 && cg_state[1].x > 0.5) return;
    uint node = groupIndex(gid);
    if (node >= nc) return;
    float3 acc = float3(0, 0, 0), diagonal = float3(0, 0, 0);
    Sym3 scc = symZero();
    for (uint j = ranges[node] + lid.x; j < ranges[node + 1]; j += 64) {
        uint i = adjacency[j];
        uint2 o = obs[i];
        float4 ds = delta_scale[i], rw = residual_weight[i];
        if (mode == 0) {
            Sym3 m = obsMat(i, ds, rw);
            Sym3 hinv = readSym3(pt_hinv, o.y);
            float3 gp = readPt(pt_rhs, o.y);
            acc += -obsRhs(i, ds, rw) + mulSym3(m, mulSym3(hinv, gp));
            diagonal += rw.w * ds.w * ds.w;
            symAdd(scc, m);
            symSub(scc, symSand(m, hinv));
        } else {
            float3 c = vec3(5, 3 * node);
            float3 w = readPt(pt_w, o.y);
            acc += reducedProduct(i, ds, rw, c - w);
        }
    }
    for (uint j = prior_ranges[node] + lid.x; j < prior_ranges[node + 1]; j += 64) {
        uint i = prior_adjacency[j];
        float3 r = priorResidual(i, read3(3 * node));
        float w = priorWeight(dot(r, r), prior[4 * i + 3].x);
        if (mode == 0) {
            acc -= w * priorJTr(i, r);
            diagonal += w * priorDiag(i);
            symAdd(scc, priorSym3(i, w));
        } else {
            acc += w * priorJTJ(i, vec3(5, 3 * node));
        }
    }
    float3 reduced = reduce64(float4(acc, 0), lid.x).xyz;
    float3 reduced_diagonal = mode == 0 ? reduce64(float4(diagonal, 0), lid.x).xyz : float3(0, 0, 0);
    float4 scc0 = mode == 0 ? reduce64(float4(scc.a00, scc.a01, scc.a02, scc.a11), lid.x) : float4(0, 0, 0, 0);
    float2 scc1 = mode == 0 ? reduce64(float4(scc.a12, scc.a22, 0, 0), lid.x).xy : float2(0, 0);
    if (lid.x != 0) return;
    uint base = 3 * node;
    if (mode == 0) {
        bool dead = !(reduced_diagonal.x > 0) && !(reduced_diagonal.y > 0) &&
                    !(reduced_diagonal.z > 0);
        bool pinned = (node == 0 && u6 == 0) || dead;
        if (pinned) {
            put3(0, base, float3(0, 0, 0));
            put3(1, base, float3(1, 1, 1));
            putSym3(cam_precond, node, symIdentity());
        } else {
            Sym3 full;
            full.a00 = max(scc0.x, 0.0) + f0 * max(reduced_diagonal.x, 1e-8);
            full.a01 = scc0.y; full.a02 = scc0.z;
            full.a11 = max(scc0.w, 0.0) + f0 * max(reduced_diagonal.y, 1e-8);
            full.a12 = scc1.x;
            full.a22 = max(scc1.y, 0.0) + f0 * max(reduced_diagonal.z, 1e-8);
            put3(0, base, reduced);
            put3(1, base, reduced_diagonal);
            putSym3(cam_precond, node, invertSym3(full));
        }
    } else {
        float3 diag = vec3(1, base);
        float3 x = vec3(5, base);
        float3 result = (node == 0 && u6 == 0 ? float3(0, 0, 0) : reduced) +
                        f0 * max(diag, 1e-8) * x;
        put3(6, base, result);
    }
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_scale_update(uint3 gid : SV_GroupID, uint3 lid : SV_GroupThreadID) {
    uint i = groupIndex(gid) * 64 + lid.x;
    if (i >= no) return;
    uint si = scaleBase() + i;
    if (mode == 0) {
        uint2 o = obs[i];
        float4 ds = delta_scale[i], rw = residual_weight[i];
        float3 diff = vec3(2, 3 * o.x) - readPt(pt_w, o.y);
        float wss = rw.w * ds.w * ds.w;
        float rhs = rw.w * ds.w * dot(ds.xyz, rw.xyz);
        float step = i == 0 && u4 == 0 ? 0.0 : (rhs + wss * dot(ds.xyz, diff)) / scaleDiagonal(ds, rw);
        residual_weight[i].x = clamp(vars[si] + clamp(step, -2.0, 2.0), -20.0, 20.0);
    } else {
        vars[si] = residual_weight[i].x;
    }
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_vector(uint3 gid : SV_GroupID, uint3 lid : SV_GroupThreadID) {
    if ((mode == 1 || mode == 2) && cg_state[1].x > 0.5) return;
    uint c = groupIndex(gid) * 64 + lid.x;
    if (c >= nc) return;
    uint base = 3 * c;
    if (mode == 0) {
        float3 r = vec3(0, base);
        float3 z = mulSym3(readSym3(cam_precond, c), r);
        put3(2, base, float3(0, 0, 0));
        put3(3, base, r);
        put3(4, base, z);
        put3(5, base, z);
    } else if (mode == 1) {
        float alpha = cg_state[0].y;
        float3 r = vec3(3, base) - alpha * vec3(6, base);
        put3(2, base, vec3(2, base) + alpha * vec3(5, base));
        put3(3, base, r);
        put3(4, base, mulSym3(readSym3(cam_precond, c), r));
    } else if (mode == 2) {
        put3(5, base, vec3(4, base) + cg_state[0].z * vec3(5, base));
    } else if (mode == 3) {
        put3(7, base, read3(base) + vec3(2, base));
    } else {
        float3 t = vec3(7, base);
        vars[base] = t.x; vars[base + 1] = t.y; vars[base + 2] = t.z;
    }
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_reduce(uint3 gid : SV_GroupID, uint3 lid : SV_GroupThreadID) {
    if (u5 != 0 && cg_state[1].x > 0.5) return;
    uint group = groupIndex(gid), i = group * 64 + lid.x;
    float4 v = float4(0, 0, 0, 0);
    if (mode == 0 && i < camDim()) {
        float r = vec[offset(3, i)];
        v.xy = float2(r * vec[offset(4, i)], r * r);
    } else if (mode == 1 && i < camDim()) {
        v.x = vec[offset(5, i)] * vec[offset(6, i)];
    } else if (mode >= 2) {
        if (i < no) {
            uint2 o = obs[i];
            uint cb = 3 * o.x, pb = 3 * (nc + o.y), si = scaleBase() + i;
            float3 c, p;
            float s;
            if (mode == 2) {
                c = read3(cb); p = read3(pb); s = exp(vars[si]);
            } else {
                c = vec3(7, cb); p = read3(pb) + readPt(pt_w, o.y); s = exp(residual_weight[i].x);
            }
            float n = length(ray[2 * i].xyz - s * (p - c - ray[2 * i + 1].xyz));
            v.x += 0.5 * ray[2 * i].w * (n <= f0 ? n * n : 2 * f0 * n - f0 * f0);
        }
        if (i < u7) {
            float3 c = mode == 2 ? read3(3 * prior_camera[i]) : vec3(7, 3 * prior_camera[i]);
            float3 r = priorResidual(i, c);
            v.x += 0.5 * priorCost(dot(r, r), prior[4 * i + 3].x);
        }
        if (mode == 3 && i == 0) v.y = cg_state[1].w;
    }
    v = reduce64(v, lid.x);
    if (lid.x == 0) partial[group] = v;
}

[shader("compute")] [numthreads(64, 1, 1)]
void gp_cg_scalar(uint3 lid : SV_GroupThreadID) {
    if (mode != 0 && cg_state[1].x > 0.5) return;
    float4 v = float4(0, 0, 0, 0);
    for (uint i = lid.x; i < (camDim() + 63) / 64; i += 64) v += partial[i];
    v = reduce64(v, lid.x);
    if (lid.x != 0) return;
    if (mode == 0) {
        float status = v.y == 0 ? 1.0 : (!isfinite(v.y) || !isfinite(v.x) ? 2.0 : 0.0);
        cg_state[0] = float4(v.x, 0, 0, f0 * f0 * v.y);
        cg_state[1] = float4(status != 0 || !(v.x > 0) ? 1.0 : 0.0, 0, v.y, status);
    } else if (mode == 1) {
        float rho = cg_state[0].x;
        float alpha = rho / v.x;
        if (!(v.x > 0) || !isfinite(v.x) || !isfinite(alpha)) cg_state[1].x = 1;
        else cg_state[0].y = alpha;
    } else {
        float rho = cg_state[0].x;
        cg_state[1].y += 1;
        if (!isfinite(v.y) || v.y <= cg_state[0].w || !(v.x > 0) || !isfinite(v.x)) {
            cg_state[1].x = 1;
        } else {
            cg_state[0].z = v.x / rho;
            cg_state[0].x = v.x;
        }
    }
    setCgDispatches(cg_state[1].x <= 0.5);
}
