#pragma once

#include <cassert>
#include <cfloat>

#include <immintrin.h>

#if !defined(__AVX2__)
#error Every project has to be compiled with /arch:AVX2, which also enables FMA.
#endif

namespace Math
{
	struct Vector2
	{
		float x;
		float y;
	};

	struct Vector3
	{
		float x;
		float y;
		float z;
	};

	struct alignas(16) Vector4
	{
		float x;
		float y;
		float z;
		float w;
	};

	// SIMD code shared by the functions of this library. Nothing outside of it uses this namespace.
	// The optimizer of MSVC 19.51 loses values around intrinsics that access a part of a register: _mm_movehl_ps, and the loads and
	// stores of 4 or 8 bytes. So this uses none of them, and Vector2 and Vector3 go through their elements.
	namespace Internal
	{
		// Elements that the vector does not have are 0.
		inline __m128 Load(const Vector2& vector)
		{
			return _mm_setr_ps(vector.x, vector.y, 0.0f, 0.0f);
		}

		inline __m128 Load(const Vector3& vector)
		{
			return _mm_setr_ps(vector.x, vector.y, vector.z, 0.0f);
		}

		inline __m128 Load(const Vector4& vector)
		{
			return _mm_load_ps(&vector.x);
		}

		inline Vector2 ToVector2(__m128 value)
		{
			return { _mm_cvtss_f32(value), _mm_cvtss_f32(_mm_permute_ps(value, _MM_SHUFFLE(1, 1, 1, 1))) };
		}

		inline Vector3 ToVector3(__m128 value)
		{
			return { _mm_cvtss_f32(value), _mm_cvtss_f32(_mm_permute_ps(value, _MM_SHUFFLE(1, 1, 1, 1))),
				_mm_cvtss_f32(_mm_permute_ps(value, _MM_SHUFFLE(2, 2, 2, 2))) };
		}

		inline Vector4 ToVector4(__m128 value)
		{
			Vector4 result;
			_mm_store_ps(&result.x, value);
			return result;
		}

		// Every element of the result is the dot product.
		inline __m128 Dot(__m128 a, __m128 b)
		{
			return _mm_dp_ps(a, b, 0xFF);
		}

		inline float Length(__m128 value)
		{
			return _mm_cvtss_f32(_mm_sqrt_ss(Dot(value, value)));
		}

		inline __m128 Normalize(__m128 value)
		{
			const __m128 squaredLength = Dot(value, value);

			// Outside of this range the squared length is zero, not exact or infinite, and so is the result.
			assert(_mm_cvtss_f32(squaredLength) >= FLT_MIN && _mm_cvtss_f32(squaredLength) <= FLT_MAX);
			return _mm_div_ps(value, _mm_sqrt_ps(squaredLength));
		}

		// Exactly a for t = 0 and b for t = 1, which a + (b - a) * t is not.
		inline __m128 Lerp(__m128 a, __m128 b, float t)
		{
			const __m128 weight = _mm_set1_ps(t);
			return _mm_fmadd_ps(weight, b, _mm_fnmadd_ps(weight, a, a));
		}

		// The fourth element is 0 if it is 0 in one of the vectors. Without FMA, which rounds only one of the two products, so that the
		// cross product of a vector with itself is exactly 0.
		inline __m128 Cross(__m128 a, __m128 b)
		{
			constexpr int c_yzx = _MM_SHUFFLE(3, 0, 2, 1);
			const __m128 zxy = _mm_sub_ps(_mm_mul_ps(a, _mm_permute_ps(b, c_yzx)), _mm_mul_ps(_mm_permute_ps(a, c_yzx), b));
			return _mm_permute_ps(zxy, c_yzx);
		}
	}

	inline Vector2 operator+(const Vector2& a, const Vector2& b)
	{
		return Internal::ToVector2(_mm_add_ps(Internal::Load(a), Internal::Load(b)));
	}

	inline Vector2 operator-(const Vector2& a, const Vector2& b)
	{
		return Internal::ToVector2(_mm_sub_ps(Internal::Load(a), Internal::Load(b)));
	}

	inline Vector2 operator*(const Vector2& vector, float scalar)
	{
		return Internal::ToVector2(_mm_mul_ps(Internal::Load(vector), _mm_set1_ps(scalar)));
	}

	inline Vector2 operator/(const Vector2& vector, float scalar)
	{
		return Internal::ToVector2(_mm_div_ps(Internal::Load(vector), _mm_set1_ps(scalar)));
	}

	inline float Dot(const Vector2& a, const Vector2& b)
	{
		return _mm_cvtss_f32(Internal::Dot(Internal::Load(a), Internal::Load(b)));
	}

	inline float Length(const Vector2& vector)
	{
		return Internal::Length(Internal::Load(vector));
	}

	inline Vector2 Normalize(const Vector2& vector)
	{
		return Internal::ToVector2(Internal::Normalize(Internal::Load(vector)));
	}

	inline Vector2 Lerp(const Vector2& a, const Vector2& b, float t)
	{
		return Internal::ToVector2(Internal::Lerp(Internal::Load(a), Internal::Load(b), t));
	}

	inline Vector3 operator+(const Vector3& a, const Vector3& b)
	{
		return Internal::ToVector3(_mm_add_ps(Internal::Load(a), Internal::Load(b)));
	}

	inline Vector3 operator-(const Vector3& a, const Vector3& b)
	{
		return Internal::ToVector3(_mm_sub_ps(Internal::Load(a), Internal::Load(b)));
	}

	inline Vector3 operator*(const Vector3& vector, float scalar)
	{
		return Internal::ToVector3(_mm_mul_ps(Internal::Load(vector), _mm_set1_ps(scalar)));
	}

	inline Vector3 operator/(const Vector3& vector, float scalar)
	{
		return Internal::ToVector3(_mm_div_ps(Internal::Load(vector), _mm_set1_ps(scalar)));
	}

	inline float Dot(const Vector3& a, const Vector3& b)
	{
		return _mm_cvtss_f32(Internal::Dot(Internal::Load(a), Internal::Load(b)));
	}

	// Right-handed: the cross product of the x and the y axis is the z axis.
	inline Vector3 Cross(const Vector3& a, const Vector3& b)
	{
		return Internal::ToVector3(Internal::Cross(Internal::Load(a), Internal::Load(b)));
	}

	inline float Length(const Vector3& vector)
	{
		return Internal::Length(Internal::Load(vector));
	}

	inline Vector3 Normalize(const Vector3& vector)
	{
		return Internal::ToVector3(Internal::Normalize(Internal::Load(vector)));
	}

	inline Vector3 Lerp(const Vector3& a, const Vector3& b, float t)
	{
		return Internal::ToVector3(Internal::Lerp(Internal::Load(a), Internal::Load(b), t));
	}

	inline Vector4 operator+(const Vector4& a, const Vector4& b)
	{
		return Internal::ToVector4(_mm_add_ps(Internal::Load(a), Internal::Load(b)));
	}

	inline Vector4 operator-(const Vector4& a, const Vector4& b)
	{
		return Internal::ToVector4(_mm_sub_ps(Internal::Load(a), Internal::Load(b)));
	}

	inline Vector4 operator*(const Vector4& vector, float scalar)
	{
		return Internal::ToVector4(_mm_mul_ps(Internal::Load(vector), _mm_set1_ps(scalar)));
	}

	inline Vector4 operator/(const Vector4& vector, float scalar)
	{
		return Internal::ToVector4(_mm_div_ps(Internal::Load(vector), _mm_set1_ps(scalar)));
	}

	inline float Dot(const Vector4& a, const Vector4& b)
	{
		return _mm_cvtss_f32(Internal::Dot(Internal::Load(a), Internal::Load(b)));
	}

	inline float Length(const Vector4& vector)
	{
		return Internal::Length(Internal::Load(vector));
	}

	inline Vector4 Normalize(const Vector4& vector)
	{
		return Internal::ToVector4(Internal::Normalize(Internal::Load(vector)));
	}

	inline Vector4 Lerp(const Vector4& a, const Vector4& b, float t)
	{
		return Internal::ToVector4(Internal::Lerp(Internal::Load(a), Internal::Load(b), t));
	}
}
