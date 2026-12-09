#pragma once

#include "Vector.h"

#include <cmath>
#include <numbers>

namespace Math
{
	// m[row][column]. Vectors are rows: v * M transforms v, A * B applies A first, and the translation is in the last row.
	// Shaders read matrices column by column, so they need the transposed matrix.
	struct alignas(16) Matrix4x4
	{
		float m[4][4];
	};

	namespace Internal
	{
		inline __m128 LoadRow(const Matrix4x4& matrix, int row)
		{
			return _mm_load_ps(matrix.m[row]);
		}

		// In an affine matrix the first three elements of the last column are 0, and points keep w = 1. A projection, or a matrix that
		// is already transposed for a shader, is not affine.
		inline bool IsAffine(const Matrix4x4& matrix)
		{
			return matrix.m[0][3] == 0.0f && matrix.m[1][3] == 0.0f && matrix.m[2][3] == 0.0f;
		}

		// False if the matrix has no inverse, or if the determinant cannot tell: a determinant of 0 comes out as the rounding error of
		// the 24 products it consists of.
		inline bool IsInvertible(const Matrix4x4& matrix, float determinant)
		{
			float sum = 0.0f;
			for (int a = 0; a < 4; a++)
			{
				for (int b = 0; b < 4; b++)
				{
					for (int c = 0; c < 4; c++)
					{
						if (a != b && a != c && b != c)
						{
							const int d = 6 - a - b - c;
							sum += std::abs(matrix.m[0][a] * matrix.m[1][b] * matrix.m[2][c] * matrix.m[3][d]);
						}
					}
				}
			}
			return std::abs(determinant) >= FLT_MIN && std::abs(determinant) > FLT_EPSILON * sum;
		}

		// 2x2 matrices in one register, row by row: { m00, m01, m10, m11 }.
		inline __m128 Multiply2x2(__m128 a, __m128 b)
		{
			const __m128 diagonal = _mm_mul_ps(a, _mm_permute_ps(b, _MM_SHUFFLE(3, 0, 3, 0)));
			return _mm_fmadd_ps(_mm_permute_ps(a, _MM_SHUFFLE(2, 3, 0, 1)), _mm_permute_ps(b, _MM_SHUFFLE(1, 2, 1, 2)), diagonal);
		}

		// Adjugate(a) * b
		inline __m128 AdjugateMultiply2x2(__m128 a, __m128 b)
		{
			const __m128 diagonal = _mm_mul_ps(_mm_permute_ps(a, _MM_SHUFFLE(0, 0, 3, 3)), b);
			return _mm_fnmadd_ps(_mm_permute_ps(a, _MM_SHUFFLE(2, 2, 1, 1)), _mm_permute_ps(b, _MM_SHUFFLE(1, 0, 3, 2)), diagonal);
		}

		// a * Adjugate(b)
		inline __m128 MultiplyAdjugate2x2(__m128 a, __m128 b)
		{
			const __m128 diagonal = _mm_mul_ps(a, _mm_permute_ps(b, _MM_SHUFFLE(0, 3, 0, 3)));
			return _mm_fnmadd_ps(_mm_permute_ps(a, _MM_SHUFFLE(2, 3, 0, 1)), _mm_permute_ps(b, _MM_SHUFFLE(1, 2, 1, 2)), diagonal);
		}
	}

	inline Matrix4x4 operator*(const Matrix4x4& a, const Matrix4x4& b)
	{
		// Each register holds one row of b twice, and two rows of a are multiplied at once.
		const __m256 b0 = _mm256_broadcast_ps(reinterpret_cast<const __m128*>(b.m[0]));
		const __m256 b1 = _mm256_broadcast_ps(reinterpret_cast<const __m128*>(b.m[1]));
		const __m256 b2 = _mm256_broadcast_ps(reinterpret_cast<const __m128*>(b.m[2]));
		const __m256 b3 = _mm256_broadcast_ps(reinterpret_cast<const __m128*>(b.m[3]));

		Matrix4x4 result;
		for (int row = 0; row < 4; row += 2)
		{
			const __m256 rows = _mm256_loadu_ps(a.m[row]);
			__m256 sum = _mm256_mul_ps(_mm256_permute_ps(rows, _MM_SHUFFLE(0, 0, 0, 0)), b0);
			sum = _mm256_fmadd_ps(_mm256_permute_ps(rows, _MM_SHUFFLE(1, 1, 1, 1)), b1, sum);
			sum = _mm256_fmadd_ps(_mm256_permute_ps(rows, _MM_SHUFFLE(2, 2, 2, 2)), b2, sum);
			sum = _mm256_fmadd_ps(_mm256_permute_ps(rows, _MM_SHUFFLE(3, 3, 3, 3)), b3, sum);
			_mm256_storeu_ps(result.m[row], sum);
		}
		return result;
	}

	inline Vector4 operator*(const Vector4& vector, const Matrix4x4& matrix)
	{
		__m128 sum = _mm_mul_ps(_mm_set1_ps(vector.x), Internal::LoadRow(matrix, 0));
		sum = _mm_fmadd_ps(_mm_set1_ps(vector.y), Internal::LoadRow(matrix, 1), sum);
		sum = _mm_fmadd_ps(_mm_set1_ps(vector.z), Internal::LoadRow(matrix, 2), sum);
		sum = _mm_fmadd_ps(_mm_set1_ps(vector.w), Internal::LoadRow(matrix, 3), sum);
		return Internal::ToVector4(sum);
	}

	// Includes the translation. The matrix has to be affine; a point is projected as a Vector4 with w = 1.
	inline Vector3 TransformPoint(const Vector3& point, const Matrix4x4& matrix)
	{
		assert(Internal::IsAffine(matrix));
		__m128 sum = _mm_fmadd_ps(_mm_set1_ps(point.x), Internal::LoadRow(matrix, 0), Internal::LoadRow(matrix, 3));
		sum = _mm_fmadd_ps(_mm_set1_ps(point.y), Internal::LoadRow(matrix, 1), sum);
		sum = _mm_fmadd_ps(_mm_set1_ps(point.z), Internal::LoadRow(matrix, 2), sum);
		return Internal::ToVector3(sum);
	}

	// Leaves out the translation. The matrix has to be affine.
	inline Vector3 TransformDirection(const Vector3& direction, const Matrix4x4& matrix)
	{
		assert(Internal::IsAffine(matrix));
		__m128 sum = _mm_mul_ps(_mm_set1_ps(direction.x), Internal::LoadRow(matrix, 0));
		sum = _mm_fmadd_ps(_mm_set1_ps(direction.y), Internal::LoadRow(matrix, 1), sum);
		sum = _mm_fmadd_ps(_mm_set1_ps(direction.z), Internal::LoadRow(matrix, 2), sum);
		return Internal::ToVector3(sum);
	}

	inline Matrix4x4 Transpose(const Matrix4x4& matrix)
	{
		__m128 row0 = Internal::LoadRow(matrix, 0);
		__m128 row1 = Internal::LoadRow(matrix, 1);
		__m128 row2 = Internal::LoadRow(matrix, 2);
		__m128 row3 = Internal::LoadRow(matrix, 3);
		_MM_TRANSPOSE4_PS(row0, row1, row2, row3);

		Matrix4x4 result;
		_mm_store_ps(result.m[0], row0);
		_mm_store_ps(result.m[1], row1);
		_mm_store_ps(result.m[2], row2);
		_mm_store_ps(result.m[3], row3);
		return result;
	}

	// The matrix is split into 2x2 blocks { A, B; C, D }, and the inverse { X, Y; Z, W } follows from their determinants |.| and
	// adjugates adj(.):
	//   determinant = |A||D| + |B||C| - trace(adj(A) B adj(D) C)
	//   adj(X) = (|D| A - B adj(D) C) / determinant		adj(Y) = (|B| C - D adj(adj(A) B)) / determinant
	//   adj(Z) = (|C| B - A adj(adj(D) C)) / determinant	adj(W) = (|A| D - C adj(A) B) / determinant
	inline Matrix4x4 Inverse(const Matrix4x4& matrix)
	{
		const __m128 row0 = Internal::LoadRow(matrix, 0);
		const __m128 row1 = Internal::LoadRow(matrix, 1);
		const __m128 row2 = Internal::LoadRow(matrix, 2);
		const __m128 row3 = Internal::LoadRow(matrix, 3);

		const __m128 a = _mm_shuffle_ps(row0, row1, _MM_SHUFFLE(1, 0, 1, 0));
		const __m128 b = _mm_shuffle_ps(row0, row1, _MM_SHUFFLE(3, 2, 3, 2));
		const __m128 c = _mm_shuffle_ps(row2, row3, _MM_SHUFFLE(1, 0, 1, 0));
		const __m128 d = _mm_shuffle_ps(row2, row3, _MM_SHUFFLE(3, 2, 3, 2));

		// { |A|, |B|, |C|, |D| }
		constexpr int c_even = _MM_SHUFFLE(2, 0, 2, 0);
		constexpr int c_odd = _MM_SHUFFLE(3, 1, 3, 1);
		const __m128 determinants = _mm_fmsub_ps(_mm_shuffle_ps(row0, row2, c_even), _mm_shuffle_ps(row1, row3, c_odd),
			_mm_mul_ps(_mm_shuffle_ps(row0, row2, c_odd), _mm_shuffle_ps(row1, row3, c_even)));
		const __m128 determinantA = _mm_permute_ps(determinants, _MM_SHUFFLE(0, 0, 0, 0));
		const __m128 determinantB = _mm_permute_ps(determinants, _MM_SHUFFLE(1, 1, 1, 1));
		const __m128 determinantC = _mm_permute_ps(determinants, _MM_SHUFFLE(2, 2, 2, 2));
		const __m128 determinantD = _mm_permute_ps(determinants, _MM_SHUFFLE(3, 3, 3, 3));

		const __m128 adjugateAB = Internal::AdjugateMultiply2x2(a, b);
		const __m128 adjugateDC = Internal::AdjugateMultiply2x2(d, c);
		const __m128 x = _mm_fmsub_ps(determinantD, a, Internal::Multiply2x2(b, adjugateDC));
		const __m128 y = _mm_fmsub_ps(determinantB, c, Internal::MultiplyAdjugate2x2(d, adjugateAB));
		const __m128 z = _mm_fmsub_ps(determinantC, b, Internal::MultiplyAdjugate2x2(a, adjugateDC));
		const __m128 w = _mm_fmsub_ps(determinantA, d, Internal::Multiply2x2(c, adjugateAB));

		const __m128 trace = Internal::Dot(adjugateAB, _mm_permute_ps(adjugateDC, _MM_SHUFFLE(3, 1, 2, 0)));
		const __m128 determinant = _mm_sub_ps(
			_mm_fmadd_ps(determinantA, determinantD, _mm_mul_ps(determinantB, determinantC)), trace);

		assert(Internal::IsInvertible(matrix, _mm_cvtss_f32(determinant)));

		// The signs and the order of the elements undo the adjugates of the blocks.
		const __m128 scale = _mm_div_ps(_mm_setr_ps(1.0f, -1.0f, -1.0f, 1.0f), determinant);
		const __m128 inverseX = _mm_mul_ps(x, scale);
		const __m128 inverseY = _mm_mul_ps(y, scale);
		const __m128 inverseZ = _mm_mul_ps(z, scale);
		const __m128 inverseW = _mm_mul_ps(w, scale);

		Matrix4x4 result;
		_mm_store_ps(result.m[0], _mm_shuffle_ps(inverseX, inverseY, _MM_SHUFFLE(1, 3, 1, 3)));
		_mm_store_ps(result.m[1], _mm_shuffle_ps(inverseX, inverseY, _MM_SHUFFLE(0, 2, 0, 2)));
		_mm_store_ps(result.m[2], _mm_shuffle_ps(inverseZ, inverseW, _MM_SHUFFLE(1, 3, 1, 3)));
		_mm_store_ps(result.m[3], _mm_shuffle_ps(inverseZ, inverseW, _MM_SHUFFLE(0, 2, 0, 2)));
		return result;
	}

	inline Matrix4x4 Translation(const Vector3& offset)
	{
		return { {
			{ 1.0f, 0.0f, 0.0f, 0.0f },
			{ 0.0f, 1.0f, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 1.0f, 0.0f },
			{ offset.x, offset.y, offset.z, 1.0f } } };
	}

	inline Matrix4x4 Scaling(const Vector3& scale)
	{
		return { {
			{ scale.x, 0.0f, 0.0f, 0.0f },
			{ 0.0f, scale.y, 0.0f, 0.0f },
			{ 0.0f, 0.0f, scale.z, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 1.0f } } };
	}

	// Angles are in radians. A positive angle turns counterclockwise when the axis points at the viewer.
	inline Matrix4x4 RotationX(float angle)
	{
		const float sine = std::sin(angle);
		const float cosine = std::cos(angle);
		return { {
			{ 1.0f, 0.0f, 0.0f, 0.0f },
			{ 0.0f, cosine, sine, 0.0f },
			{ 0.0f, -sine, cosine, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 1.0f } } };
	}

	inline Matrix4x4 RotationY(float angle)
	{
		const float sine = std::sin(angle);
		const float cosine = std::cos(angle);
		return { {
			{ cosine, 0.0f, -sine, 0.0f },
			{ 0.0f, 1.0f, 0.0f, 0.0f },
			{ sine, 0.0f, cosine, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 1.0f } } };
	}

	inline Matrix4x4 RotationZ(float angle)
	{
		const float sine = std::sin(angle);
		const float cosine = std::cos(angle);
		return { {
			{ cosine, sine, 0.0f, 0.0f },
			{ -sine, cosine, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 1.0f, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 1.0f } } };
	}

	// The axis can have any length except 0.
	inline Matrix4x4 RotationAxis(const Vector3& axis, float angle)
	{
		const Vector3 unitAxis = Normalize(axis);
		const float cosine = std::cos(angle);
		const Vector3 sine = unitAxis * std::sin(angle);

		// Every row is a rotated axis e of the coordinate system: cos * e + sin * cross(axis, e) + (1 - cos) * dot(axis, e) * axis.
		const __m128 projection = _mm_mul_ps(Internal::Load(unitAxis), _mm_set1_ps(1.0f - cosine));
		Matrix4x4 result;
		_mm_store_ps(result.m[0], _mm_fmadd_ps(_mm_set1_ps(unitAxis.x), projection, _mm_setr_ps(cosine, sine.z, -sine.y, 0.0f)));
		_mm_store_ps(result.m[1], _mm_fmadd_ps(_mm_set1_ps(unitAxis.y), projection, _mm_setr_ps(-sine.z, cosine, sine.x, 0.0f)));
		_mm_store_ps(result.m[2], _mm_fmadd_ps(_mm_set1_ps(unitAxis.z), projection, _mm_setr_ps(sine.y, -sine.x, cosine, 0.0f)));
		_mm_store_ps(result.m[3], _mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f));
		return result;
	}

	// The camera looks along its negative z axis, with x to the right and y up. Up can have any length except 0 and must not be
	// parallel to the direction of view.
	inline Matrix4x4 LookAtRH(const Vector3& eye, const Vector3& target, const Vector3& up)
	{
		const Vector3 z = Normalize(eye - target);
		const Vector3 right = Cross(up, z);

		// Below this sine of the angle between up and z, the direction of right is mostly rounding error.
		constexpr float c_minSine = 8.0f * FLT_EPSILON;
		assert(Length(right) > c_minSine * Length(up));
		const Vector3 x = Normalize(right);
		const Vector3 y = Cross(z, x);

		// The inverse of a rotation is its transpose.
		return Transpose({ {
			{ x.x, x.y, x.z, -Dot(x, eye) },
			{ y.x, y.y, y.z, -Dot(y, eye) },
			{ z.x, z.y, z.z, -Dot(z, eye) },
			{ 0.0f, 0.0f, 0.0f, 1.0f } } });
	}

	// The vertical field of view is in radians. After the division by w, depth is 0 at nearZ and 1 at farZ, which are distances.
	inline Matrix4x4 PerspectiveFovRH(float fovAngleY, float aspectRatio, float nearZ, float farZ)
	{
		assert(fovAngleY > 0.0f && fovAngleY < std::numbers::pi_v<float>);
		assert(aspectRatio > 0.0f && aspectRatio <= FLT_MAX);
		assert(nearZ > 0.0f && farZ > nearZ && farZ <= FLT_MAX);

		const float scaleY = 1.0f / std::tan(fovAngleY * 0.5f);
		const float depthScale = farZ / (nearZ - farZ);
		return { {
			{ scaleY / aspectRatio, 0.0f, 0.0f, 0.0f },
			{ 0.0f, scaleY, 0.0f, 0.0f },
			{ 0.0f, 0.0f, depthScale, -1.0f },
			{ 0.0f, 0.0f, depthScale * nearZ, 0.0f } } };
	}

	// Parallel projection of the box from left to right, bottom to top and nearZ to farZ along the negative z axis to x and y from
	// -1 to 1 and depth from 0 at nearZ to 1 at farZ. nearZ and farZ are distances, and either can be negative.
	inline Matrix4x4 OrthographicOffCenterRH(float left, float right, float bottom, float top, float nearZ, float farZ)
	{
		assert(left != right && bottom != top && nearZ != farZ);

		const float reciprocalWidth = 1.0f / (right - left);
		const float reciprocalHeight = 1.0f / (top - bottom);
		const float depthScale = 1.0f / (nearZ - farZ);
		return { {
			{ reciprocalWidth + reciprocalWidth, 0.0f, 0.0f, 0.0f },
			{ 0.0f, reciprocalHeight + reciprocalHeight, 0.0f, 0.0f },
			{ 0.0f, 0.0f, depthScale, 0.0f },
			{ -(left + right) * reciprocalWidth, -(top + bottom) * reciprocalHeight, depthScale * nearZ, 1.0f } } };
	}
}
