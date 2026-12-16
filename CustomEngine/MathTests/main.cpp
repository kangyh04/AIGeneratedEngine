// Tests the math library and the camera and the shadow maps built on it. Expected values are calculated with scalar doubles or, for the conventions,
// known without calculating. The results are also compared with DirectXMath, which is used nowhere else.
// Prints every failed check and returns 1 if there is one.

#include "..\Math\Quaternion.h"
#include "..\Scene\Camera.h"
#include "..\Scene\ShadowCascades.h"
#include "..\Scene\SpotPointShadows.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <DirectXMath.h>
#include <process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <random>
#include <source_location>
#include <string>
#include <type_traits>

using namespace Math;

namespace
{
	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const char* expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation);
		}
	}

	void CheckNear(const char* name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;

		// Written so that NaN fails.
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name, actual,
				expected, std::abs(actual - expected), tolerance);
		}
	}

	// ---------------------------------------------------------------------------------------- Expected values

	using DVector = std::array<double, 4>;
	using DMatrix = std::array<DVector, 4>;

	constexpr DVector c_xAxis = { 1.0, 0.0, 0.0, 0.0 };
	constexpr DVector c_yAxis = { 0.0, 1.0, 0.0, 0.0 };
	constexpr DVector c_zAxis = { 0.0, 0.0, 1.0, 0.0 };
	constexpr DVector c_origin = { 0.0, 0.0, 0.0, 1.0 };

	DVector ToDouble(const Vector3& v) { return { v.x, v.y, v.z, 0.0 }; }
	DVector ToDouble(const Vector4& v) { return { v.x, v.y, v.z, v.w }; }
	DVector ToDouble(const Quaternion& q) { return { q.x, q.y, q.z, q.w }; }

	DMatrix ToDouble(const Matrix4x4& matrix)
	{
		DMatrix result;
		for (int row = 0; row < 4; row++)
		{
			std::copy_n(matrix.m[row], 4, result[row].begin());
		}
		return result;
	}

	Quaternion ToQuaternion(const DVector& v)
	{
		return { static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]), static_cast<float>(v[3]) };
	}

	Matrix4x4 ToFloat(const DMatrix& matrix)
	{
		Matrix4x4 result;
		for (int row = 0; row < 4; row++)
		{
			std::transform(matrix[row].begin(), matrix[row].end(), result.m[row], [](double value) { return static_cast<float>(value); });
		}
		return result;
	}

	double Dot(const DVector& a, const DVector& b)
	{
		return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	}

	double Length(const DVector& v)
	{
		return std::sqrt(Dot(v, v));
	}

	DVector Cross(const DVector& a, const DVector& b)
	{
		return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0], 0.0 };
	}

	DVector Scale(const DVector& v, double scale)
	{
		return { v[0] * scale, v[1] * scale, v[2] * scale, v[3] * scale };
	}

	DVector Add(const DVector& a, const DVector& b)
	{
		return { a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3] };
	}

	DVector Normalize(const DVector& v)
	{
		return Scale(v, 1.0 / Length(v));
	}

	DVector Absolute(const DVector& v)
	{
		return { std::abs(v[0]), std::abs(v[1]), std::abs(v[2]), std::abs(v[3]) };
	}

	DMatrix Absolute(const DMatrix& matrix)
	{
		return { Absolute(matrix[0]), Absolute(matrix[1]), Absolute(matrix[2]), Absolute(matrix[3]) };
	}

	DVector Multiply(const DVector& v, const DMatrix& matrix)
	{
		DVector result = {};
		for (int row = 0; row < 4; row++)
		{
			result = Add(result, Scale(matrix[row], v[row]));
		}
		return result;
	}

	DMatrix Multiply(const DMatrix& a, const DMatrix& b)
	{
		return { Multiply(a[0], b), Multiply(a[1], b), Multiply(a[2], b), Multiply(a[3], b) };
	}

	// The cofactors of the transposed matrix, divided by the determinant.
	DMatrix Invert(const DMatrix& matrix)
	{
		DMatrix cofactors;
		for (int row = 0; row < 4; row++)
		{
			for (int column = 0; column < 4; column++)
			{
				const auto getOtherElements = [&](int offset)
				{
					const DVector& other = matrix[(row + offset) % 4];
					return DVector{ other[(column + 1) % 4], other[(column + 2) % 4], other[(column + 3) % 4], 0.0 };
				};
				const double sign = (row + column) % 2 == 0 ? 1.0 : -1.0;
				cofactors[column][row] = sign * Dot(getOtherElements(1), Cross(getOtherElements(2), getOtherElements(3)));
			}
		}

		const double determinant = Dot(matrix[0], { cofactors[0][0], cofactors[1][0], cofactors[2][0], cofactors[3][0] });
		return { Scale(cofactors[0], 1.0 / determinant), Scale(cofactors[1], 1.0 / determinant), Scale(cofactors[2], 1.0 / determinant),
			Scale(cofactors[3], 1.0 / determinant) };
	}

	// Counterclockwise when the axis points at the viewer.
	DVector RotateAround(const DVector& v, const DVector& axis, double angle)
	{
		const DVector unitAxis = Normalize(axis);
		const DVector parallel = Scale(unitAxis, Dot(unitAxis, v));
		const DVector perpendicular = Add(v, Scale(parallel, -1.0));
		return Add(parallel, Add(Scale(perpendicular, std::cos(angle)), Scale(Cross(unitAxis, v), std::sin(angle))));
	}

	DMatrix RotationAround(const DVector& axis, double angle)
	{
		return { RotateAround(c_xAxis, axis, angle), RotateAround(c_yAxis, axis, angle), RotateAround(c_zAxis, axis, angle), c_origin };
	}

	DVector QuaternionAround(const DVector& axis, double angle)
	{
		return Add(Scale(Normalize(axis), std::sin(angle / 2.0)), Scale(c_origin, std::cos(angle / 2.0)));
	}

	// The Hamilton product b a, which applies a first.
	DVector Concatenate(const DVector& a, const DVector& b)
	{
		const DVector vectorPart = Add(Add(Scale(a, b[3]), Scale(b, a[3])), Cross(b, a));
		return { vectorPart[0], vectorPart[1], vectorPart[2], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] };
	}

	// On the shorter arc between two rotations.
	DVector InterpolateRotation(const DVector& a, const DVector& b, double t)
	{
		const DVector start = Normalize(a);
		const DVector end = Scale(Normalize(b), Dot(a, b) < 0.0 ? -1.0 : 1.0);
		const double angle = std::acos(std::min(Dot(start, end), 1.0));
		if (angle == 0.0)
		{
			return start;
		}
		return Add(Scale(start, std::sin((1.0 - t) * angle) / std::sin(angle)), Scale(end, std::sin(t * angle) / std::sin(angle)));
	}

	// ---------------------------------------------------------------------------------------- Comparison

	// Rounding to a float changes a value by at most this part of it. A tolerance is the number of roundings that a result went
	// through, times this, times the magnitude of the rounded values, which is larger than the result if they cancel out.
	constexpr double c_rounding = 0x1p-24;

	// std::sin, std::cos and std::tan are off by less than one unit in the last place, which is two roundings.
	constexpr double c_trigonometry = 2.0;

	// DirectXMath approximates trigonometric functions with polynomials. Measured with the input of this test, the errors are below these.
	constexpr double c_directXTrigonometry = 8.0;
	constexpr double c_directXSlerp = 32.0;

	constexpr DVector c_ones = { 1.0, 1.0, 1.0, 1.0 };
	constexpr DMatrix c_allOnes = { c_ones, c_ones, c_ones, c_ones };

	DirectX::XMVECTOR Load(const DVector& v)
	{
		return DirectX::XMVectorSet(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]), static_cast<float>(v[3]));
	}

	DirectX::XMVECTOR Load(const Vector3& v) { return Load(ToDouble(v)); }
	DirectX::XMVECTOR Load(const Vector4& v) { return Load(ToDouble(v)); }
	DirectX::XMVECTOR Load(const Quaternion& q) { return Load(ToDouble(q)); }
	DirectX::XMMATRIX Load(const Matrix4x4& matrix) { return DirectX::XMMATRIX(&matrix.m[0][0]); }

	// DirectXMath has an error of its own, which is added to the tolerance.
	void CheckResult(const char* name, double actual, double expected, double directX, double roundings, double directXRoundings,
		double magnitude, const std::source_location& location = std::source_location::current())
	{
		CheckNear(name, actual, expected, roundings * c_rounding * magnitude, location);
		CheckNear((std::string(name) + " compared with DirectXMath").c_str(), actual, directX,
			(roundings + directXRoundings) * c_rounding * magnitude, location);
	}

	void CheckVector(const char* name, const DVector& actual, const DVector& expected, DirectX::FXMVECTOR directX, double roundings,
		double directXRoundings, const DVector& magnitude, const std::source_location& location = std::source_location::current())
	{
		DirectX::XMFLOAT4 stored;
		DirectX::XMStoreFloat4(&stored, directX);
		const auto directXValues = std::bit_cast<std::array<float, 4>>(stored);
		for (int i = 0; i < 4; i++)
		{
			CheckResult(name, actual[i], expected[i], directXValues[i], roundings, directXRoundings, magnitude[i], location);
		}
	}

	void CheckMatrix(const char* name, const Matrix4x4& actual, const DMatrix& expected, DirectX::CXMMATRIX directX, double roundings,
		double directXRoundings, const DMatrix& magnitude, const std::source_location& location = std::source_location::current())
	{
		const DMatrix values = ToDouble(actual);
		for (int row = 0; row < 4; row++)
		{
			CheckVector(name, values[row], expected[row], directX.r[row], roundings, directXRoundings, magnitude[row], location);
		}
	}

	// ---------------------------------------------------------------------------------------- Random input

	constexpr int c_samples = 2000;

	class Random
	{
	public:
		float Get(float min, float max) { return std::uniform_real_distribution<float>(min, max)(m_engine); }
		Vector3 GetVector3(float limit) { return { Get(-limit, limit), Get(-limit, limit), Get(-limit, limit) }; }
		Vector4 GetVector4(float limit) { return { Get(-limit, limit), Get(-limit, limit), Get(-limit, limit), Get(-limit, limit) }; }
		float GetAngle() { return Get(-std::numbers::pi_v<float>, std::numbers::pi_v<float>); }

		// Long enough that the direction is well defined.
		Vector3 GetDirection()
		{
			constexpr double c_minLength = 0.1;
			Vector3 direction;
			do
			{
				direction = GetVector3(1.0f);
			}
			while (Length(ToDouble(direction)) < c_minLength);
			return direction;
		}

		Quaternion GetRotation() { return ToQuaternion(QuaternionAround(ToDouble(GetDirection()), GetAngle())); }

		Matrix4x4 GetMatrix()
		{
			return std::bit_cast<Matrix4x4>(std::array{ GetVector4(10.0f), GetVector4(10.0f), GetVector4(10.0f), GetVector4(10.0f) });
		}

		// Scale, rotation and translation.
		Matrix4x4 GetTransform()
		{
			DMatrix matrix = RotationAround(ToDouble(GetDirection()), GetAngle());
			for (int row = 0; row < 3; row++)
			{
				matrix[row] = Scale(matrix[row], Get(0.1f, 10.0f));
			}
			matrix[3] = Add(ToDouble(GetVector3(100.0f)), c_origin);
			return ToFloat(matrix);
		}

	private:
		std::mt19937 m_engine;	// Starts with its default seed, so every run uses the same numbers.
	};

	// ---------------------------------------------------------------------------------------- Types

	static_assert(sizeof(Vector2) == 8 && alignof(Vector2) == 4);
	static_assert(sizeof(Vector3) == 12 && alignof(Vector3) == 4);
	static_assert(sizeof(Vector4) == 16 && alignof(Vector4) == 16);
	static_assert(sizeof(Quaternion) == 16 && alignof(Quaternion) == 16);
	static_assert(sizeof(Matrix4x4) == 64 && alignof(Matrix4x4) == 16);

	// All types work in constant expressions.
	constexpr Vector2 c_vector2 = { 1.0f, 2.0f };
	constexpr Vector3 c_vector3[] = { { 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f } };
	constexpr Vector4 c_vector4 = { 1.0f, 2.0f, 3.0f, 4.0f };
	constexpr Quaternion c_noRotation = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr Matrix4x4 c_identity = { {
		{ 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
	static_assert(c_vector2.y == 2.0f && c_vector3[1].z == 6.0f && c_vector4.w == 4.0f && c_noRotation.w == 1.0f && c_identity.m[3][3] == 1.0f);

	// ---------------------------------------------------------------------------------------- Vectors

	template <typename TVector>
	void TestVector(Random& random)
	{
		using Elements = std::array<float, sizeof(TVector) / sizeof(float)>;

		// Elements that the vector does not have are 0.
		const auto widen = [](const TVector& vector)
		{
			const auto elements = std::bit_cast<Elements>(vector);
			DVector result = {};
			std::copy(elements.begin(), elements.end(), result.begin());
			return result;
		};

		for (int sample = 0; sample < c_samples; sample++)
		{
			Elements elementsA;
			Elements elementsB;
			std::generate(elementsA.begin(), elementsA.end(), [&] { return random.Get(-10.0f, 10.0f); });
			std::generate(elementsB.begin(), elementsB.end(), [&] { return random.Get(-10.0f, 10.0f); });
			const auto a = std::bit_cast<TVector>(elementsA);
			const auto b = std::bit_cast<TVector>(elementsB);
			const float scalar = random.Get(0.1f, 10.0f);
			const float t = random.Get(0.0f, 1.0f);

			const DVector wideA = widen(a);
			const DVector wideB = widen(b);
			const DirectX::XMVECTOR directXA = Load(wideA);
			const DirectX::XMVECTOR directXB = Load(wideB);

			// One operation each.
			const DVector sum = Add(wideA, wideB);
			const DVector difference = Add(wideA, Scale(wideB, -1.0));
			const DVector product = Scale(wideA, scalar);
			const DVector quotient = Scale(wideA, 1.0 / scalar);
			CheckVector("a + b", widen(a + b), sum, DirectX::XMVectorAdd(directXA, directXB), 1.0, 1.0, Absolute(sum));
			CheckVector("a - b", widen(a - b), difference, DirectX::XMVectorSubtract(directXA, directXB), 1.0, 1.0, Absolute(difference));
			CheckVector("a * scalar", widen(a * scalar), product, DirectX::XMVectorScale(directXA, scalar), 1.0, 1.0, Absolute(product));
			CheckVector("a / scalar", widen(a / scalar), quotient, DirectX::XMVectorDivide(directXA, DirectX::XMVectorReplicate(scalar)),
				1.0, 1.0, Absolute(quotient));

			// Every term goes through its product and two additions.
			CheckResult("Dot", Dot(a, b), Dot(wideA, wideB), DirectX::XMVectorGetX(DirectX::XMVector4Dot(directXA, directXB)), 3.0, 3.0,
				Dot(Absolute(wideA), Absolute(wideB)));

			// The square root halves the three roundings of the dot product and adds one, the division adds one more.
			const double length = Length(wideA);
			const DVector direction = Normalize(wideA);
			CheckResult("Length", Length(a), length, DirectX::XMVectorGetX(DirectX::XMVector4Length(directXA)), 2.5, 2.5, length);
			CheckVector("Normalize", widen(Normalize(a)), direction, DirectX::XMVector4Normalize(directXA), 3.5, 3.5, Absolute(direction));

			// Two operations.
			CheckVector("Lerp", widen(Lerp(a, b, t)), Add(Scale(wideA, 1.0 - t), Scale(wideB, t)), DirectX::XMVectorLerp(directXA, directXB, t),
				2.0, 2.0, Add(Absolute(wideA), Absolute(wideB)));
			Check(std::bit_cast<Elements>(Lerp(a, b, 0.0f)) == elementsA && std::bit_cast<Elements>(Lerp(a, b, 1.0f)) == elementsB,
				"Lerp returns exactly its arguments at both ends");
		}
	}

	void TestCross(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Vector3 a = random.GetVector3(10.0f);
			const Vector3 b = random.GetVector3(10.0f);
			const DVector absoluteA = Absolute(ToDouble(a));
			const DVector absoluteB = Absolute(ToDouble(b));

			// A product and a subtraction.
			CheckVector("Cross", ToDouble(Cross(a, b)), Cross(ToDouble(a), ToDouble(b)), DirectX::XMVector3Cross(Load(a), Load(b)), 2.0, 2.0,
				{ absoluteA[1] * absoluteB[2] + absoluteA[2] * absoluteB[1], absoluteA[2] * absoluteB[0] + absoluteA[0] * absoluteB[2],
				absoluteA[0] * absoluteB[1] + absoluteA[1] * absoluteB[0], 0.0 });

			const Vector3 self = Cross(a, a);
			Check(self.x == 0.0f && self.y == 0.0f && self.z == 0.0f, "the cross product of a vector with itself is exactly 0");
		}
	}

	// ---------------------------------------------------------------------------------------- Matrices

	void TestProducts(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Matrix4x4 a = random.GetMatrix();
			const Matrix4x4 b = random.GetMatrix();
			const Vector4 vector = random.GetVector4(10.0f);
			const DMatrix wideB = ToDouble(b);

			// Every term goes through its product and three additions.
			CheckMatrix("a * b", a * b, Multiply(ToDouble(a), wideB), DirectX::XMMatrixMultiply(Load(a), Load(b)), 4.0, 4.0,
				Multiply(Absolute(ToDouble(a)), Absolute(wideB)));
			CheckVector("v * M", ToDouble(vector * b), Multiply(ToDouble(vector), wideB), DirectX::XMVector4Transform(Load(vector), Load(b)),
				4.0, 4.0, Multiply(Absolute(ToDouble(vector)), Absolute(wideB)));

			const DMatrix wideA = ToDouble(a);
			DMatrix transposed;
			for (int row = 0; row < 4; row++)
			{
				transposed[row] = { wideA[0][row], wideA[1][row], wideA[2][row], wideA[3][row] };
			}
			CheckMatrix("Transpose", Transpose(a), transposed, DirectX::XMMatrixTranspose(Load(a)), 0.0, 0.0, c_allOnes);

			// Transformed vectors have no w to compare. Three operations each, DirectXMath has one more for the w of a point.
			const Matrix4x4 transform = random.GetTransform();
			const DMatrix wideTransform = ToDouble(transform);
			const Vector3 point = random.GetVector3(100.0f);
			const DVector widePoint = Add(ToDouble(point), c_origin);
			DVector transformed = Multiply(widePoint, wideTransform);
			transformed[3] = 0.0;
			CheckVector("TransformPoint", ToDouble(TransformPoint(point, transform)), transformed,
				DirectX::XMVectorSetW(DirectX::XMVector3Transform(Load(point), Load(transform)), 0.0f), 3.0, 4.0,
				Multiply(Absolute(widePoint), Absolute(wideTransform)));
			CheckVector("TransformDirection", ToDouble(TransformDirection(point, transform)), Multiply(ToDouble(point), wideTransform),
				DirectX::XMVector3TransformNormal(Load(point), Load(transform)), 3.0, 3.0,
				Multiply(Absolute(ToDouble(point)), Absolute(wideTransform)));
		}
	}

	void CheckInverse(const char* name, const Matrix4x4& matrix, const std::source_location& location = std::source_location::current())
	{
		// Changing every element of the matrix by one rounding changes the inverse by up to this magnitude times the rounding. An element
		// of the inverse goes through up to 8 roundings, and so does the determinant that divides it.
		constexpr double c_roundings = 16.0;
		const DMatrix expected = Invert(ToDouble(matrix));
		const DMatrix magnitude = Multiply(Multiply(Absolute(expected), Absolute(ToDouble(matrix))), Absolute(expected));
		CheckMatrix(name, Inverse(matrix), expected, DirectX::XMMatrixInverse(nullptr, Load(matrix)), c_roundings, c_roundings, magnitude, location);
	}

	void TestInverse(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Matrix4x4 transform = random.GetTransform();
			CheckInverse("Inverse of a transform", transform);
			CheckInverse("Inverse of random elements", random.GetMatrix());
			CheckInverse("Inverse of a projection", PerspectiveFovRH(random.Get(0.1f, 3.0f), random.Get(0.2f, 5.0f), 0.1f, 1000.0f));

			// TransformPoint asserts if rounding made the inverse of an affine matrix something else.
			const Matrix4x4 inverse = Inverse(transform);
			Check(inverse.m[0][3] == 0.0f && inverse.m[1][3] == 0.0f && inverse.m[2][3] == 0.0f, "the inverse of an affine matrix is affine");
		}

		// Extreme values are not taken for a matrix without an inverse.
		CheckInverse("Inverse of the identity", c_identity);
		CheckInverse("Inverse of a far translation", Translation({ 1e7f, -1e7f, 1e7f }));
		CheckInverse("Inverse of a small scale", Scaling({ 1e-6f, 1e-6f, 1e-6f }));
		CheckInverse("Inverse of an uneven scale", Scaling({ 1e-6f, 1e6f, 1.0f }));
	}

	void TestTransformMatrices(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Vector3 vector = random.GetVector3(100.0f);
			const DMatrix translation = { c_xAxis, c_yAxis, c_zAxis, Add(ToDouble(vector), c_origin) };
			const DMatrix scaling = { Scale(c_xAxis, vector.x), Scale(c_yAxis, vector.y), Scale(c_zAxis, vector.z), c_origin };
			CheckMatrix("Translation", Translation(vector), translation, DirectX::XMMatrixTranslation(vector.x, vector.y, vector.z), 0.0, 0.0,
				c_allOnes);
			CheckMatrix("Scaling", Scaling(vector), scaling, DirectX::XMMatrixScaling(vector.x, vector.y, vector.z), 0.0, 0.0, c_allOnes);

			const float angle = random.GetAngle();
			CheckMatrix("RotationX", RotationX(angle), RotationAround(c_xAxis, angle), DirectX::XMMatrixRotationX(angle), c_trigonometry,
				c_directXTrigonometry, c_allOnes);
			CheckMatrix("RotationY", RotationY(angle), RotationAround(c_yAxis, angle), DirectX::XMMatrixRotationY(angle), c_trigonometry,
				c_directXTrigonometry, c_allOnes);
			CheckMatrix("RotationZ", RotationZ(angle), RotationAround(c_zAxis, angle), DirectX::XMMatrixRotationZ(angle), c_trigonometry,
				c_directXTrigonometry, c_allOnes);

			// Two elements of the normalized axis with 3.5 roundings each, and three operations.
			const Vector3 axis = random.GetDirection();
			CheckMatrix("RotationAxis", RotationAxis(axis, angle), RotationAround(ToDouble(axis), angle),
				DirectX::XMMatrixRotationAxis(Load(axis), angle), 10.0 + c_trigonometry, 10.0 + c_directXTrigonometry, c_allOnes);
		}
	}

	void TestLookAt(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Vector3 eye = random.GetVector3(10.0f);
			const Vector3 target = random.GetVector3(10.0f);
			const Vector3 up = random.GetDirection();

			// The view matrix is the inverse of the matrix that places the camera in the world.
			const DVector z = Normalize(Add(ToDouble(eye), Scale(ToDouble(target), -1.0)));
			const DVector right = Cross(Normalize(ToDouble(up)), z);
			const DVector x = Normalize(right);
			const DMatrix expected = Invert({ x, Cross(z, x), z, Add(ToDouble(eye), c_origin) });

			// The closer up is to the direction of view, the more does rounding turn x. z goes through 4.5 roundings, x and y through 5.5
			// more each, and the dot products of the last row through 3.
			const double magnitude = 1.0 / Length(right);
			const double lastRowMagnitude = magnitude * Length(ToDouble(eye));
			CheckMatrix("LookAtRH", LookAtRH(eye, target, up), expected, DirectX::XMMatrixLookAtRH(Load(eye), Load(target), Load(up)), 18.5, 18.5,
				{ Scale(c_ones, magnitude), Scale(c_ones, magnitude), Scale(c_ones, magnitude), Scale(c_ones, lastRowMagnitude) });
		}
	}

	void TestPerspective(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const float fovAngleY = random.Get(0.1f, 3.0f);
			const float aspectRatio = random.Get(0.2f, 5.0f);
			const float nearZ = random.Get(0.01f, 1.0f);
			const float farZ = random.Get(10.0f, 10000.0f);

			const double halfAngle = fovAngleY / 2.0;
			const double scaleY = 1.0 / std::tan(halfAngle);
			const double depthScale = farZ / (static_cast<double>(nearZ) - farZ);
			const DMatrix expected = { Scale(c_xAxis, scaleY / aspectRatio), Scale(c_yAxis, scaleY), { 0.0, 0.0, depthScale, -1.0 },
				{ 0.0, 0.0, depthScale * nearZ, 0.0 } };

			// A tangent and two divisions. DirectXMath divides a cosine by a sine, whose errors weigh more the smaller the values are.
			const double directXRoundings = c_directXTrigonometry / std::sin(halfAngle) + c_directXTrigonometry / std::cos(halfAngle) + 2.0;
			CheckMatrix("PerspectiveFovRH", PerspectiveFovRH(fovAngleY, aspectRatio, nearZ, farZ), expected,
				DirectX::XMMatrixPerspectiveFovRH(fovAngleY, aspectRatio, nearZ, farZ), c_trigonometry + 2.0, directXRoundings, Absolute(expected));
		}
	}

	void TestOrthographic(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const float left = random.Get(-100.0f, 100.0f);
			const float right = left + random.Get(0.1f, 100.0f);
			const float bottom = random.Get(-100.0f, 100.0f);
			const float top = bottom + random.Get(0.1f, 100.0f);
			const float nearZ = random.Get(-100.0f, 100.0f);
			const float farZ = nearZ + random.Get(0.1f, 100.0f);

			const double width = static_cast<double>(right) - left;
			const double height = static_cast<double>(top) - bottom;
			const double depth = static_cast<double>(nearZ) - farZ;
			const DMatrix expected = { Scale(c_xAxis, 2.0 / width), Scale(c_yAxis, 2.0 / height), Scale(c_zAxis, 1.0 / depth),
				{ -(static_cast<double>(left) + right) / width, -(static_cast<double>(top) + bottom) / height, nearZ / depth, 1.0 } };

			// A difference and its reciprocal, and in the last row a product with a sum or the near plane. The sums cancel out, so
			// their errors are measured against the sum of the absolute values.
			const DMatrix magnitude = { Absolute(expected[0]), Absolute(expected[1]), Absolute(expected[2]),
				{ (std::abs(left) + std::abs(right)) / width, (std::abs(top) + std::abs(bottom)) / height, std::abs(nearZ / depth), 1.0 } };
			CheckMatrix("OrthographicOffCenterRH", OrthographicOffCenterRH(left, right, bottom, top, nearZ, farZ), expected,
				DirectX::XMMatrixOrthographicOffCenterRH(left, right, bottom, top, nearZ, farZ), 4.0, 4.0, magnitude);
		}
	}

	// ---------------------------------------------------------------------------------------- Shadow cascades

	// Settings that ComputeShadowCascades accepts, for the invalid inputs that change one of them.
	constexpr Scene::ShadowCascadeSettings c_cascadeSettings = { .distance = 20.0f, .splitWeight = 0.75f, .blendFraction = 0.1f,
		.casterDistance = 20.0f, .mapSize = 2048, .borderTexels = 3 };
	constexpr Scene::Camera c_cascadeCamera = { { 0.0f, 0.0f, 0.0f }, c_noRotation, 1.0f, 0.1f, 100.0f };
	constexpr Vector3 c_down = { 0.0f, -1.0f, 0.0f };
	constexpr size_t c_maxCascades = 4;

	void ComputeCascades(const Scene::Camera& camera, float aspectRatio, const Vector3& lightDirection,
		const Scene::ShadowCascadeSettings& settings, size_t count)
	{
		std::array<Scene::ShadowCascade, c_maxCascades> cascades;
		Scene::ComputeShadowCascades(camera, aspectRatio, lightDirection, settings, std::span(cascades).first(count));
	}

	void TestShadowCascades(Random& random)
	{
		// Up to 8 degrees from vertical the view of the light takes z as up, so some lights are that steep.
		constexpr int c_steepLightInterval = 8;
		constexpr float c_steepSpread = 0.1f;
		constexpr uint32_t c_mapSizes[] = { 16, 256, 2048 };
		constexpr float c_maxBorderTexels = 4.0f;
		// The cascades are computed with floats from values up to about this many meters: the position of the camera, the view depth
		// and the caster distance. The results go through fewer than this many roundings of them.
		constexpr double c_cascadeRoundings = 32.0;

		for (int sample = 0; sample < c_samples; sample++)
		{
			const Scene::Camera camera = { random.GetVector3(10.0f), random.GetRotation(), random.Get(0.2f, 2.5f), random.Get(0.01f, 1.0f),
				random.Get(2.0f, 10000.0f) };
			const float aspectRatio = random.Get(0.2f, 5.0f);
			const Vector3 lightDirection = sample % c_steepLightInterval == 0
				? Normalize(Vector3{ random.Get(-c_steepSpread, c_steepSpread), random.Get(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f,
					random.Get(-c_steepSpread, c_steepSpread) })
				: Normalize(random.GetDirection());
			const Scene::ShadowCascadeSettings settings = { .distance = random.Get(2.0f, 500.0f), .splitWeight = random.Get(0.0f, 1.0f),
				.blendFraction = random.Get(0.0f, 0.5f), .casterDistance = random.Get(0.0f, 100.0f),
				.mapSize = c_mapSizes[static_cast<size_t>(random.Get(0.0f, 1.0f) * std::size(c_mapSizes)) % std::size(c_mapSizes)],
				.borderTexels = static_cast<uint32_t>(random.Get(0.0f, c_maxBorderTexels)) };
			const size_t count = 1 + static_cast<size_t>(random.Get(0.0f, 1.0f) * c_maxCascades) % c_maxCascades;

			std::array<Scene::ShadowCascade, c_maxCascades> cascades;
			Scene::ComputeShadowCascades(camera, aspectRatio, lightDirection, settings, std::span(cascades).first(count));

			const double nearZ = camera.nearZ;
			const double farZ = std::min(settings.distance, camera.farZ);
			const double tangent = std::tan(camera.fovAngleY / 2.0);
			const DVector forward = ToDouble(Rotate(Vector3{ 0.0f, 0.0f, -1.0f }, camera.rotation));
			const DVector right = ToDouble(Rotate(Vector3{ 1.0f, 0.0f, 0.0f }, camera.rotation));
			const DVector up = ToDouble(Rotate(Vector3{ 0.0f, 1.0f, 0.0f }, camera.rotation));
			const DVector position = Add(ToDouble(camera.position), c_origin);
			const DVector toLight = Scale(ToDouble(lightDirection), -settings.casterDistance);
			const double mapSize = settings.mapSize;
			// The sphere fills the map up to the border, give or take the half texel by which the map moves to its grid.
			const double inside = 1.0 - 2.0 * settings.borderTexels / mapSize;

			double sliceStart = nearZ;
			double coverStart = nearZ;
			for (size_t i = 0; i < count; i++)
			{
				const Scene::ShadowCascade& cascade = cascades[i];
				const double t = static_cast<double>(i + 1) / static_cast<double>(count);
				const double split = std::lerp(nearZ + (farZ - nearZ) * t, nearZ * std::pow(farZ / nearZ, t), static_cast<double>(settings.splitWeight));
				const double expectedEnd = i + 1 == count ? farZ : split;
				CheckNear("the end of a slice", cascade.end, expectedEnd, c_cascadeRoundings * c_rounding * farZ);
				CheckNear("the start of the blend of a slice", cascade.blendStart, cascade.end - (cascade.end - sliceStart) * settings.blendFraction,
					c_cascadeRoundings * c_rounding * farZ);
				Check(cascade.end > sliceStart && cascade.blendStart <= cascade.end && cascade.blendStart >= sliceStart,
					"each slice ends after the one before it and blends after its start");

				// The map is on a grid of its texels in the view of the light, whose origin is the world origin: its translation is
				// a whole number of texels. The view has no translation, so the last row of the product is that of the projection.
				const double halfSize = cascade.texelSize * mapSize / 2.0;
				for (int axis = 0; axis < 2; axis++)
				{
					const double texels = -cascade.viewProjection.m[3][axis] * mapSize / 2.0;
					CheckNear("the offset of a map in texels", texels, std::round(texels), 8.0 * c_rounding * (std::abs(texels) + mapSize));
				}

				// Every corner of the part of the view that the map covers is inside its border, and so are the casters up to the caster
				// distance toward the light from them.
				const double magnitude = Length(ToDouble(camera.position)) + cascade.end * (1.0 + tangent * (1.0 + aspectRatio))
					+ settings.casterDistance;
				// Meters from depth 0 to 1: the depth column of the product is the direction of the light divided by them.
				const double depthRange = 1.0
					/ Length(ToDouble(Vector3{ cascade.viewProjection.m[0][2], cascade.viewProjection.m[1][2], cascade.viewProjection.m[2][2] }));
				const double tolerance = c_cascadeRoundings * c_rounding * magnitude / halfSize;
				const double depthTolerance = c_cascadeRoundings * c_rounding * magnitude / depthRange;
				const DMatrix viewProjection = ToDouble(cascade.viewProjection);
				for (const double depth : { coverStart, static_cast<double>(cascade.end) })
				{
					for (const double sideways : { -1.0, 1.0 })
					{
						for (const double vertical : { -1.0, 1.0 })
						{
							const DVector corner = Add(Add(Add(position, Scale(forward, depth)), Scale(right, sideways * depth * tangent * aspectRatio)),
								Scale(up, vertical * depth * tangent));
							const DVector projected = Multiply(corner, viewProjection);
							Check(std::abs(projected[0]) <= inside + tolerance && std::abs(projected[1]) <= inside + tolerance,
								"a corner of the covered part of a slice is inside the border of the map");
							Check(projected[2] >= -depthTolerance && projected[2] <= 1.0 + depthTolerance, "a corner of a slice is in the depth of the map");
							const DVector caster = Multiply(Add(corner, toLight), viewProjection);
							Check(caster[2] >= -depthTolerance, "a caster up to the caster distance toward the light is in the depth of the map");
							Check(caster[2] <= projected[2] + depthTolerance, "depth grows away from the light");
						}
					}
				}
				sliceStart = cascade.end;
				coverStart = cascade.blendStart;
			}

			// The size of the maps depends on the lens, not on where the camera is or where it looks.
			Scene::Camera moved = camera;
			moved.position = random.GetVector3(10.0f);
			moved.rotation = random.GetRotation();
			std::array<Scene::ShadowCascade, c_maxCascades> movedCascades;
			Scene::ComputeShadowCascades(moved, aspectRatio, lightDirection, settings, std::span(movedCascades).first(count));
			for (size_t i = 0; i < count; i++)
			{
				Check(movedCascades[i].texelSize == cascades[i].texelSize && movedCascades[i].end == cascades[i].end
					&& movedCascades[i].blendStart == cascades[i].blendStart, "a moved camera keeps the slices and the size of their texels");
			}
		}
	}

	// ---------------------------------------------------------------------------------------- Spot and point shadows

	// Settings and lights that ComputeSpotShadow and ComputePointShadow accept, for the invalid inputs that change one of them.
	constexpr Scene::SpotPointShadowSettings c_spotPointSettings = { .nearZ = 0.05f, .mapSize = 1024, .borderTexels = 4 };
	constexpr Scene::SpotLight c_spotLight = { { 1.0f, 1.0f, 1.0f }, 1.0f, { 0.0f, 0.0f, 0.0f }, 3.0f, { 0.0f, -1.0f, 0.0f }, 0.2f, 0.35f, {} };
	constexpr Scene::PointLight c_pointLight = { { 1.0f, 1.0f, 1.0f }, 1.0f, { 0.0f, 0.0f, 0.0f }, 1.5f };

	// The point projected through the matrix and divided by w, with w kept in the last element.
	DVector Project(const DVector& point, const Matrix4x4& matrix)
	{
		const DVector projected = Multiply(point, ToDouble(matrix));
		return { projected[0] / projected[3], projected[1] / projected[3], projected[2] / projected[3], projected[3] };
	}

	// Depth after the division by w of a perspective view from nearZ to farZ for a point at this depth along its direction of view.
	double PerspectiveDepth(double depth, double nearZ, double farZ)
	{
		return farZ / (farZ - nearZ) * (1.0 - nearZ / depth);
	}

	void TestSpotPointShadows(Random& random)
	{
		constexpr uint32_t c_mapSizes[] = { 16, 256, 1024 };
		constexpr float c_maxBorderTexels = 4.0f;
		// Up to 8 degrees from vertical the view of a spot light takes z as up, so some lights are that steep.
		constexpr int c_steepLightInterval = 8;
		constexpr float c_steepSpread = 0.1f;
		constexpr int c_pointsPerLight = 16;
		// The matrices and the projected points go through fewer than this many roundings of the positions and depths.
		constexpr double c_shadowRoundings = 64.0;

		for (int sample = 0; sample < c_samples; sample++)
		{
			const Scene::SpotPointShadowSettings settings = { .nearZ = random.Get(0.01f, 0.5f),
				.mapSize = c_mapSizes[static_cast<size_t>(random.Get(0.0f, 1.0f) * std::size(c_mapSizes)) % std::size(c_mapSizes)],
				.borderTexels = static_cast<uint32_t>(random.Get(0.0f, c_maxBorderTexels)) };
			const double nearZ = settings.nearZ;
			const double mapSize = settings.mapSize;
			const double coverage = 1.0 - 2.0 * settings.borderTexels / mapSize;
			const Vector3 position = random.GetVector3(10.0f);
			const double farZ = settings.nearZ + random.Get(0.1f, 20.0f);
			const double depthScale = farZ / (farZ - nearZ);

			// A spot light: its cone fills the map up to the border, as seen along its axis.
			const Vector3 direction = sample % c_steepLightInterval == 0
				? Normalize(Vector3{ random.Get(-c_steepSpread, c_steepSpread), random.Get(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f,
					random.Get(-c_steepSpread, c_steepSpread) })
				: Normalize(random.GetDirection());
			const float outerConeAngle = random.Get(0.05f, 1.45f);
			const Scene::SpotLight spot = { { 1.0f, 1.0f, 1.0f }, 1.0f, position, static_cast<float>(farZ), direction, 0.0f, outerConeAngle, {} };
			const Scene::SpotShadow spotShadow = Scene::ComputeSpotShadow(spot, settings);
			const double tangent = std::tan(static_cast<double>(outerConeAngle));
			CheckNear("the texel scale of a spot light", spotShadow.texelScale, 2.0 * tangent / (coverage * mapSize),
				c_shadowRoundings * c_rounding * spotShadow.texelScale);

			const DVector axis = ToDouble(direction);
			const DVector across = Normalize(Cross(axis, std::abs(axis[0]) < 0.5 ? c_xAxis : c_yAxis));
			const DVector other = Cross(axis, across);
			for (int i = 0; i < c_pointsPerLight; i++)
			{
				// The first point is on the edge of the cone.
				const double angle = i == 0 ? outerConeAngle : random.Get(0.0f, outerConeAngle);
				const double azimuth = random.GetAngle();
				const double depth = random.Get(settings.nearZ, static_cast<float>(farZ));
				const DVector sideways = Add(Scale(across, std::cos(azimuth)), Scale(other, std::sin(azimuth)));
				const DVector point = Add(Add(ToDouble(position), c_origin), Scale(Add(axis, Scale(sideways, std::tan(angle))), depth));
				const DVector projected = Project(point, spotShadow.viewProjection);
				const double magnitude = Length(ToDouble(position)) + depth / std::cos(angle);
				CheckNear("w of a point lit by a spot light, its depth along the axis", projected[3], depth, c_shadowRoundings * c_rounding * magnitude);
				CheckNear("the distance of a point lit by a spot light from the center of the map", std::hypot(projected[0], projected[1]),
					coverage * std::tan(angle) / tangent, c_shadowRoundings * c_rounding * magnitude * coverage / (tangent * depth));
				CheckNear("the depth of a point lit by a spot light", projected[2], PerspectiveDepth(depth, nearZ, farZ),
					c_shadowRoundings * c_rounding * depthScale * (1.0 + nearZ * magnitude / (depth * depth)));
			}

			// A point light: a point belongs to the face along its largest component, which sees it inside the border.
			const Scene::PointLight pointLight = { { 1.0f, 1.0f, 1.0f }, 1.0f, position, static_cast<float>(farZ) };
			const Scene::PointShadow pointShadow = Scene::ComputePointShadow(pointLight, settings);
			CheckNear("the texel scale of a point light", pointShadow.texelScale, 2.0 / (coverage * mapSize),
				c_shadowRoundings * c_rounding * pointShadow.texelScale);
			for (int i = 0; i < c_pointsPerLight; i++)
			{
				// The first points are in the corners of the cube around the light, which are on the borders of three faces.
				constexpr int c_corners = 8;
				const DVector direction = i < c_corners
					? DVector{ (i & 1) != 0 ? 1.0 : -1.0, (i & 2) != 0 ? 1.0 : -1.0, (i & 4) != 0 ? 1.0 : -1.0, 0.0 }
					: ToDouble(random.GetDirection());
				const double depth = random.Get(settings.nearZ, static_cast<float>(farZ));
				const double largest = std::max({ std::abs(direction[0]), std::abs(direction[1]), std::abs(direction[2]) });
				const DVector offset = Scale(direction, depth / largest);
				const DVector point = Add(Add(ToDouble(position), c_origin), offset);
				const double magnitude = Length(ToDouble(position)) + Length(offset);
				for (uint32_t face = 0; face < Scene::c_pointShadowFaces; face++)
				{
					const uint32_t faceAxis = face / 2;
					const double sign = face % 2 == 0 ? 1.0 : -1.0;
					const DVector projected = Project(point, pointShadow.viewProjections[face]);
					CheckNear("w of a point lit by a point light, its depth along the axis of a face", projected[3], sign * offset[faceAxis],
						c_shadowRoundings * c_rounding * magnitude);
					if (sign * direction[faceAxis] != largest)
					{
						continue;
					}
					// Each face looks along its axis, so the other two components are the position across it.
					const double first = direction[(faceAxis + 1) % 3] / largest;
					const double second = direction[(faceAxis + 2) % 3] / largest;
					const double tolerance = c_shadowRoundings * c_rounding * magnitude * coverage / depth;
					CheckNear("the distance of a point lit by a point light from the center of its face", std::hypot(projected[0], projected[1]),
						coverage * std::hypot(first, second), tolerance);
					Check(std::max(std::abs(projected[0]), std::abs(projected[1])) <= coverage + tolerance,
						"a point lit by a point light is inside the border of its face");
					CheckNear("the depth of a point lit by a point light", projected[2], PerspectiveDepth(depth, nearZ, farZ),
						c_shadowRoundings * c_rounding * depthScale * (1.0 + nearZ * magnitude / (depth * depth)));
				}
			}
		}

		// The widest cone of a spot light that casts shadows still makes a finite map.
		Scene::SpotLight widest = c_spotLight;
		widest.outerConeAngle = std::nextafter(std::numbers::pi_v<float> / 2.0f, 0.0f);
		const Scene::SpotShadow widestShadow = Scene::ComputeSpotShadow(widest, c_spotPointSettings);
		Check(std::ranges::all_of(std::bit_cast<std::array<float, 16>>(widestShadow.viewProjection), [](float value) { return std::isfinite(value); }) &&
			std::isfinite(widestShadow.texelScale), "the map of a spot light with an outer cone angle just below a quarter turn is finite");
	}

	// ---------------------------------------------------------------------------------------- Quaternions

	void TestQuaternions(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			// An element of the normalized axis with 3.5 roundings, a sine and a product.
			const Vector3 axis = random.GetDirection();
			const float angle = random.GetAngle();
			CheckVector("QuaternionFromAxisAngle", ToDouble(QuaternionFromAxisAngle(axis, angle)), QuaternionAround(ToDouble(axis), angle),
				DirectX::XMQuaternionRotationAxis(Load(axis), angle), 4.5 + c_trigonometry, 4.5 + c_directXTrigonometry, c_ones);

			// Every term goes through its product and three additions. Without their signs, the terms add up to at most 1.
			const Quaternion a = random.GetRotation();
			const Quaternion b = random.GetRotation();
			CheckVector("a * b of quaternions", ToDouble(a * b), Concatenate(ToDouble(a), ToDouble(b)),
				DirectX::XMQuaternionMultiply(Load(a), Load(b)), 4.0, 4.0, c_ones);

			// Only signs change, so the result is exact.
			const Quaternion conjugate = Conjugate(a);
			DirectX::XMFLOAT4 directXConjugate;
			DirectX::XMStoreFloat4(&directXConjugate, DirectX::XMQuaternionConjugate(Load(a)));
			Check(conjugate.x == -a.x && conjugate.y == -a.y && conjugate.z == -a.z && conjugate.w == a.w &&
				std::bit_cast<std::array<float, 4>>(conjugate) == std::bit_cast<std::array<float, 4>>(directXConjugate),
				"Conjugate negates exactly the vector part, like DirectXMath");
			CheckVector("a * Conjugate(a)", ToDouble(a * conjugate), Concatenate(ToDouble(a), ToDouble(conjugate)),
				DirectX::XMQuaternionMultiply(Load(a), Load(conjugate)), 4.0, 4.0, c_ones);
			CheckNear("w of a * Conjugate(a) for a unit quaternion", (a * conjugate).w, 1.0, 1e-6);

			const Quaternion longer = { a.x * 3.0f, a.y * 3.0f, a.z * 3.0f, a.w * 3.0f };
			const DVector normalized = Normalize(ToDouble(longer));
			CheckVector("Normalize of a quaternion", ToDouble(Normalize(longer)), normalized, DirectX::XMQuaternionNormalize(Load(longer)), 3.5,
				3.5, Absolute(normalized));

			// The length of the input is off by up to one rounding, which counts twice. Then there are two cross products with a doubling
			// in between, at most twice as long as the vector, and two additions.
			const DVector vectorPart = { a.x, a.y, a.z, 0.0 };
			const DMatrix matrix = RotationAround(vectorPart, 2.0 * std::atan2(Length(vectorPart), a.w));
			CheckMatrix("ToMatrix", ToMatrix(a), matrix, DirectX::XMMatrixRotationQuaternion(Load(a)), 12.0, 12.0, c_allOnes);
			const Vector3 vector = random.GetVector3(10.0f);
			CheckVector("Rotate", ToDouble(Rotate(vector, a)), Multiply(ToDouble(vector), matrix), DirectX::XMVector3Rotate(Load(vector), Load(a)),
				12.0, 12.0, Scale(c_ones, Length(ToDouble(vector))));
		}
	}

	void CheckSlerp(const char* name, const Quaternion& a, const Quaternion& b, float t,
		const std::source_location& location = std::source_location::current())
	{
		CheckVector(name, ToDouble(Slerp(a, b, t)), InterpolateRotation(ToDouble(a), ToDouble(b), t),
			DirectX::XMQuaternionSlerp(Load(a), Load(b), t), 12.0, c_directXSlerp, c_ones, location);
	}

	void TestSlerp(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Quaternion a = random.GetRotation();
			const Quaternion b = random.GetRotation();
			const float t = random.Get(0.0f, 1.0f);
			CheckSlerp("Slerp", a, b, t);
			CheckSlerp("Slerp at the start", a, b, 0.0f);
			CheckSlerp("Slerp at the end", a, b, 1.0f);

			// b and -b are the same rotation.
			const Quaternion expected = Slerp(a, b, t);
			const Quaternion actual = Slerp(a, { -b.x, -b.y, -b.z, -b.w }, t);
			Check(std::memcmp(&expected, &actual, sizeof(Quaternion)) == 0, "Slerp takes the same way whatever the sign of the end is");

			// On both sides of the angle up to which Slerp uses a line instead of an arc.
			const double angle = std::pow(10.0, random.Get(-6.0f, -0.8f));
			const Quaternion close = ToQuaternion(Concatenate(ToDouble(a), QuaternionAround(ToDouble(random.GetDirection()), angle)));
			CheckSlerp("Slerp between almost equal rotations", a, close, t);
			CheckSlerp("Slerp between equal rotations", a, a, t);
		}

		// Half a turn is as far as rotations can be apart.
		CheckSlerp("Slerp over half a turn", c_noRotation, { 0.0f, 1.0f, 0.0f, 0.0f }, 0.25f);
	}

	// The normalized directions, their cross product and dot product, and the normalization of the quaternion made of them each
	// take a few roundings.
	constexpr double c_turnRoundings = 16.0;

	// The error of a quaternion from RotationBetween. The quaternion that it normalizes is 2 cos(angle / 2) long, which divides
	// the error: the angle between the directions, or near opposite the one between -from and to.
	double TurnTolerance(const Vector3& from, const Vector3& to)
	{
		const double cosine = Dot(Normalize(ToDouble(from)), Normalize(ToDouble(to)));
		const double turned = cosine > Internal::c_nearOppositeCosine ? cosine : -cosine;
		return c_turnRoundings * c_rounding / std::sqrt(2.0 * (1.0 + turned));
	}

	// Rotating a unit vector by a quaternion that is off by e moves it by up to 2 e, and takes 12 roundings (see TestQuaternions).
	void CheckTurns(const char* name, const Vector3& from, const Vector3& to, const Quaternion& turn,
		const std::source_location& location = std::source_location::current())
	{
		const DVector turned = ToDouble(Rotate(Normalize(from), turn));
		const DVector expected = Normalize(ToDouble(to));
		for (int i = 0; i < 3; i++)
		{
			CheckNear(name, turned[i], expected[i], 2.0 * TurnTolerance(from, to) + 12.0 * c_rounding, location);
		}
		CheckNear((std::string(name) + ": length").c_str(), Length(ToDouble(turn)), 1.0, 4.0 * c_rounding, location);
	}

	// from turned around the z axis by the angle and then reversed.
	Vector3 NearOpposite(const Vector3& from, double angle)
	{
		const DVector turned = RotateAround(ToDouble(from), c_zAxis, angle);
		return { static_cast<float>(-turned[0]), static_cast<float>(-turned[1]), static_cast<float>(-turned[2]) };
	}

	void TestRotationBetween(Random& random)
	{
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Vector3 from = random.GetDirection() * random.Get(0.1f, 10.0f);
			const Vector3 to = random.GetDirection() * random.Get(0.1f, 10.0f);
			const Quaternion turn = RotationBetween(from, to);
			CheckTurns("RotationBetween turns from into to", from, to, turn);

			// The smallest rotation turns around the axis perpendicular to both, by the angle between them.
			if (Dot(Normalize(from), Normalize(to)) > Internal::c_nearOppositeCosine)
			{
				const DVector a = Normalize(ToDouble(from));
				const DVector b = Normalize(ToDouble(to));
				const DVector axis = Cross(a, b);
				const DVector expected = QuaternionAround(axis, std::atan2(Length(axis), Dot(a, b)));
				for (int i = 0; i < 4; i++)
				{
					CheckNear("RotationBetween is the smallest rotation", ToDouble(turn)[i], expected[i], TurnTolerance(from, to));
				}
			}
		}

		// A vector and itself scaled normalize to the same direction, whose cross product is exactly 0.
		const Quaternion same = RotationBetween({ 1.0f, 2.0f, 3.0f }, { 2.0f, 4.0f, 6.0f });
		Check(same.x == 0.0f && same.y == 0.0f && same.z == 0.0f && same.w == 1.0f, "RotationBetween of one direction turns nothing");

		// The x axis is the one least along z, so the half turn is around z cross x = y.
		const Quaternion opposite = RotationBetween({ 0.0f, 0.0f, 2.0f }, { 0.0f, 0.0f, -1.0f });
		Check(opposite.x == 0.0f && opposite.y == 1.0f && opposite.z == 0.0f && opposite.w == 0.0f,
			"RotationBetween of opposite axes turns half a turn around the cross product with the axis least along them");
		const Quaternion general = RotationBetween({ 1.0f, 2.0f, 3.0f }, { -1.0f, -2.0f, -3.0f });
		CheckTurns("RotationBetween of opposite directions", { 1.0f, 2.0f, 3.0f }, { -1.0f, -2.0f, -3.0f }, general);
		CheckNear("RotationBetween of opposite directions turns half a turn", general.w, 0.0, c_turnRoundings * c_rounding);

		// On both sides of the angle from opposite, acos(-c_nearOppositeCosine) = 0.014142, below which the directions count as
		// near opposite. The direction lies in the xy plane, so turning it around z moves it by the angle.
		constexpr Vector3 c_flat = { 1.0f, 0.5f, 0.0f };
		for (const double angle : { 0.0, 0.5e-3, 0.01, 0.014, 0.0143, 0.02, 0.1 })
		{
			const Vector3 to = NearOpposite(c_flat, angle);
			CheckTurns("RotationBetween of directions near opposite", c_flat, to, RotationBetween(c_flat, to));
		}
	}

	void TestToQuaternion(Random& random)
	{
		// The rotation matrix takes 12 roundings (see TestQuaternions) and the scale 1. Normalizing the rows takes 3.5 each, and the
		// formula a square root, a division and sums of two elements, divided by at least 2.
		constexpr double c_roundings = 24.0;
		for (int sample = 0; sample < c_samples; sample++)
		{
			const Quaternion rotation = random.GetRotation();
			const Matrix4x4 matrix = Scaling({ random.Get(0.1f, 10.0f), random.Get(0.1f, 10.0f), random.Get(0.1f, 10.0f) }) * ToMatrix(rotation) *
				Translation(random.GetVector3(100.0f));
			const Quaternion result = ToQuaternion(matrix);

			// q and -q are the same rotation.
			const DVector expected = Scale(ToDouble(rotation), Dot(ToDouble(result), ToDouble(rotation)) < 0.0 ? -1.0 : 1.0);
			DirectX::XMVECTOR directX = DirectX::XMQuaternionRotationMatrix(Load(ToMatrix(rotation)));
			if (DirectX::XMVectorGetX(DirectX::XMVector4Dot(directX, Load(expected))) < 0.0f)
			{
				directX = DirectX::XMVectorNegate(directX);
			}
			CheckVector("ToQuaternion", ToDouble(result), expected, directX, c_roundings, c_roundings, c_ones);
		}

		// Half turns around each axis and no turn take each of the four ways of the formula, exactly.
		for (const Quaternion& rotation : { c_noRotation, Quaternion{ 1.0f, 0.0f, 0.0f, 0.0f }, Quaternion{ 0.0f, 1.0f, 0.0f, 0.0f },
			Quaternion{ 0.0f, 0.0f, 1.0f, 0.0f } })
		{
			const Quaternion result = ToQuaternion(Scaling({ 2.0f, 3.0f, 4.0f }) * ToMatrix(rotation));
			const float sign = Dot(ToDouble(result), ToDouble(rotation)) < 0.0 ? -1.0f : 1.0f;
			Check(result.x == sign * rotation.x && result.y == sign * rotation.y && result.z == sign * rotation.z && result.w == sign * rotation.w,
				"ToQuaternion of a half turn around an axis or of no turn is exact");
		}
	}

	// ---------------------------------------------------------------------------------------- Camera

	void TestCamera(Random& random)
	{
		// The rotation of the view comes from ToMatrix with 12 roundings (see TestQuaternions). Its products with the position add 3
		// to the last row, whose elements are up to the sum of the absolute coordinates of the position.
		constexpr double c_viewRoundings = 15.0;

		// For an up vector perpendicular to the direction of view (see TestLookAt). DirectXMath rotates its input with 12 more.
		constexpr double c_lookAtRoundings = 18.5;
		constexpr double c_directXLookToRoundings = c_lookAtRoundings + 12.0;

		constexpr Vector3 forward = { 0.0f, 0.0f, -1.0f };
		constexpr Vector3 up = { 0.0f, 1.0f, 0.0f };

		for (int sample = 0; sample < c_samples; sample++)
		{
			const Scene::Camera camera = { random.GetVector3(100.0f), random.GetRotation(), random.Get(0.1f, 3.0f), random.Get(0.01f, 1.0f),
				random.Get(10.0f, 10000.0f) };
			const DVector position = Add(ToDouble(camera.position), c_origin);
			const double positionSum = std::abs(position[0]) + std::abs(position[1]) + std::abs(position[2]);
			const DMatrix viewMagnitude = { c_ones, c_ones, c_ones, { positionSum, positionSum, positionSum, 1.0 } };

			// Without rotation the camera looks along -z with y up, which LookAtRH makes from a target in front of it.
			Scene::Camera unrotated = camera;
			unrotated.rotation = c_noRotation;
			const Matrix4x4 unrotatedView = Scene::ViewMatrix(unrotated);
			const Vector3 target = camera.position + forward;
			CheckMatrix("ViewMatrix without rotation", unrotatedView, Invert({ c_xAxis, c_yAxis, c_zAxis, position }),
				DirectX::XMMatrixLookAtRH(Load(camera.position), Load(target), Load(up)), c_viewRoundings, c_lookAtRoundings, viewMagnitude);
			const Matrix4x4 lookAt = LookAtRH(camera.position, target, up);
			for (int row = 0; row < 4; row++)
			{
				for (int column = 0; column < 4; column++)
				{
					CheckNear("ViewMatrix without rotation compared with LookAtRH", unrotatedView.m[row][column], lookAt.m[row][column],
						(c_viewRoundings + c_lookAtRoundings) * c_rounding * viewMagnitude[row][column]);
				}
			}

			// The world transform of the camera turns it and then moves it.
			const DVector vectorPart = { camera.rotation.x, camera.rotation.y, camera.rotation.z, 0.0 };
			DMatrix world = RotationAround(vectorPart, 2.0 * std::atan2(Length(vectorPart), camera.rotation.w));
			world[3] = position;
			const Matrix4x4 view = Scene::ViewMatrix(camera);
			const DirectX::XMVECTOR directXRotation = Load(camera.rotation);
			CheckMatrix("ViewMatrix", view, Invert(world), DirectX::XMMatrixLookToRH(Load(camera.position),
				DirectX::XMVector3Rotate(Load(forward), directXRotation), DirectX::XMVector3Rotate(Load(up), directXRotation)),
				c_viewRoundings, c_directXLookToRoundings, viewMagnitude);

			// Every element of the product goes through the errors of the elements of the view, times those of the world transform.
			const DMatrix product = Multiply(ToDouble(view), world);
			const DMatrix productMagnitude = Multiply(viewMagnitude, Absolute(world));
			const DMatrix identity = ToDouble(c_identity);
			for (int row = 0; row < 4; row++)
			{
				for (int column = 0; column < 4; column++)
				{
					CheckNear("ViewMatrix * world transform of the camera", product[row][column], identity[row][column],
						c_viewRoundings * c_rounding * productMagnitude[row][column]);
				}
			}

			// A point in front of the camera is on the negative z axis of the view, at its distance from the camera. It is rounded once
			// when it is stored, has the errors of the view, and TransformPoint adds 3 roundings.
			const double distance = random.Get(1.0f, 100.0f);
			const DVector inFront = Add(position, Scale(world[2], -distance));
			const Vector3 point = { static_cast<float>(inFront[0]), static_cast<float>(inFront[1]), static_cast<float>(inFront[2]) };
			const Vector3 viewed = TransformPoint(point, view);
			const double pointTolerance = (1.0 + c_viewRoundings + 3.0) * c_rounding
				* (std::abs(point.x) + std::abs(point.y) + std::abs(point.z) + positionSum);
			CheckNear("x of a point in front of the camera", viewed.x, 0.0, pointTolerance);
			CheckNear("y of a point in front of the camera", viewed.y, 0.0, pointTolerance);
			CheckNear("z of a point in front of the camera", viewed.z, -distance, pointTolerance);

			const float aspectRatio = random.Get(0.2f, 5.0f);
			const Matrix4x4 projection = Scene::ProjectionMatrix(camera, aspectRatio);
			const Matrix4x4 perspective = PerspectiveFovRH(camera.fovAngleY, aspectRatio, camera.nearZ, camera.farZ);
			Check(std::memcmp(&projection, &perspective, sizeof(Matrix4x4)) == 0,
				"ProjectionMatrix is PerspectiveFovRH with the values of the camera");
		}
	}

	// ---------------------------------------------------------------------------------------- Conventions

	void CheckPoint(const char* name, const Vector3& actual, const Vector3& expected,
		const std::source_location& location = std::source_location::current())
	{
		// The values are at most 10 and go through fewer than 10 roundings.
		constexpr double c_tolerance = 10.0 * 10.0 * c_rounding;
		CheckNear((std::string("x of ") + name).c_str(), actual.x, expected.x, c_tolerance, location);
		CheckNear((std::string("y of ") + name).c_str(), actual.y, expected.y, c_tolerance, location);
		CheckNear((std::string("z of ") + name).c_str(), actual.z, expected.z, c_tolerance, location);
	}

	// Answers that are known without calculating. They change if a convention does.
	void TestConventions()
	{
		constexpr float c_quarterTurn = std::numbers::pi_v<float> / 2.0f;
		constexpr Vector3 zero = { 0.0f, 0.0f, 0.0f };
		constexpr Vector3 x = { 1.0f, 0.0f, 0.0f };
		constexpr Vector3 y = { 0.0f, 1.0f, 0.0f };
		constexpr Vector3 z = { 0.0f, 0.0f, 1.0f };

		// Right-handed axes, counterclockwise rotation, angles in radians.
		CheckPoint("cross(x, y)", Cross(x, y), z);
		CheckPoint("y turned around x", TransformPoint(y, RotationX(c_quarterTurn)), z);
		CheckPoint("z turned around y", TransformPoint(z, RotationY(c_quarterTurn)), x);
		CheckPoint("x turned around z", TransformPoint(x, RotationZ(c_quarterTurn)), y);
		CheckPoint("x turned around a z axis of length 2", TransformPoint(x, RotationAxis(z * 2.0f, c_quarterTurn)), y);
		CheckPoint("x turned by a quaternion around a z axis of length 2", Rotate(x, QuaternionFromAxisAngle(z * 2.0f, c_quarterTurn)), y);

		// The translation is the last row, which is also the last one in memory. Points move with it, directions do not.
		const Matrix4x4 translation = Translation({ 1.0f, 2.0f, 3.0f });
		const auto elements = std::bit_cast<std::array<float, 16>>(translation);
		Check(elements[12] == 1.0f && elements[13] == 2.0f && elements[14] == 3.0f && translation.m[3][0] == 1.0f, "the translation is the last row");
		CheckPoint("a translated point", TransformPoint(x, translation), { 2.0f, 2.0f, 3.0f });
		CheckPoint("a translated direction", TransformDirection(x, translation), x);
		const Vector4 homogeneous = Vector4{ 1.0f, 0.0f, 0.0f, 1.0f } * translation;
		CheckPoint("a translated point with w = 1", { homogeneous.x, homogeneous.y, homogeneous.z }, { 2.0f, 2.0f, 3.0f });

		// A product of matrices applies the left one first.
		CheckPoint("a point that is moved and then turned", TransformPoint(x, Translation(x) * RotationZ(c_quarterTurn)), { 0.0f, 2.0f, 0.0f });
		CheckPoint("a point that is turned and then moved", TransformPoint(x, RotationZ(c_quarterTurn) * Translation(x)), { 1.0f, 1.0f, 0.0f });

		// So does a product of quaternions: x turns to y around z, and y to z around x. The other way around, x stays and turns to y.
		const Quaternion aroundZ = QuaternionFromAxisAngle(z, c_quarterTurn);
		const Quaternion aroundX = QuaternionFromAxisAngle(x, c_quarterTurn);
		CheckPoint("x turned around z and then around x", Rotate(x, aroundZ * aroundX), z);
		CheckPoint("x turned around x and then around z", Rotate(x, aroundX * aroundZ), y);
		CheckPoint("x turned by the matrix of a product of quaternions", TransformPoint(x, ToMatrix(aroundZ * aroundX)), z);
		CheckPoint("x turned by the product of the matrices of quaternions", TransformPoint(x, ToMatrix(aroundZ) * ToMatrix(aroundX)), z);
		CheckPoint("x in the middle of a quarter turn", Rotate(x, Slerp(c_noRotation, aroundZ, 0.5f)), { std::sqrt(0.5f), std::sqrt(0.5f), 0.0f });

		// The camera looks along -z with x to the right and y up.
		const Matrix4x4 fromZ = LookAtRH({ 0.0f, 0.0f, 5.0f }, zero, y);
		CheckPoint("a point right of and above the target, seen from the z axis", TransformPoint({ 1.0f, 2.0f, 0.0f }, fromZ), { 1.0f, 2.0f, -5.0f });
		const Matrix4x4 fromX = LookAtRH({ 5.0f, 0.0f, 0.0f }, zero, y * 10.0f);
		CheckPoint("a point right of and above the target, seen from the x axis", TransformPoint({ 0.0f, 2.0f, -1.0f }, fromX), { 1.0f, 2.0f, -5.0f });

		// After the projection, depth is 0 at the near and 1 at the far plane, y points up, and w is the distance.
		const Matrix4x4 projection = PerspectiveFovRH(c_quarterTurn, 2.0f, 1.0f, 10.0f);
		const Vector4 nearPoint = Vector4{ 0.0f, 0.0f, -1.0f, 1.0f } * projection;
		CheckPoint("the middle of the near plane", { nearPoint.x, nearPoint.y, nearPoint.z }, zero);
		CheckNear("w of the near plane", nearPoint.w, 1.0, 0.0);
		const Vector4 farPoint = Vector4{ 20.0f, 10.0f, -10.0f, 1.0f } * projection;
		CheckPoint("the upper right corner of the far plane", { farPoint.x / farPoint.w, farPoint.y / farPoint.w, farPoint.z / farPoint.w },
			{ 1.0f, 1.0f, 1.0f });
		CheckNear("w of the far plane", farPoint.w, 10.0, 0.0);

		// A parallel projection takes the box from left, bottom and the near plane to the right, top and the far plane to x and y from
		// -1 to 1 and depth from 0 to 1.
		const Matrix4x4 parallel = OrthographicOffCenterRH(-1.0f, 3.0f, -2.0f, 2.0f, 1.0f, 5.0f);
		CheckPoint("the lower left corner of the near plane of a parallel projection", TransformPoint({ -1.0f, -2.0f, -1.0f }, parallel),
			{ -1.0f, -1.0f, 0.0f });
		CheckPoint("the upper right corner of the far plane of a parallel projection", TransformPoint({ 3.0f, 2.0f, -5.0f }, parallel),
			{ 1.0f, 1.0f, 1.0f });

		// Scaled by 2, 4 and 8, then moved.
		const Matrix4x4 transform = Scaling({ 2.0f, 4.0f, 8.0f }) * translation;
		CheckPoint("a transformed point", TransformPoint({ 1.0f, 1.0f, 1.0f }, transform), { 3.0f, 6.0f, 11.0f });
		CheckPoint("a point transformed back", TransformPoint({ 3.0f, 6.0f, 11.0f }, Inverse(transform)), { 1.0f, 1.0f, 1.0f });
		const Matrix4x4 unchanged = transform * c_identity;
		Check(std::memcmp(&unchanged, &transform, sizeof(Matrix4x4)) == 0, "a product with the identity is exactly the other matrix");
	}

	// ---------------------------------------------------------------------------------------- Memory

	// Without access to the memory before first and after last, reading or writing one byte too much is an access violation.
	template <typename TVector>
	bool StaysInside(TVector* first, TVector* last)
	{
		const TVector a = *first;
		const TVector b = *last;
		float sum = 0.0f;
		__try
		{
			for (TVector* result : { first, last })
			{
				sum += Dot(*first, *last) + Length(*first) + Length(*last);
				new (result) TVector(*first + *last);
				new (result) TVector(*first - *last);
				new (result) TVector(*first * 2.0f);
				new (result) TVector(*first / 2.0f);
				new (result) TVector(Lerp(*first, *last, 0.5f));
				*first = a;
				*last = b;
				new (result) TVector(Normalize(*result));
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
		return std::isfinite(sum);
	}

	bool Vector3FunctionsStayInside(Vector3* first, Vector3* last)
	{
		float sum = 0.0f;
		__try
		{
			for (Vector3* result : { first, last })
			{
				*first = { 1.0f, 2.0f, 3.0f };
				*last = { 3.0f, 2.0f, 1.0f };
				const Matrix4x4 matrix = Translation(*first) * Scaling(*last) * RotationAxis(*first, 1.0f) * RotationAxis(*last, 1.0f);
				const Quaternion rotation = QuaternionFromAxisAngle(*first, 1.0f) * QuaternionFromAxisAngle(*last, 1.0f);
				sum += LookAtRH(*first, *last, *last).m[3][2] + LookAtRH(*last, *first, *first).m[3][2];
				new (result) Vector3(Cross(*first, *last));
				new (result) Vector3(TransformPoint(*result, matrix));
				new (result) Vector3(TransformDirection(*result, matrix));
				new (result) Vector3(Rotate(*result, rotation));
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
		return std::isfinite(sum);
	}

	void TestMemoryAccess()
	{
		SYSTEM_INFO system;
		GetSystemInfo(&system);
		const size_t pageSize = system.dwPageSize;

		// Only the middle one of three pages can be accessed.
		auto* const pages = static_cast<std::byte*>(VirtualAlloc(nullptr, 3 * pageSize, MEM_RESERVE, PAGE_NOACCESS));
		if (pages == nullptr || VirtualAlloc(pages + pageSize, pageSize, MEM_COMMIT, PAGE_READWRITE) == nullptr)
		{
			Check(false, "the memory for the test is allocated");
			return;
		}
		std::byte* const begin = pages + pageSize;
		std::byte* const end = begin + pageSize;

		Check(StaysInside(new (begin) Vector2{ 1.0f, 2.0f }, new (end - sizeof(Vector2)) Vector2{ 2.0f, 1.0f }),
			"functions read and write only the 8 bytes of a Vector2");
		Vector3* const first = new (begin) Vector3{ 1.0f, 2.0f, 3.0f };
		Vector3* const last = new (end - sizeof(Vector3)) Vector3{ 3.0f, 2.0f, 1.0f };
		Check(StaysInside(first, last), "functions read and write only the 12 bytes of a Vector3");
		Check(Vector3FunctionsStayInside(first, last), "functions that only Vector3 has read and write only its 12 bytes");
		VirtualFree(pages, 0, MEM_RELEASE);

		Vector3 neighbours[] = { { 1.0f, 2.0f, 3.0f }, { 4.0f, 5.0f, 6.0f }, { 7.0f, 8.0f, 9.0f } };
		new (&neighbours[1]) Vector3(neighbours[1] * 2.0f);
		Check(neighbours[0].z == 3.0f && neighbours[1].x == 8.0f && neighbours[1].z == 12.0f && neighbours[2].x == 7.0f,
			"writing a Vector3 does not change its neighbours");
	}

	// ---------------------------------------------------------------------------------------- Invalid input

#if !defined(NDEBUG)
	struct InvalidInput
	{
		const char* Name;
		void (*Call)();
	};

	const InvalidInput c_invalidInputs[] =
	{
		{ "Normalize of a Vector2 without length asserts", [] { Normalize(Vector2{ 0.0f, 0.0f }); } },
		{ "Normalize of a Vector3 without length asserts", [] { Normalize(Vector3{ 0.0f, 0.0f, 0.0f }); } },
		{ "Normalize of a Vector4 without length asserts", [] { Normalize(Vector4{ 0.0f, 0.0f, 0.0f, 0.0f }); } },
		{ "Normalize of a quaternion without length asserts", [] { Normalize(Quaternion{ 0.0f, 0.0f, 0.0f, 0.0f }); } },
		{ "Normalize of a length whose square is infinite asserts", [] { Normalize(Vector3{ 1e30f, 0.0f, 0.0f }); } },
		{ "Inverse of a matrix with a row of zeros asserts", [] { Inverse(Scaling({ 1.0f, 0.0f, 1.0f })); } },
		{ "Inverse of a flat matrix asserts, even if rounding leaves a determinant other than 0", []
			{
				Inverse(RotationAxis({ 1.0f, 2.0f, 3.0f }, 0.7f) * Scaling({ 1.0f, 0.0f, 1.0f }) * RotationAxis({ -2.0f, 1.0f, 1.0f }, 1.1f));
			} },
		{ "Inverse of a matrix with a determinant below the range of float asserts", [] { Inverse(Scaling({ 1e-13f, 1e-13f, 1e-13f })); } },
		{ "TransformPoint with a projection asserts", [] { TransformPoint({ 1.0f, 1.0f, 1.0f }, PerspectiveFovRH(1.0f, 1.0f, 0.1f, 10.0f)); } },
		{ "TransformPoint with a transposed matrix asserts", []
			{
				TransformPoint({ 1.0f, 1.0f, 1.0f }, Transpose(Translation({ 1.0f, 2.0f, 3.0f })));
			} },
		{ "TransformDirection with a projection asserts", []
			{
				TransformDirection({ 1.0f, 1.0f, 1.0f }, PerspectiveFovRH(1.0f, 1.0f, 0.1f, 10.0f));
			} },
		{ "RotationAxis without an axis asserts", [] { RotationAxis({ 0.0f, 0.0f, 0.0f }, 1.0f); } },
		{ "LookAtRH with the target at the eye asserts", [] { LookAtRH({ 1.0f, 2.0f, 3.0f }, { 1.0f, 2.0f, 3.0f }, { 0.0f, 1.0f, 0.0f }); } },
		{ "LookAtRH with up along the direction of view asserts", [] { LookAtRH({ 0.1f, 0.2f, 0.3f }, { 0.0f, 0.0f, 0.0f }, { 0.3f, 0.6f, 0.9f }); } },
		{ "LookAtRH without up asserts", [] { LookAtRH({ 1.0f, 2.0f, 3.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }); } },
		{ "PerspectiveFovRH without a field of view asserts", [] { PerspectiveFovRH(0.0f, 1.0f, 0.1f, 10.0f); } },
		{ "PerspectiveFovRH with a field of view of half a turn asserts", [] { PerspectiveFovRH(std::numbers::pi_v<float>, 1.0f, 0.1f, 10.0f); } },
		{ "PerspectiveFovRH without an aspect ratio asserts", [] { PerspectiveFovRH(1.0f, 0.0f, 0.1f, 10.0f); } },
		{ "PerspectiveFovRH with the near plane at the camera asserts", [] { PerspectiveFovRH(1.0f, 1.0f, 0.0f, 10.0f); } },
		{ "PerspectiveFovRH with equal planes asserts", [] { PerspectiveFovRH(1.0f, 1.0f, 10.0f, 10.0f); } },
		{ "OrthographicOffCenterRH without a width asserts", [] { OrthographicOffCenterRH(1.0f, 1.0f, -1.0f, 1.0f, 0.0f, 1.0f); } },
		{ "OrthographicOffCenterRH without a height asserts", [] { OrthographicOffCenterRH(-1.0f, 1.0f, 2.0f, 2.0f, 0.0f, 1.0f); } },
		{ "OrthographicOffCenterRH with equal planes asserts", [] { OrthographicOffCenterRH(-1.0f, 1.0f, -1.0f, 1.0f, 3.0f, 3.0f); } },
		{ "QuaternionFromAxisAngle without an axis asserts", [] { QuaternionFromAxisAngle({ 0.0f, 0.0f, 0.0f }, 1.0f); } },
		{ "Rotate with a quaternion of length 2 asserts", [] { Rotate({ 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 2.0f }); } },
		{ "ToMatrix with a quaternion of length 2 asserts", [] { ToMatrix({ 0.0f, 0.0f, 0.0f, 2.0f }); } },
		{ "Slerp from a quaternion of length 2 asserts", [] { Slerp({ 0.0f, 0.0f, 0.0f, 2.0f }, c_noRotation, 0.5f); } },
		{ "Slerp to a quaternion of length 2 asserts", [] { Slerp(c_noRotation, { 0.0f, 0.0f, 0.0f, 2.0f }, 0.5f); } },
		{ "Slerp past the end asserts", [] { Slerp(c_noRotation, { 1.0f, 0.0f, 0.0f, 0.0f }, 1.5f); } },
		{ "RotationBetween from a vector without length asserts", [] { RotationBetween({ 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }); } },
		{ "RotationBetween to a vector without length asserts", [] { RotationBetween({ 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }); } },
		{ "ToQuaternion of a matrix with a row of zeros asserts", [] { ToQuaternion(Scaling({ 1.0f, 0.0f, 1.0f })); } },
		{ "ViewMatrix with a rotation of length 2 asserts", []
			{
				Scene::ViewMatrix({ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 2.0f }, 1.0f, 0.1f, 10.0f });
			} },
		{ "ProjectionMatrix with the near plane at the camera asserts", []
			{
				Scene::ProjectionMatrix({ { 0.0f, 0.0f, 0.0f }, c_noRotation, 1.0f, 0.0f, 10.0f }, 1.0f);
			} },
		{ "ComputeShadowCascades without cascades asserts", [] { ComputeCascades(c_cascadeCamera, 1.0f, c_down, c_cascadeSettings, 0); } },
		{ "ComputeShadowCascades without an aspect ratio asserts", [] { ComputeCascades(c_cascadeCamera, 0.0f, c_down, c_cascadeSettings, 4); } },
		{ "ComputeShadowCascades with a light direction of length 2 asserts", []
			{
				ComputeCascades(c_cascadeCamera, 1.0f, c_down * 2.0f, c_cascadeSettings, 4);
			} },
		{ "ComputeShadowCascades with the distance at the near plane asserts", []
			{
				Scene::ShadowCascadeSettings settings = c_cascadeSettings;
				settings.distance = c_cascadeCamera.nearZ;
				ComputeCascades(c_cascadeCamera, 1.0f, c_down, settings, 4);
			} },
		{ "ComputeShadowCascades with a split weight above 1 asserts", []
			{
				Scene::ShadowCascadeSettings settings = c_cascadeSettings;
				settings.splitWeight = 1.5f;
				ComputeCascades(c_cascadeCamera, 1.0f, c_down, settings, 4);
			} },
		{ "ComputeShadowCascades with a blend over the whole slice asserts", []
			{
				Scene::ShadowCascadeSettings settings = c_cascadeSettings;
				settings.blendFraction = 1.0f;
				ComputeCascades(c_cascadeCamera, 1.0f, c_down, settings, 4);
			} },
		{ "ComputeShadowCascades with a negative caster distance asserts", []
			{
				Scene::ShadowCascadeSettings settings = c_cascadeSettings;
				settings.casterDistance = -1.0f;
				ComputeCascades(c_cascadeCamera, 1.0f, c_down, settings, 4);
			} },
		{ "ComputeShadowCascades with a map no larger than its borders asserts", []
			{
				Scene::ShadowCascadeSettings settings = c_cascadeSettings;
				settings.mapSize = 2 * settings.borderTexels + 1;
				ComputeCascades(c_cascadeCamera, 1.0f, c_down, settings, 4);
			} },
		{ "ComputeSpotShadow with an outer cone angle of a quarter turn asserts", []
			{
				Scene::SpotLight light = c_spotLight;
				light.outerConeAngle = std::numbers::pi_v<float> / 2.0f;
				Scene::ComputeSpotShadow(light, c_spotPointSettings);
			} },
		{ "ComputeSpotShadow with a direction of length 2 asserts", []
			{
				Scene::SpotLight light = c_spotLight;
				light.direction = c_down * 2.0f;
				Scene::ComputeSpotShadow(light, c_spotPointSettings);
			} },
		{ "ComputeSpotShadow with the range at the near plane asserts", []
			{
				Scene::SpotLight light = c_spotLight;
				light.range = c_spotPointSettings.nearZ;
				Scene::ComputeSpotShadow(light, c_spotPointSettings);
			} },
		{ "ComputePointShadow with the range at the near plane asserts", []
			{
				Scene::PointLight light = c_pointLight;
				light.range = c_spotPointSettings.nearZ;
				Scene::ComputePointShadow(light, c_spotPointSettings);
			} },
		{ "ComputePointShadow without a near plane asserts", []
			{
				Scene::SpotPointShadowSettings settings = c_spotPointSettings;
				settings.nearZ = 0.0f;
				Scene::ComputePointShadow(c_pointLight, settings);
			} },
		{ "ComputePointShadow with a map no larger than its borders asserts", []
			{
				Scene::SpotPointShadowSettings settings = c_spotPointSettings;
				settings.mapSize = 2 * settings.borderTexels;
				Scene::ComputePointShadow(c_pointLight, settings);
			} },
	};

	// A failed assert ends the process, so every input gets its own one.
	void TestInvalidInput()
	{
		constexpr intptr_t c_abortExitCode = 3;
		char* path = nullptr;
		_get_pgmptr(&path);
		for (size_t i = 0; i < std::size(c_invalidInputs); i++)
		{
			Check(_spawnl(_P_WAIT, path, "MathTests", std::to_string(i).c_str(), nullptr) == c_abortExitCode, c_invalidInputs[i].Name);
		}
	}
#endif
}

// In Debug, the argument is the index of an invalid input that has to end the process.
int main([[maybe_unused]] int argumentCount, [[maybe_unused]] char** arguments)
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

#if !defined(NDEBUG)
	if (argumentCount == 2)
	{
		FILE* ignored = nullptr;
		freopen_s(&ignored, "NUL", "w", stderr);
		c_invalidInputs[std::stoul(arguments[1])].Call();
		return EXIT_SUCCESS;
	}
	TestInvalidInput();
#endif

	Random random;
	TestVector<Vector2>(random);
	TestVector<Vector3>(random);
	TestVector<Vector4>(random);
	TestCross(random);
	TestProducts(random);
	TestInverse(random);
	TestTransformMatrices(random);
	TestLookAt(random);
	TestPerspective(random);
	TestOrthographic(random);
	TestQuaternions(random);
	TestSlerp(random);
	TestRotationBetween(random);
	TestToQuaternion(random);
	TestCamera(random);
	TestShadowCascades(random);
	TestSpotPointShadows(random);
	TestConventions();
	TestMemoryAccess();

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
