// The longest row of the inverse shape matrix is the shortest world axis.
// A surfel's third row is already its unit normal.
int planar_axis(float3x3 shape, bool surfel) {
    if (surfel) return 2;
    float x = dot(shape[0], shape[0]);
    float y = dot(shape[1], shape[1]);
    float z = dot(shape[2], shape[2]);
    return x >= y && x >= z ? 0 : (y >= z ? 1 : 2);
}

[CudaDeviceExport]
float4 planar_fragment(float3 mean, float3x3 shape, float3 origin, bool surfel) {
    float3 axis = shape[planar_axis(shape, surfel)];
    float3 n = axis * rsqrt(max(dot(axis, axis), 1e-30f));
    float distance = dot(n, origin - mean);
    return distance < 0.f ? float4(-n, -distance) : float4(n, distance);
}

[CudaDeviceExport]
void planar_fragment_vjp(float3 mean, float3x3 shape, float3 origin, bool surfel,
                         float4 gradient, out float3 v_mean, out float3x3 v_shape) {
    int index = planar_axis(shape, surfel);
    float3 axis = shape[index];
    float inv = rsqrt(max(dot(axis, axis), 1e-30f));
    float3 n = axis * inv;
    float sign = dot(n, origin - mean) < 0.f ? -1.f : 1.f;
    float3 v_n = sign * (gradient.xyz + gradient.w * (origin - mean));
    v_mean = -sign * gradient.w * n;
    v_shape = float3x3(0.f);
    v_shape[index] = (v_n - n * dot(v_n, n)) * inv;
}

float planar_depth(float4 plane, float3 ray) {
    float denominator = -dot(plane.xyz, ray);
    if (!(denominator > 1e-3f * length(plane.xyz)) || !(denominator > 1e-5f))
        return 0.f;
    float depth = plane.w / denominator;
    return depth > 1e-5f && depth < 1e8f ? depth : 0.f;
}

[CudaDeviceExport]
float3 planar_ray(float2 pixel, float4 intrinsics) {
    return float3((pixel - intrinsics.zw) / intrinsics.xy, 1.f);
}

float2 planar_project(float3 point, float4 intrinsics) {
    return intrinsics.xy * (point.xy / point.z) + intrinsics.zw;
}

float3 planar_project_vjp(float3 point, float4 intrinsics, float2 gradient) {
    float2 xy = gradient * intrinsics.xy / point.z;
    return float3(xy, -dot(xy, point.xy) / point.z);
}

[CudaDeviceExport]
float3 planar_rotate(float4 r0, float4 r1, float4 r2, float3 x) {
    return float3(dot(r0.xyz, x), dot(r1.xyz, x), dot(r2.xyz, x));
}

[CudaDeviceExport]
float3 planar_inverse(float4 r0, float4 r1, float4 r2, float3 x) {
    return r0.xyz * x.x + r1.xyz * x.y + r2.xyz * x.z;
}

[CudaDeviceExport]
float2 planar_input(float4 plane, float3 ray, float alpha, float gray, bool valid) {
    if (!valid || !(alpha >= 0.5f) || !isfinite(gray)) return float2(0.f);
    return float2(planar_depth(plane, ray), gray);
}

// Local plane-prediction residual: exact zero on any tilted plane and
// scale-invariant across foreground and background depths.
float planar_edge(float2 a, float4 plane, int x, int y, int width, int height,
                  float2* reference, float4 intr, out float4 gradient) {
    gradient = float4(0.f);
    float loss = 0.f;
    float len = length(plane.xyz);
    for (int k = 0; k < 4; ++k) {
        int nx = x + (k == 0 ? -1 : (k == 1 ? 1 : 0));
        int ny = y + (k == 2 ? -1 : (k == 3 ? 1 : 0));
        if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
        float2 b = reference[ny * width + nx];
        if (b.x <= 0.f) continue;
        float3 ray_q = planar_ray(float2(nx, ny) + 0.5f, intr);
        float denom_q = -dot(plane.xyz, ray_q);
        if (!(denom_q > 1e-3f * len) || !(denom_q > 1e-5f)) continue;
        float pred = plane.w / denom_q;
        if (!(pred > 1e-5f && pred < 1e8f)) continue;
        float diff = pred - b.x;
        float sum = pred + b.x;
        float weight = 0.25f * exp(-10.f * abs(a.y - b.y));
        loss += weight * (2.f * abs(diff) / sum);
        if (abs(diff) > 1e-6f * sum) {
            float v_pred = weight * (diff > 0.f ? 4.f : -4.f) * b.x / (sum * sum);
            gradient += float4(ray_q * pred, 1.f) * (v_pred / denom_q);
        }
    }
    return loss;
}

bool planar_sample(float2* image, int width, int height, float2 pixel,
                   out float2 value, out float2 dx, out float2 dy) {
    value = dx = dy = float2(0.f);
    float2 xy = pixel - 0.5f;
    if (!all(xy >= 0.f) || !all(xy < float2(width - 1, height - 1))) return false;
    int2 base = int2(xy);
    int i = base.y * width + base.x;
    float2 a = image[i], b = image[i+1], c = image[i+width], d = image[i+width+1];
    if (min(min(a.x, b.x), min(c.x, d.x)) <= 0.f) return false;
    float2 f = xy - float2(base);
    value = lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
    dx = lerp(b-a, d-c, f.y);
    dy = lerp(c-a, d-b, f.x);
    return true;
}

float planar_ncc(float2* reference, float2* neighbor, int index, int width, int height,
                 int nw, int nh, float4 intr, float4 ni, float3 normal, float distance,
                 float4 r0, float4 r1, float4 r2, out float4 gradient) {
    gradient = float4(0.f);
    int x = index % width, y = index / width;
    if (x < 2 || y < 2 || x+2 >= width || y+2 >= height) return 0.f;
    float2 samples[25];
    float2 derivatives[25];
    float2 mean = float2(0.f);
    float3 translation = float3(r0.w, r1.w, r2.w);
    for (int k = 0; k < 25; ++k) {
        int2 offset = int2(k%5-2, k/5-2);
        float2 a = reference[index + offset.y*width + offset.x];
        float3 ray = planar_ray(float2(int2(x,y)+offset) + 0.5f, intr);
        float depth = planar_depth(float4(normal, distance), ray);
        if (a.x <= 0.f || depth <= 0.f) return 0.f;
        float3 point = planar_rotate(r0,r1,r2, ray*depth) + translation;
        float2 b, dx, dy;
        if (!(point.z > 1e-5f) ||
            !planar_sample(neighbor, nw, nh, planar_project(point,ni), b, dx, dy))
            return 0.f;
        samples[k] = float2(a.y, b.y);
        mean += samples[k];
        derivatives[k] = float2(dx.y,dy.y);
    }
    mean /= 25.f;
    float2 variance = float2(0.f);
    float covariance = 0.f;
    for (int k = 0; k < 25; ++k) {
        samples[k] -= mean;
        variance += samples[k]*samples[k];
        covariance += samples[k].x*samples[k].y;
    }
    if (!all(variance > 25.f*1e-5f)) return 0.f;
    float inv = rsqrt(variance.x*variance.y);
    float ncc = covariance * inv;
    if (!(abs(ncc) < 1.f)) return 0.f;
    for (int k = 0; k < 25; ++k) {
        int2 offset = int2(k%5-2, k/5-2);
        float3 ray = planar_ray(float2(int2(x,y)+offset) + 0.5f, intr);
        float denominator = -dot(normal, ray);
        float depth = distance / denominator;
        float3 point = planar_rotate(r0,r1,r2, ray*depth) + translation;
        float v_gray = ncc*samples[k].y/variance.y - inv*samples[k].x;
        float3 v_point = planar_project_vjp(point, ni, derivatives[k]*v_gray);
        float v_depth = dot(planar_rotate(r0,r1,r2,ray), v_point);
        gradient += float4(ray*depth, 1.f) * (v_depth / denominator);
    }
    return 1.f - ncc;
}

[CudaDeviceExport]
float3 planar_loss(float2* reference, float2* neighbor, int index, int width, int height,
                   int nw, int nh, float4 intr, float4 ni, float4 r0, float4 r1, float4 r2,
                   float4 plane, float3 weights, float tau, out float4 gradient) {
    gradient = float4(0.f);
    float3 losses = float3(0.f);
    float2 a = reference[index];
    if (a.x <= 0.f) return losses;
    int x = index % width, y = index / width;
    float2 pixel = float2(x,y) + 0.5f;
    float3 ray = planar_ray(pixel, intr);
    float v_depth = 0.f;
    if (weights.x > 0.f) {
        float4 v_plane_local;
        losses.x = planar_edge(a, plane, x, y, width, height, reference, intr, v_plane_local);
        gradient += weights.x * v_plane_local;
    }
    if (nw > 0 && (weights.y > 0.f || weights.z > 0.f)) {
        float3 t = float3(r0.w,r1.w,r2.w);
        float3 direction = planar_rotate(r0,r1,r2,ray);
        float3 point = direction*a.x + t;
        float2 b, dx, dy;
        if (point.z > 1e-5f && planar_sample(neighbor,nw,nh,planar_project(point,ni),b,dx,dy)) {
            float3 neighbor_ray = point / point.z;
            float3 back = planar_inverse(r0,r1,r2,neighbor_ray*b.x - t);
            float2 error = planar_project(back,intr) - pixel;
            float magnitude = length(error);
            if (back.z > 1e-5f && magnitude < tau) {
                if (weights.y > 0.f && magnitude > 1e-5f) {
                    losses.y = magnitude;
                    float3 v_back = planar_project_vjp(back,intr,error*(weights.y/magnitude));
                    float3 v_hit = planar_rotate(r0,r1,r2,v_back);
                    float v_z = dot(v_hit, neighbor_ray);
                    float2 v_uv = v_z*float2(dx.x,dy.x) + b.x*v_hit.xy/ni.xy;
                    v_depth += dot(direction,planar_project_vjp(point,ni,v_uv));
                }
                if (weights.z > 0.f) {
                    float4 v_patch;
                    losses.z = planar_ncc(reference,neighbor,index,width,height,nw,nh,intr,ni,
                                          plane.xyz,plane.w,r0,r1,r2,v_patch);
                    gradient += weights.z*v_patch;
                }
            }
        }
    }
    gradient += float4(ray*a.x, 1.f) * (v_depth / -dot(plane.xyz, ray));
    if (!all(isfinite(gradient))) gradient = float4(0.f);
    return losses * weights;
}
