#pragma once

#include "Matrix4x4.h"

namespace Math
{
	// A rotation by an angle around a unit axis is { axis * sin(angle / 2), cos(angle / 2) }. q and -q are the same rotation.
	struct alignas(16) Quaternion
	{
		float x;
		float y;
		float z;
		float w;
	};

	namespace Internal
	{
		inline __m128 Load(const Quaternion& quaternion)
		{
			return _mm_load_ps(&quaternion.x);
		}

		inline Quaternion ToQuaternion(__m128 value)
		{
			Quaternion result;
			_mm_store_ps(&result.x, value);
			return result;
		}

		// Any other length scales what the quaternion rotates. Long chains of products drift away from it and need Normalize.
		inline bool IsUnit(__m128 quaternion)
		{
			constexpr float c_tolerance = 1e-3f;
			return std::abs(_mm_cvtss_f32(Dot(quaternion, quaternion)) - 1.0f) <= c_tolerance;
		}

		// The fourth element of the vector is 0, and so is the one of the result.
		inline __m128 Rotate(__m128 vector, __m128 quaternion)
		{
			const __m128 cross = Cross(quaternion, vector);
			const __m128 twice = _mm_add_ps(cross, cross);
			const __m128 w = _mm_permute_ps(quaternion, _MM_SHUFFLE(3, 3, 3, 3));
			return _mm_add_ps(_mm_fmadd_ps(w, twice, vector), Cross(quaternion, twice));
		}
	}

	// The axis can have any length except 0. The angle is in radians and turns like the one of RotationAxis.
	inline Quaternion QuaternionFromAxisAngle(const Vector3& axis, float angle)
	{
		const float halfAngle = angle * 0.5f;
		const Vector3 vector = Normalize(axis) * std::sin(halfAngle);
		return { vector.x, vector.y, vector.z, std::cos(halfAngle) };
	}

	// Applies a first and then b, like the product of two matrices. This is the Hamilton product b a.
	inline Quaternion operator*(const Quaternion& a, const Quaternion& b)
	{
		const __m128 value = Internal::Load(a);
		const __m128 wzyx = _mm_xor_ps(_mm_permute_ps(value, _MM_SHUFFLE(0, 1, 2, 3)), _mm_setr_ps(0.0f, -0.0f, 0.0f, -0.0f));
		const __m128 zwxy = _mm_xor_ps(_mm_permute_ps(value, _MM_SHUFFLE(1, 0, 3, 2)), _mm_setr_ps(0.0f, 0.0f, -0.0f, -0.0f));
		const __m128 yxwz = _mm_xor_ps(_mm_permute_ps(value, _MM_SHUFFLE(2, 3, 0, 1)), _mm_setr_ps(-0.0f, 0.0f, 0.0f, -0.0f));

		__m128 sum = _mm_mul_ps(_mm_set1_ps(b.w), value);
		sum = _mm_fmadd_ps(_mm_set1_ps(b.x), wzyx, sum);
		sum = _mm_fmadd_ps(_mm_set1_ps(b.y), zwxy, sum);
		sum = _mm_fmadd_ps(_mm_set1_ps(b.z), yxwz, sum);
		return Internal::ToQuaternion(sum);
	}

	inline Quaternion Normalize(const Quaternion& quaternion)
	{
		return Internal::ToQuaternion(Internal::Normalize(Internal::Load(quaternion)));
	}

	// The opposite rotation of a unit quaternion: q * Conjugate(q) turns nothing.
	inline Quaternion Conjugate(const Quaternion& quaternion)
	{
		return Internal::ToQuaternion(_mm_xor_ps(Internal::Load(quaternion), _mm_setr_ps(-0.0f, -0.0f, -0.0f, 0.0f)));
	}

	// Turns from a (t = 0) to b (t = 1) with constant speed and the smaller of the two possible angles. Both are unit quaternions.
	inline Quaternion Slerp(const Quaternion& a, const Quaternion& b, float t)
	{
		const __m128 start = Internal::Load(a);
		__m128 end = Internal::Load(b);
		assert(Internal::IsUnit(start) && Internal::IsUnit(end));
		assert(t >= 0.0f && t <= 1.0f);

		float cosine = _mm_cvtss_f32(Internal::Dot(start, end));
		if (cosine < 0.0f)
		{
			end = _mm_xor_ps(end, _mm_set1_ps(-0.0f));
			cosine = -cosine;
		}

		// The sine of a small angle is too close to 0 to divide by. Up to this angle (1.8 degrees between the quaternions) the
		// difference between the line and the arc is at most 3e-7.
		constexpr float c_maxArcCosine = 0.9995f;
		if (cosine > c_maxArcCosine)
		{
			return Internal::ToQuaternion(Internal::Normalize(Internal::Lerp(start, end, t)));
		}

		const float angle = std::acos(cosine);
		const float sine = std::sin(angle);
		const __m128 startWeight = _mm_set1_ps(std::sin((1.0f - t) * angle) / sine);
		const __m128 endWeight = _mm_set1_ps(std::sin(t * angle) / sine);
		return Internal::ToQuaternion(_mm_fmadd_ps(startWeight, start, _mm_mul_ps(endWeight, end)));
	}

	// The quaternion has to have the length 1.
	inline Vector3 Rotate(const Vector3& vector, const Quaternion& rotation)
	{
		const __m128 quaternion = Internal::Load(rotation);
		assert(Internal::IsUnit(quaternion));
		return Internal::ToVector3(Internal::Rotate(Internal::Load(vector), quaternion));
	}

	// The quaternion has to have the length 1.
	inline Matrix4x4 ToMatrix(const Quaternion& rotation)
	{
		const __m128 quaternion = Internal::Load(rotation);
		assert(Internal::IsUnit(quaternion));

		// The rows of a rotation matrix are the rotated axes of the coordinate system.
		Matrix4x4 result;
		_mm_store_ps(result.m[0], Internal::Rotate(_mm_setr_ps(1.0f, 0.0f, 0.0f, 0.0f), quaternion));
		_mm_store_ps(result.m[1], Internal::Rotate(_mm_setr_ps(0.0f, 1.0f, 0.0f, 0.0f), quaternion));
		_mm_store_ps(result.m[2], Internal::Rotate(_mm_setr_ps(0.0f, 0.0f, 1.0f, 0.0f), quaternion));
		_mm_store_ps(result.m[3], _mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f));
		return result;
	}

	namespace Internal
	{
		// Closer to opposite than this cosine (about 0.8 degrees), 1 + cos(angle) and the cross product are too small to give the
		// axis of the smallest rotation precisely, and for opposite directions there is no such axis.
		constexpr float c_nearOppositeCosine = -0.9999f;

		// The smallest rotation from the unit vector a to the unit vector b, which are not near opposite.
		inline Quaternion Turn(const Vector3& a, const Vector3& b)
		{
			const Vector3 axis = Cross(a, b);
			return Normalize(Quaternion{ axis.x, axis.y, axis.z, 1.0f + Dot(a, b) });
		}
	}

	// The smallest rotation that turns the direction `from` into the direction `to`. Neither can have the length 0. Directions
	// near opposite (Internal::c_nearOppositeCosine) first turn half a turn to -from, around the axis perpendicular to `from` in the
	// plane of `from` and the coordinate axis least along it, and then by the smallest rotation to `to`; opposite directions turn
	// only that half turn.
	inline Quaternion RotationBetween(const Vector3& from, const Vector3& to)
	{
		const Vector3 a = Normalize(from);
		const Vector3 b = Normalize(to);
		if (Dot(a, b) > Internal::c_nearOppositeCosine)
		{
			return Internal::Turn(a, b);
		}
		const Vector3 absolute = { std::abs(a.x), std::abs(a.y), std::abs(a.z) };
		const Vector3 least = absolute.x <= absolute.y && absolute.x <= absolute.z ? Vector3{ 1.0f, 0.0f, 0.0f } :
			absolute.y <= absolute.z ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 0.0f, 0.0f, 1.0f };
		const Vector3 axis = Normalize(Cross(a, least));
		return Quaternion{ axis.x, axis.y, axis.z, 0.0f } * Internal::Turn(a * -1.0f, b);
	}

	// The rotation of a matrix that scales by an amount more than 0 along each axis, then rotates and then moves, like
	// Scaling(s) * ToMatrix(q) * Translation(t): q or -q, of the length 1. Its first three rows cannot have the length 0. For other
	// matrices it is the rotation of the rows made of length 1.
	inline Quaternion ToQuaternion(const Matrix4x4& matrix)
	{
		// The rows of a rotation matrix are the rotated axes (ToMatrix), so m[i][j] is the element (j, i) of the matrix that rotates
		// column vectors, in which the formulas below are usually written. The largest of the four terms divides the others.
		const Vector3 x = Normalize(Vector3{ matrix.m[0][0], matrix.m[0][1], matrix.m[0][2] });
		const Vector3 y = Normalize(Vector3{ matrix.m[1][0], matrix.m[1][1], matrix.m[1][2] });
		const Vector3 z = Normalize(Vector3{ matrix.m[2][0], matrix.m[2][1], matrix.m[2][2] });
		const float trace = x.x + y.y + z.z;
		Quaternion result;
		if (trace >= x.x && trace >= y.y && trace >= z.z)
		{
			const float s = 2.0f * std::sqrt(1.0f + trace);
			result = { (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s };
		}
		else if (x.x >= y.y && x.x >= z.z)
		{
			const float s = 2.0f * std::sqrt(1.0f + x.x - y.y - z.z);
			result = { 0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s };
		}
		else if (y.y >= z.z)
		{
			const float s = 2.0f * std::sqrt(1.0f + y.y - x.x - z.z);
			result = { (y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s };
		}
		else
		{
			const float s = 2.0f * std::sqrt(1.0f + z.z - x.x - y.y);
			result = { (z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s };
		}
		return Normalize(result);
	}
}
