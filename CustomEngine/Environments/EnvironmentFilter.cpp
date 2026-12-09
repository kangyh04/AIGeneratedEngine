#include "EnvironmentFilter.h"

#include "Ggx.h"
#include "Half.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <execution>
#include <format>
#include <numeric>
#include <stdexcept>

namespace Environments
{
	namespace
	{
		constexpr uint32_t c_cubeFaces = 6;
		constexpr size_t c_channels = 3;
		constexpr float c_texelCenter = 0.5f;
		// Above this |N·z| the tangent frame of a direction starts from x instead of z, which would be nearly parallel to it.
		constexpr float c_maxUpCosine = 0.999f;
		// ITU-R BT.709: the luminance of linear RGB with the primaries of sRGB.
		constexpr Math::Vector3 c_luminanceWeights = { 0.2126f, 0.7152f, 0.0722f };

		enum Face : uint32_t { PositiveX, NegativeX, PositiveY, NegativeY, PositiveZ, NegativeZ };

		Math::Vector3 Texel(const CubeImage& cube, uint32_t face, uint32_t x, uint32_t y)
		{
			const float* const texel = cube.texels.data() + ((size_t{ face } * cube.size + y) * cube.size + x) * c_channels;
			return { texel[0], texel[1], texel[2] };
		}

		void Store(CubeImage& cube, uint32_t face, uint32_t x, uint32_t y, const Math::Vector3& color)
		{
			float* const texel = cube.texels.data() + ((size_t{ face } * cube.size + y) * cube.size + x) * c_channels;
			texel[0] = color.x;
			texel[1] = color.y;
			texel[2] = color.z;
		}

		CubeImage EmptyCube(uint32_t size)
		{
			return { size, std::vector<float>(size_t{ c_cubeFaces } * size * size * c_channels) };
		}

		// The texel centers around a coordinate along a row or column of n texels, clamped to its ends, and the weight of the second.
		void Neighbors(float coordinate, uint32_t n, uint32_t& first, uint32_t& second, float& weight)
		{
			const float position = coordinate * static_cast<float>(n) - c_texelCenter;
			const float lower = std::floor(position);
			weight = position - lower;
			const int64_t index = static_cast<int64_t>(lower);
			first = static_cast<uint32_t>(std::clamp<int64_t>(index, 0, n - 1));
			second = static_cast<uint32_t>(std::clamp<int64_t>(index + 1, 0, n - 1));
		}

		// shortcut: bilinear filtering stops at the edges of a face, so near an edge it reads one face only; filter across the faces
		// if seams show in rough reflections.
		Math::Vector3 SampleFace(const CubeImage& cube, uint32_t face, float s, float t)
		{
			uint32_t x0, x1, y0, y1;
			float wx, wy;
			Neighbors(s, cube.size, x0, x1, wx);
			Neighbors(t, cube.size, y0, y1, wy);
			const Math::Vector3 top = Math::Lerp(Texel(cube, face, x0, y0), Texel(cube, face, x1, y0), wx);
			const Math::Vector3 bottom = Math::Lerp(Texel(cube, face, x0, y1), Texel(cube, face, x1, y1), wx);
			return Math::Lerp(top, bottom, wy);
		}

		// Trilinear: bilinear in the two mips around the level of detail, then between them.
		Math::Vector3 SampleCube(const std::vector<CubeImage>& mips, const Math::Vector3& direction, float lod)
		{
			uint32_t face = 0;
			float s = 0.0f;
			float t = 0.0f;
			CubePoint(direction, face, s, t);
			const float level = std::clamp(lod, 0.0f, static_cast<float>(mips.size() - 1));
			const uint32_t lower = static_cast<uint32_t>(level);
			const float fraction = level - static_cast<float>(lower);
			const Math::Vector3 color = SampleFace(mips[lower], face, s, t);
			return fraction == 0.0f ? color : Math::Lerp(color, SampleFace(mips[lower + 1], face, s, t), fraction);
		}

		// Calls work(face, y) for each row of each face of a cube of size, in parallel; work must not throw.
		template <typename TWork>
		void ForEachRow(uint32_t size, const TWork& work)
		{
			std::vector<uint32_t> rows(size_t{ c_cubeFaces } * size);
			std::iota(rows.begin(), rows.end(), 0u);
			std::for_each(std::execution::par, rows.begin(), rows.end(), [&](uint32_t row) { work(row / size, row % size); });
		}

		Math::Vector3 TexelDirection(uint32_t face, uint32_t x, uint32_t y, uint32_t size)
		{
			return CubeDirection(face, (x + c_texelCenter) / size, (y + c_texelCenter) / size);
		}

		// The solid angle of the part of a face from (0, 0) to (x, y), in coordinates from -1 to 1 on a face at the distance 1.
		float AreaElement(float x, float y)
		{
			return std::atan2(x * y, std::sqrt(x * x + y * y + 1.0f));
		}

		float TexelSolidAngle(uint32_t x, uint32_t y, uint32_t size)
		{
			const float scale = 2.0f / static_cast<float>(size);
			const float x0 = x * scale - 1.0f;
			const float y0 = y * scale - 1.0f;
			const float x1 = x0 + scale;
			const float y1 = y0 + scale;
			return AreaElement(x0, y0) - AreaElement(x0, y1) - AreaElement(x1, y0) + AreaElement(x1, y1);
		}

		// The direction through the center of a pixel of a panorama, as EquirectangularToCube maps directions to it.
		Math::Vector3 PanoramaDirection(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
		{
			const float azimuth = ((x + c_texelCenter) / width - 0.5f) * 2.0f * c_pi;
			const float polar = (y + c_texelCenter) / height * c_pi;
			return { std::sin(polar) * std::sin(azimuth), std::cos(polar), -std::sin(polar) * std::cos(azimuth) };
		}

		void AppendHalves(std::vector<uint16_t>& halves, const CubeImage& cube, uint32_t face)
		{
			const uint16_t one = ToHalf(1.0f);
			const size_t texels = size_t{ cube.size } * cube.size;
			const float* const values = cube.texels.data() + face * texels * c_channels;
			for (size_t i = 0; i < texels; i++)
			{
				for (size_t channel = 0; channel < c_channels; channel++)
				{
					halves.push_back(ToHalf(std::fmin(values[i * c_channels + channel], c_maxHalf)));
				}
				halves.push_back(one);
			}
		}
	}

	Math::Vector3 CubeDirection(uint32_t face, float s, float t)
	{
		const float a = 2.0f * s - 1.0f;
		const float b = 2.0f * t - 1.0f;
		Math::Vector3 direction;
		switch (face)
		{
		case PositiveX: direction = { 1.0f, -b, -a }; break;
		case NegativeX: direction = { -1.0f, -b, a }; break;
		case PositiveY: direction = { a, 1.0f, b }; break;
		case NegativeY: direction = { a, -1.0f, -b }; break;
		case PositiveZ: direction = { a, -b, 1.0f }; break;
		case NegativeZ: direction = { -a, -b, -1.0f }; break;
		default: throw std::invalid_argument(std::format("A cube has no face {}.", face));
		}
		return Math::Normalize(direction);
	}

	void CubePoint(const Math::Vector3& direction, uint32_t& face, float& s, float& t)
	{
		const float x = std::fabs(direction.x);
		const float y = std::fabs(direction.y);
		const float z = std::fabs(direction.z);
		float sc = 0.0f;
		float tc = 0.0f;
		float major = 0.0f;
		if (x >= y && x >= z)
		{
			major = x;
			face = direction.x >= 0.0f ? PositiveX : NegativeX;
			sc = direction.x >= 0.0f ? -direction.z : direction.z;
			tc = -direction.y;
		}
		else if (y >= z)
		{
			major = y;
			face = direction.y >= 0.0f ? PositiveY : NegativeY;
			sc = direction.x;
			tc = direction.y >= 0.0f ? direction.z : -direction.z;
		}
		else
		{
			major = z;
			face = direction.z >= 0.0f ? PositiveZ : NegativeZ;
			sc = direction.z >= 0.0f ? direction.x : -direction.x;
			tc = -direction.y;
		}
		s = 0.5f * (sc / major + 1.0f);
		t = 0.5f * (tc / major + 1.0f);
	}

	// shortcut: one bilinear sample per texel, which covers about one pixel of the panorama at a size of a quarter of its width;
	// average several samples per texel for a panorama much wider than 4 x size.
	CubeImage EquirectangularToCube(const HdrImage& image, uint32_t size)
	{
		CubeImage cube = EmptyCube(size);
		ForEachRow(size, [&](uint32_t face, uint32_t y)
		{
			for (uint32_t x = 0; x < size; x++)
			{
				const Math::Vector3 direction = TexelDirection(face, x, y, size);
				const float u = 0.5f + std::atan2(direction.x, -direction.z) / (2.0f * c_pi);
				const float v = std::acos(std::clamp(direction.y, -1.0f, 1.0f)) / c_pi;
				// Rows clamp at the poles, and columns wrap around.
				const float column = u * static_cast<float>(image.width) - c_texelCenter;
				const float lower = std::floor(column);
				const float wx = column - lower;
				const int64_t width = image.width;
				const size_t x0 = static_cast<size_t>((static_cast<int64_t>(lower) % width + width) % width);
				const size_t x1 = (x0 + 1) % image.width;
				uint32_t y0, y1;
				float wy;
				Neighbors(v, image.height, y0, y1, wy);
				const auto pixel = [&](size_t px, uint32_t py)
				{
					const float* const p = image.pixels.data() + (size_t{ py } * image.width + px) * c_channels;
					return Math::Vector3{ p[0], p[1], p[2] };
				};
				const Math::Vector3 top = Math::Lerp(pixel(x0, y0), pixel(x1, y0), wx);
				const Math::Vector3 bottom = Math::Lerp(pixel(x0, y1), pixel(x1, y1), wx);
				Store(cube, face, x, y, Math::Lerp(top, bottom, wy));
			}
		});
		return cube;
	}

	std::vector<CubeImage> CreateMips(CubeImage cube)
	{
		if (!std::has_single_bit(cube.size))
		{
			throw std::invalid_argument(std::format("A cube of {} texels along a face is not a power of two to make mips of.", cube.size));
		}
		std::vector<CubeImage> mips;
		mips.push_back(std::move(cube));
		while (mips.back().size > 1)
		{
			const CubeImage& source = mips.back();
			CubeImage mip = EmptyCube(source.size / 2);
			for (uint32_t face = 0; face < c_cubeFaces; face++)
			{
				for (uint32_t y = 0; y < mip.size; y++)
				{
					for (uint32_t x = 0; x < mip.size; x++)
					{
						const Math::Vector3 sum = Texel(source, face, 2 * x, 2 * y) + Texel(source, face, 2 * x + 1, 2 * y) +
							Texel(source, face, 2 * x, 2 * y + 1) + Texel(source, face, 2 * x + 1, 2 * y + 1);
						Store(mip, face, x, y, sum * 0.25f);
					}
				}
			}
			mips.push_back(std::move(mip));
		}
		return mips;
	}

	std::vector<CubeImage> PrefilterSpecular(const std::vector<CubeImage>& mips, uint32_t mipCount, uint32_t sampleCount)
	{
		if (mipCount == 0 || mipCount > mips.size() || sampleCount == 0)
		{
			throw std::invalid_argument(std::format("{} mips from a chain of {}, with {} samples, cannot be filtered.", mipCount, mips.size(),
				sampleCount));
		}
		const uint32_t size = mips[0].size;
		const float texelSolidAngle = 4.0f * c_pi / (c_cubeFaces * static_cast<float>(size) * static_cast<float>(size));
		std::vector<CubeImage> specular = { mips[0] };
		for (uint32_t mip = 1; mip < mipCount; mip++)
		{
			const float alphaSquared = AlphaSquared(static_cast<float>(mip) / static_cast<float>(mipCount - 1));

			// The light directions around N = V = +z, the weight N·L of each, and the level of detail that it reads.
			struct Sample
			{
				Math::Vector3 direction;
				float weight;
				float lod;
			};
			std::vector<Sample> samples;
			for (uint32_t i = 0; i < sampleCount; i++)
			{
				float u = 0.0f;
				float v = 0.0f;
				Hammersley(i, sampleCount, u, v);
				const Math::Vector3 h = ImportanceSampleGgx(u, v, alphaSquared);
				const Math::Vector3 light = h * (2.0f * h.z) - Math::Vector3{ 0.0f, 0.0f, 1.0f };
				if (light.z <= 0.0f)
				{
					continue;
				}
				// With N = V the density D (N·H) / (4 V·H) of the light direction is D / 4.
				const float density = DistributionGgx(h.z, alphaSquared) / 4.0f;
				const float sampleSolidAngle = 1.0f / (static_cast<float>(sampleCount) * density);
				samples.push_back({ light, light.z, std::fmax(0.5f * std::log2(sampleSolidAngle / texelSolidAngle), 0.0f) });
			}

			CubeImage filtered = EmptyCube(size >> mip);
			ForEachRow(filtered.size, [&](uint32_t face, uint32_t y)
			{
				for (uint32_t x = 0; x < filtered.size; x++)
				{
					const Math::Vector3 normal = TexelDirection(face, x, y, filtered.size);
					const Math::Vector3 up = std::fabs(normal.z) < c_maxUpCosine ? Math::Vector3{ 0.0f, 0.0f, 1.0f } : Math::Vector3{ 1.0f, 0.0f, 0.0f };
					const Math::Vector3 tangent = Math::Normalize(Math::Cross(up, normal));
					const Math::Vector3 bitangent = Math::Cross(normal, tangent);
					Math::Vector3 sum = { 0.0f, 0.0f, 0.0f };
					float weight = 0.0f;
					for (const Sample& sample : samples)
					{
						const Math::Vector3 direction = tangent * sample.direction.x + bitangent * sample.direction.y + normal * sample.direction.z;
						sum = sum + SampleCube(mips, direction, sample.lod) * sample.weight;
						weight += sample.weight;
					}
					// The first Hammersley point gives H = N, so weight is at least 1.
					Store(filtered, face, x, y, sum / weight);
				}
			});
			specular.push_back(std::move(filtered));
		}
		return specular;
	}

	CubeImage ComputeIrradiance(const CubeImage& cube)
	{
		const uint32_t size = cube.size;
		std::vector<Math::Vector3> directions;
		std::vector<float> solidAngles;
		for (uint32_t face = 0; face < c_cubeFaces; face++)
		{
			for (uint32_t y = 0; y < size; y++)
			{
				for (uint32_t x = 0; x < size; x++)
				{
					directions.push_back(TexelDirection(face, x, y, size));
					solidAngles.push_back(TexelSolidAngle(x, y, size));
				}
			}
		}

		CubeImage irradiance = EmptyCube(size);
		ForEachRow(size, [&](uint32_t face, uint32_t y)
		{
			for (uint32_t x = 0; x < size; x++)
			{
				const Math::Vector3 normal = TexelDirection(face, x, y, size);
				Math::Vector3 sum = { 0.0f, 0.0f, 0.0f };
				float weight = 0.0f;
				for (size_t i = 0; i < directions.size(); i++)
				{
					const float cosine = Math::Dot(normal, directions[i]);
					if (cosine > 0.0f)
					{
						const float* const texel = cube.texels.data() + i * c_channels;
						const float w = cosine * solidAngles[i];
						sum = sum + Math::Vector3{ texel[0], texel[1], texel[2] } * w;
						weight += w;
					}
				}
				// The texel of the normal itself has the cosine near 1, so weight is above 0.
				Store(irradiance, face, x, y, sum / weight);
			}
		});
		return irradiance;
	}

	Sun RemoveSun(HdrImage& image)
	{
		const uint32_t width = image.width;
		const uint32_t height = image.height;
		const auto color = [&](size_t index) { const float* const p = image.pixels.data() + index * c_channels; return Math::Vector3{ p[0], p[1], p[2] }; };
		// A pixel of row y spans 2π / width in azimuth by π / height in polar angle, a solid angle of their product times the sine of
		// the polar angle of its center.
		const auto solidAngle = [&](uint32_t y) { return 2.0f * c_pi / width * c_pi / height * std::sin((y + c_texelCenter) / height * c_pi); };

		// Doubles, as a float sum of half a million small terms loses digits.
		double luminanceSum = 0.0;
		double solidAngleSum = 0.0;
		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				luminanceSum += double{ Math::Dot(color(size_t{ y } * width + x), c_luminanceWeights) } * solidAngle(y);
				solidAngleSum += solidAngle(y);
			}
		}
		const float threshold = static_cast<float>(c_sunLuminanceRatio * luminanceSum / solidAngleSum);

		enum class Kind : uint8_t { Sky, Sun, Around };
		std::vector<Kind> kinds(size_t{ width } * height, Kind::Sky);
		std::vector<size_t> sunPixels;
		for (size_t i = 0; i < kinds.size(); i++)
		{
			if (Math::Dot(color(i), c_luminanceWeights) > threshold)
			{
				kinds[i] = Kind::Sun;
				sunPixels.push_back(i);
			}
		}
		if (sunPixels.empty())
		{
			return { 0, {}, {} };
		}

		// Rows stop at the poles, and columns wrap around. Some pixel is at most the mean, so some neighbor is not part of the sun.
		Math::Vector3 fill = { 0.0f, 0.0f, 0.0f };
		uint32_t aroundCount = 0;
		for (const size_t i : sunPixels)
		{
			const int64_t x = static_cast<int64_t>(i % width);
			const int64_t y = static_cast<int64_t>(i / width);
			for (int64_t ny = std::max<int64_t>(y - 1, 0); ny <= std::min<int64_t>(y + 1, height - 1); ny++)
			{
				for (int64_t dx = -1; dx <= 1; dx++)
				{
					const size_t neighbor = static_cast<size_t>(ny) * width + static_cast<size_t>((x + dx + width) % width);
					if (kinds[neighbor] == Kind::Sky)
					{
						kinds[neighbor] = Kind::Around;
						fill = fill + color(neighbor);
						aroundCount++;
					}
				}
			}
		}
		fill = fill / static_cast<float>(aroundCount);

		Sun sun = { static_cast<uint32_t>(sunPixels.size()), { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };
		Math::Vector3 weightedDirection = { 0.0f, 0.0f, 0.0f };
		for (const size_t i : sunPixels)
		{
			const uint32_t x = static_cast<uint32_t>(i % width);
			const uint32_t y = static_cast<uint32_t>(i / width);
			const Math::Vector3 removed = (color(i) - fill) * solidAngle(y);
			sun.irradiance = sun.irradiance + removed;
			weightedDirection = weightedDirection + PanoramaDirection(x, y, width, height) * Math::Dot(removed, c_luminanceWeights);
			float* const p = image.pixels.data() + i * c_channels;
			p[0] = fill.x;
			p[1] = fill.y;
			p[2] = fill.z;
		}
		// Each pixel gives up light of positive luminance, as it is brighter than each pixel around it. Only light from opposite sides
		// cancels out to no direction, which no pixel is near, so the check below throws for it.
		const float length = Math::Length(weightedDirection);
		sun.direction = length > 0.0f ? weightedDirection / length : Math::Vector3{ 0.0f, 0.0f, 0.0f };

		const float minCosine = std::cos(c_maxSunRadiusDegrees * c_pi / 180.0f);
		for (const size_t i : sunPixels)
		{
			const float cosine = Math::Dot(PanoramaDirection(static_cast<uint32_t>(i % width), static_cast<uint32_t>(i / width), width, height), sun.direction);
			if (cosine < minCosine)
			{
				throw std::runtime_error(std::format("The panorama has light above {} times its mean luminance {:.1f} degrees from the "
					"direction of its sun, farther than the {} degrees of one sun.", c_sunLuminanceRatio,
					std::acos(std::clamp(cosine, -1.0f, 1.0f)) * 180.0f / c_pi, c_maxSunRadiusDegrees));
			}
		}
		return sun;
	}

	EnvironmentData FilterEnvironment(const HdrImage& image, uint32_t specularSize, uint32_t specularMipCount, uint32_t irradianceSize,
		uint32_t sampleCount, Sun& sun)
	{
		if (!std::has_single_bit(specularSize) || !std::has_single_bit(irradianceSize) || irradianceSize > specularSize)
		{
			throw std::invalid_argument(std::format("The cube sizes {} and {} are not powers of two with the second up to the first.", specularSize,
				irradianceSize));
		}
		if (uint64_t{ image.width } != 2 * uint64_t{ image.height })
		{
			throw std::runtime_error(std::format("The panorama is {} x {} pixels instead of twice as wide as high, as an equirectangular "
				"panorama is.", image.width, image.height));
		}
		HdrImage withoutSun = image;
		sun = RemoveSun(withoutSun);
		const std::vector<CubeImage> mips = CreateMips(EquirectangularToCube(withoutSun, specularSize));
		std::vector<CubeImage> specular = PrefilterSpecular(mips, specularMipCount, sampleCount);
		// shortcut: reflections of a roughness below 1 / (specularMipCount - 1) read mip 0 and count the sun twice, with its directional
		// light; store the background as a cube of its own when a material that smooth needs it.
		specular[0] = EquirectangularToCube(image, specularSize);
		const CubeImage irradiance = ComputeIrradiance(mips[std::countr_zero(specularSize / irradianceSize)]);

		EnvironmentData environment = { specularSize, specularMipCount, irradianceSize, {}, {} };
		for (uint32_t face = 0; face < c_cubeFaces; face++)
		{
			for (const CubeImage& mip : specular)
			{
				AppendHalves(environment.specular, mip, face);
			}
			AppendHalves(environment.irradiance, irradiance, face);
		}
		return environment;
	}
}
