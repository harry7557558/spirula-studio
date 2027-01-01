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
