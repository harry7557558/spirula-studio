#pragma once

#include <cuda_fp16.h>
#include <cuda_runtime.h>

struct vec3
{
	float x, y, z;
	__host__ __device__ __forceinline__ vec3() {}
	__host__ __device__ __forceinline__ constexpr explicit vec3(const float s) : x(s), y(s), z(s) {}
	__host__ __device__ __forceinline__ constexpr vec3(const float x_, const float y_, const float z_)
		: x(x_), y(y_), z(z_) {}
	__host__ __device__ __forceinline__ constexpr float& operator[](const int i)
	{
		switch (i)
		{
		default:
		case 0: return x;
		case 1: return y;
		case 2: return z;
		}
	}
	__host__ __device__ __forceinline__ constexpr const float& operator[](const int i) const
	{
		switch (i)
		{
		default:
		case 0: return x;
		case 1: return y;
		case 2: return z;
		}
	}
	__host__ __device__ __forceinline__ constexpr vec3& operator+=(const vec3& v)
	{
		x += v.x;
		y += v.y;
		z += v.z;
		return *this;
	}
	__host__ __device__ __forceinline__ constexpr vec3& operator+=(const float s)
	{
		x += s;
		y += s;
		z += s;
		return *this;
	}
	__host__ __device__ __forceinline__ constexpr vec3& operator*=(const float s)
	{
		x *= s;
		y *= s;
		z *= s;
		return *this;
	}
};

__host__ __device__ __forceinline__ constexpr vec3 operator+(const vec3& a, const vec3& b)
{
	return vec3(a.x + b.x, a.y + b.y, a.z + b.z);
}
__host__ __device__ __forceinline__ constexpr vec3 operator-(const vec3& a, const vec3& b)
{
	return vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}
__host__ __device__ __forceinline__ constexpr vec3 operator*(const vec3& a, const vec3& b)
{
	return vec3(a.x * b.x, a.y * b.y, a.z * b.z);
}
__host__ __device__ __forceinline__ constexpr vec3 operator*(const vec3& v, const float s)
{
	return vec3(v.x * s, v.y * s, v.z * s);
}
__host__ __device__ __forceinline__ constexpr vec3 operator*(const float s, const vec3& v)
{
	return vec3(s * v.x, s * v.y, s * v.z);
}

__host__ __device__ __forceinline__ constexpr float dot(const vec3& a, const vec3& b)
{
	const vec3 p(a * b);
	return p.x + p.y + p.z;
}

__host__ __device__ __forceinline__ constexpr vec3 max(const vec3& v, const float s)
{
	return vec3(v.x < s ? s : v.x, v.y < s ? s : v.y, v.z < s ? s : v.z);
}

struct vec4
{
	float x, y, z, w;
	__host__ __device__ __forceinline__ vec4() {}
	__host__ __device__ __forceinline__ constexpr explicit vec4(const float s) : x(s), y(s), z(s), w(s) {}
	__host__ __device__ __forceinline__ constexpr vec4(const float x_, const float y_, const float z_, const float w_)
		: x(x_), y(y_), z(z_), w(w_) {}
	__host__ __device__ __forceinline__ constexpr vec4& operator-=(const vec4& v)
	{
		const vec4 b(v);
		return *this = vec4(x - b.x, y - b.y, z - b.z, w - b.w);
	}
	__host__ __device__ __forceinline__ constexpr vec4& operator*=(const vec4& v)
	{
		const vec4 b(v);
		return *this = vec4(x * b.x, y * b.y, z * b.z, w * b.w);
	}
	__host__ __device__ __forceinline__ constexpr vec4& operator*=(const float s)
	{
		const vec4 b(s);
		return *this = vec4(x * b.x, y * b.y, z * b.z, w * b.w);
	}
};

__host__ __device__ __forceinline__ constexpr vec4 operator-(const vec4& a, const vec4& b) { return vec4(a) -= b; }
__host__ __device__ __forceinline__ constexpr vec4 operator*(const vec4& a, const vec4& b) { return vec4(a) *= b; }
__host__ __device__ __forceinline__ constexpr vec4 operator*(const vec4& v, const float s) { return vec4(v) *= s; }

__host__ __device__ __forceinline__ constexpr float dot(const vec4& a, const vec4& b)
{
	const vec4 p(a * b);
	return (p.x + p.y) + (p.z + p.w);
}

struct mat3
{
	// Indexed by column, then row.
	vec3 value[3];
	__host__ __device__ __forceinline__ mat3() {}
	__host__ __device__ __forceinline__ constexpr explicit mat3(const float s)
		: value{vec3(s, 0.f, 0.f), vec3(0.f, s, 0.f), vec3(0.f, 0.f, s)} {}
	__host__ __device__ __forceinline__ constexpr mat3(const float x0, const float y0, const float z0,
		const float x1, const float y1, const float z1, const float x2, const float y2, const float z2)
		: value{vec3(x0, y0, z0), vec3(x1, y1, z1), vec3(x2, y2, z2)} {}
	__host__ __device__ __forceinline__ constexpr mat3(const vec3& c0, const vec3& c1, const vec3& c2)
		: value{c0, c1, c2} {}
	__host__ __device__ __forceinline__ constexpr vec3& operator[](const int c)
	{
		return value[c];
	}
	__host__ __device__ __forceinline__ constexpr const vec3& operator[](const int c) const
	{
		return value[c];
	}
};

__host__ __device__ __forceinline__ mat3 transpose(const mat3& m)
{
	mat3 r;
	r[0][0] = m[0][0];
	r[0][1] = m[1][0];
	r[0][2] = m[2][0];
	r[1][0] = m[0][1];
	r[1][1] = m[1][1];
	r[1][2] = m[2][1];
	r[2][0] = m[0][2];
	r[2][1] = m[1][2];
	r[2][2] = m[2][2];
	return r;
}

template <int Stride>
__forceinline__ __device__ float transformDot3(const float3& p, const float* coefficients)
{
	return coefficients[0] * p.x + coefficients[Stride] * p.y + coefficients[2 * Stride] * p.z;
}

__forceinline__ __device__ float2 transformPoint4x3XY(const float3& p, const float* matrix)
{
	return {transformDot3<4>(p, matrix) + matrix[12], transformDot3<4>(p, matrix + 1) + matrix[13]};
}

__forceinline__ __device__ float transformPoint4x3Z(const float3& p, const float* matrix)
{
	return transformDot3<4>(p, matrix + 2) + matrix[14];
}

__forceinline__ __device__ float3 transformPoint4x3(const float3& p, const float* matrix)
{
	const float2 xy = transformPoint4x3XY(p, matrix);
	return {xy.x, xy.y, transformPoint4x3Z(p, matrix)};
}

__forceinline__ __device__ float3 transformVec4x3Transpose(const float3& p, const float* matrix)
{
	return {transformDot3<1>(p, matrix), transformDot3<1>(p, matrix + 4), transformDot3<1>(p, matrix + 8)};
}

__forceinline__ __device__ vec3 dnormvdv(const vec3 direction, const vec3 gradient, const float inv_len)
{
	const vec3 tangent = gradient - dot(direction, gradient) * direction;
	return inv_len * tangent;
}

__device__ __forceinline__ float rcpApprox(const float x)
{
	float y;
	asm("rcp.approx.ftz.f32 %0, %1;" : "=f"(y) : "f"(x));
	return y;
}

__device__ __forceinline__ float sqrtApprox(const float x)
{
	float y;
	asm("sqrt.approx.ftz.f32 %0, %1;" : "=f"(y) : "f"(x));
	return y;
}

__device__ __forceinline__ float rsqrtApprox(const float x)
{
	float y;
	asm("rsqrt.approx.ftz.f32 %0, %1;" : "=f"(y) : "f"(x));
	return y;
}

__device__ __forceinline__ float divApprox(const float a, const float b)
{
	float y;
	asm("div.approx.ftz.f32 %0, %1, %2;" : "=f"(y) : "f"(a), "f"(b));
	return y;
}

constexpr float kLog2e = 1.4426950408889634f, kLn2 = 0.6931471805599453f;

__device__ __forceinline__ float exp2Approx(const float x)
{
	float y;
	asm("ex2.approx.ftz.f32 %0, %1;" : "=f"(y) : "f"(x));
	return y;
}

__device__ __forceinline__ float expApprox(const float x)
{
	return exp2Approx(x * kLog2e);
}

__device__ __forceinline__ float log2Approx(const float x)
{
	float y;
	asm("lg2.approx.ftz.f32 %0, %1;" : "=f"(y) : "f"(x));
	return y;
}

__device__ __forceinline__ float logApprox(const float x)
{
	return log2Approx(x) * kLn2;
}

__device__ __forceinline__ float sigmoidApprox(const float x)
{
	return rcpApprox(1.0f + expApprox(-x));
}

__device__ __forceinline__ float logitApprox(const float y)
{
	return logApprox(divApprox(y, 1.0f - y));
}

__device__ __forceinline__ float minPropagateNaN(float a, float b) { return (isnan(a) || a < b) ? a : b; }
__device__ __forceinline__ float maxPropagateNaN(float a, float b) { return (isnan(a) || a > b) ? a : b; }


__device__ __forceinline__ __half2 h2exp2Approx(const __half2 input)
{
	__half2 output;
	asm("ex2.approx.f16x2 %0, %1;"
		: "=r"(*reinterpret_cast<unsigned int*>(&output))
		: "r"(*reinterpret_cast<const unsigned int*>(&input)));
	return output;
}
