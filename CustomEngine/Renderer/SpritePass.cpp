#include "pch.h"
#include "SpritePass.h"

#include "GraphicsModule.h"

#include "..\Common\Win32Helper.h"
#include "..\Scene\AssetPath.h"
#include "..\Sprites\Billboard.h"
#include "..\Sprites\ScreenTransform.h"
#include "..\Sprites\Sprite.h"
#include "..\Sprites\SpriteOrder.h"
#include "VisibleDraws.h"

namespace CustomEngine
{
	namespace
	{
		// Matches SpriteDrawConstants in Sprite.hlsli.
		struct SpriteDrawConstants
		{
			Math::Matrix4x4 transform;	// Transposed, because shaders read matrices column by column.
			Math::Vector4 uvRect;
			Math::Vector4 color;
			uint32_t texture;
			uint32_t textureSampler;
			float alphaCutoff;
			uint32_t cutout;
			uint32_t slice;
		};
		static_assert(sizeof(SpriteDrawConstants) <= RHI::c_maxDrawConstantsSize);

		// The quad of a sprite has its two triangles in one group.
		constexpr uint32_t c_groupsPerSprite = 1;

		// World sprites are seen at an angle, unless they are billboards, and screen sprites never are.
		constexpr uint32_t c_worldSampler = RHI::AnisotropicSampler(RHI::TextureWrap::Clamp, RHI::TextureWrap::Clamp);
		constexpr uint32_t c_screenSampler = RHI::c_linearClampSampler;

		// Only opaque sprites, which cut out, read the cutoff.
		constexpr float c_unusedCutoff = 0.0f;

		// Calls `draw` with each component of the type and its game object, for the active game objects of the world in order.
		template <typename TComponent, typename TFunction>
		void ForEachActive(const Scene::World& world, TFunction draw)
		{
			for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
			{
				for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
				{
					if (!gameObject->IsActiveInHierarchy())
					{
						continue;
					}
					for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
					{
						if (const TComponent* const typed = dynamic_cast<const TComponent*>(component.get()))
						{
							draw(*typed, *gameObject);
						}
					}
				}
			}
		}

		// From a corner of the frame to units around its pivot, y up.
		Math::Matrix4x4 QuadToLocal(const Sprites::SpriteFrame& frame, float pixelsPerUnit)
		{
			const float width = static_cast<float>(frame.width) / pixelsPerUnit;
			const float height = static_cast<float>(frame.height) / pixelsPerUnit;
			return { {
				{ width, 0.0f, 0.0f, 0.0f },
				{ 0.0f, -height, 0.0f, 0.0f },
				{ 0.0f, 0.0f, 1.0f, 0.0f },
				{ -frame.pivot.x * width, frame.pivot.y * height, 0.0f, 1.0f } } };
		}

		Math::Vector3 Row(const Math::Matrix4x4& matrix, int row)
		{
			return { matrix.m[row][0], matrix.m[row][1], matrix.m[row][2] };
		}

		std::unique_ptr<RHI::GraphicsPipeline> CreatePipeline(RHI::Device& device, std::span<const std::byte> meshShader,
			std::span<const std::byte> pixelShader, RHI::Format renderTargetFormat, std::optional<RHI::Format> depthFormat, RHI::BlendMode blend,
			RHI::DepthMode depth, uint32_t sampleCount, const char* name)
		{
			return device.CreateGraphicsPipeline({
				.MeshShader = meshShader,
				.PixelShader = pixelShader,
				.RenderTargetFormat = renderTargetFormat,
				.DepthFormat = depthFormat,
				.Blend = blend,
				.Depth = depth,
				.Cull = RHI::CullMode::None,
				.SampleCount = sampleCount }, name);
		}
	}

	SpritePass::SpritePass(RHI::Device& device, RHI::Format sceneFormat, RHI::Format renderTargetFormat, RHI::Format depthFormat,
		uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot) :
		m_device(device),
		m_assetRoot(std::move(assetRoot))
	{
		const std::vector<std::byte> meshShader = ReadData(L"SpriteMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"SpritePixelShader.cso");
		const std::vector<std::byte> cutoutPixelShader = ReadData(L"SpriteCutoutPixelShader.cso");
		m_opaquePipeline = CreatePipeline(device, meshShader, cutoutPixelShader, sceneFormat, depthFormat, RHI::BlendMode::None,
			RHI::DepthMode::TestAndWrite, sampleCount, "Opaque sprite pipeline");
		m_translucentPipeline = CreatePipeline(device, meshShader, pixelShader, sceneFormat, depthFormat,
			RHI::BlendMode::PremultipliedAlpha, RHI::DepthMode::TestOnly, sampleCount, "Translucent sprite pipeline");
		m_screenPipeline = CreatePipeline(device, meshShader, pixelShader, renderTargetFormat, {}, RHI::BlendMode::PremultipliedAlpha,
			RHI::DepthMode::Off, 1, "Screen sprite pipeline");
		// No culling, as for the other sprites: a sprite that is not a billboard may show the light its back.
		const std::vector<std::byte> shadowPixelShader = ReadData(L"SpriteShadowPixelShader.cso");
		m_shadowPipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.PixelShader = shadowPixelShader,
			.DepthFormat = shadowFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::None,
			.Bias = shadowBias }, "Sprite shadow pipeline");
	}

	void SpritePass::Prepare(std::span<Scene::GameObject* const> gameObjects)
	{
		m_worldSprites.clear();
		for (uint32_t index = 0; index < gameObjects.size(); index++)
		{
			Scene::GameObject& gameObject = *gameObjects[index];
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				const auto* const sprite = dynamic_cast<const Sprites::SpriteRenderer*>(component.get());
				if (sprite == nullptr || sprite->sheet.empty())
				{
					continue;
				}
				if (!(sprite->pixelsPerUnit > 0.0f && sprite->pixelsPerUnit <= FLT_MAX))
				{
					throw std::runtime_error(std::format("The SpriteRenderer of the game object \"{}\" has the pixelsPerUnit {}, which is not "
						"finite and more than 0.", gameObject.name, sprite->pixelsPerUnit));
				}
				m_worldSprites.push_back({ index, sprite, gameObject.transform.GetWorldMatrix() });
			}
		}
	}

	// shortcut: draws each sprite with its own DispatchMesh and draw constants; draw the sprites of a frame from an instance buffer
	// with one dispatch when scenes have many sprites in view.
	void SpritePass::DrawWorld(RHI::CommandList& commandList, std::span<const uint32_t> visible, const Math::Matrix4x4& view,
		const Math::Matrix4x4& viewProjection, const Math::Quaternion& cameraRotation)
	{
		m_opaque.clear();
		m_translucent.clear();
		uint32_t sequence = 0;
		ForEachVisible(std::span<const WorldSprite>(m_worldSprites), visible, [&](const WorldSprite& worldSprite)
		{
			const Sprites::SpriteRenderer& sprite = *worldSprite.sprite;
			Math::Matrix4x4 matrix = worldSprite.world;
			const Math::Vector3 position = Row(matrix, 3);
			if (sprite.billboard)
			{
				matrix = Sprites::Billboard(matrix, Math::ToMatrix(cameraRotation));
			}
			// The camera looks along -z of view space.
			const WorldDraw draw = { &sprite, matrix, -Math::TransformPoint(position, view).z, sequence++ };
			(sprite.translucent ? m_translucent : m_opaque).push_back(draw);
		});
		Sprites::SortFarToNear(std::span(m_translucent));

		commandList.BeginEvent("Draw world sprites");
		const auto drawAll = [&](const std::vector<WorldDraw>& draws, bool cutout)
		{
			for (const WorldDraw& draw : draws)
			{
				const LoadedSheet& sheet = GetSheet(draw.sprite->sheet);
				const Sprites::SpriteFrame& frame = FindFrame(*draw.sprite, sheet);
				Draw(commandList, *draw.sprite, QuadToLocal(frame, draw.sprite->pixelsPerUnit) * draw.world * viewProjection, sheet, frame,
					c_worldSampler, draw.sprite->alphaCutoff, cutout);
			}
		};
		commandList.SetPipeline(*m_opaquePipeline);
		drawAll(m_opaque, true);
		commandList.SetPipeline(*m_translucentPipeline);
		drawAll(m_translucent, false);
		commandList.EndEvent();
	}

	void SpritePass::DrawShadows(RHI::CommandList& commandList, std::span<const uint32_t> visible, const Math::Vector4& light,
		const Math::Matrix4x4& viewProjection)
	{
		commandList.SetPipeline(*m_shadowPipeline);
		ForEachVisible(std::span<const WorldSprite>(m_worldSprites), visible, [&](const WorldSprite& worldSprite)
		{
			const Sprites::SpriteRenderer& sprite = *worldSprite.sprite;
			if (sprite.translucent)
			{
				return;
			}
			Math::Matrix4x4 matrix = worldSprite.world;
			if (sprite.billboard)
			{
				matrix = Sprites::Billboard(matrix, Sprites::ShadowBillboardRotation(Row(matrix, 3), light));
			}
			const LoadedSheet& sheet = GetSheet(sprite.sheet);
			const Sprites::SpriteFrame& frame = FindFrame(sprite, sheet);
			Draw(commandList, sprite, QuadToLocal(frame, sprite.pixelsPerUnit) * matrix * viewProjection, sheet, frame, c_worldSampler,
				sprite.alphaCutoff, true);
		});
	}

	void SpritePass::DrawScreen(RHI::CommandList& commandList, const Scene::World& world, uint32_t windowWidth, uint32_t windowHeight)
	{
		m_screen.clear();
		uint32_t sequence = 0;
		ForEachActive<Sprites::ScreenSprite>(world, [&](const Sprites::ScreenSprite& sprite, const Scene::GameObject&)
		{
			if (!sprite.sheet.empty())
			{
				m_screen.push_back({ &sprite, sprite.order, sequence++ });
			}
		});
		Sprites::SortByOrder(std::span(m_screen));

		commandList.BeginEvent("Draw screen sprites");
		commandList.SetPipeline(*m_screenPipeline);
		for (const ScreenDraw& draw : m_screen)
		{
			const LoadedSheet& sheet = GetSheet(draw.sprite->sheet);
			const Sprites::SpriteFrame& frame = FindFrame(*draw.sprite, sheet);
			const Math::Matrix4x4 transform =
				Sprites::QuadToScreen(frame, draw.sprite->position, draw.sprite->scale, windowWidth, windowHeight);
			Draw(commandList, *draw.sprite, transform, sheet, frame, c_screenSampler, c_unusedCutoff, false);
		}
		commandList.EndEvent();
	}

	void SpritePass::AddTexture(const std::string& name, const Sprites::Image& image)
	{
		if (m_textures.contains(name))
		{
			throw std::invalid_argument(std::format("A texture named \"{}\" was added before.", name));
		}
		AddedTexture& added = m_textures.emplace(name, AddedTexture{ CreateImageTexture(m_device, image, name.c_str()),
			{ Sprites::SpriteSheet::WholeImage(name, image.width, image.height, c_textureFrame), nullptr } }).first->second;
		added.sheet.image = &added.image;
	}

	void SpritePass::RemoveTexture(const std::string& name)
	{
		if (m_textures.erase(name) == 0)
		{
			throw std::invalid_argument(std::format("No texture is named \"{}\".", name));
		}
	}

	const SpritePass::LoadedSheet& SpritePass::GetSheet(const std::string& path)
	{
		if (const auto found = m_textures.find(path); found != m_textures.end())
		{
			return found->second.sheet;
		}
		if (const auto found = m_sheets.find(path); found != m_sheets.end())
		{
			return found->second;
		}
		Sprites::SpriteSheet sheet = Sprites::SpriteSheet::LoadFile(Scene::AssetFilePath(m_assetRoot, path));
		auto image = m_images.find(sheet.GetImage());
		if (image == m_images.end())
		{
			image = m_images.emplace(sheet.GetImage(), LoadImageTexture(m_device, m_assetRoot, sheet.GetImage())).first;
		}
		const ImageTexture& texture = image->second;
		if (!texture.frameInSlice)
		{
			sheet.CheckImageSize(texture.width, texture.height);
		}
		else if (const Sprites::ImageSize slice = sheet.GetSliceSize();
			texture.sliceCount != sheet.GetFrames().size() || texture.width != slice.width || texture.height != slice.height)
		{
			throw std::runtime_error(std::format("The sprite sheet {} has {} frames for slices of {} x {} texels, but the texture {} has {} slices "
				"of {} x {}: it was made with another sheet.", path, sheet.GetFrames().size(), slice.width, slice.height, sheet.GetImage(),
				texture.sliceCount, texture.width, texture.height));
		}
		return m_sheets.emplace(path, LoadedSheet{ std::move(sheet), &image->second }).first->second;
	}

	Math::Vector4 SpritePass::LoadedSheet::GetUvRect(const Sprites::SpriteFrame& frame) const
	{
		const float width = static_cast<float>(image->width);
		const float height = static_cast<float>(image->height);
		const float x = image->frameInSlice ? 0.0f : static_cast<float>(frame.x);
		const float y = image->frameInSlice ? 0.0f : static_cast<float>(frame.y);
		return { x / width, y / height, static_cast<float>(frame.width) / width, static_cast<float>(frame.height) / height };
	}

	const Sprites::SpriteFrame& SpritePass::FindFrame(const Sprites::Sprite& sprite, const LoadedSheet& sheet) const
	{
		const Sprites::SpriteFrame* const frame = sheet.sheet.FindFrame(sprite.frame);
		if (frame == nullptr)
		{
			throw std::runtime_error(std::format("The sprite sheet {} has no frame \"{}\".", sprite.sheet, sprite.frame));
		}
		return *frame;
	}

	void SpritePass::Draw(RHI::CommandList& commandList, const Sprites::Sprite& sprite, const Math::Matrix4x4& quadToClip,
		const LoadedSheet& sheet, const Sprites::SpriteFrame& frame, uint32_t linearSampler, float alphaCutoff, bool cutout)
	{
		const SpriteDrawConstants constants =
		{
			.transform = Math::Transpose(quadToClip),
			.uvRect = sheet.GetUvRect(frame),
			.color = sprite.color,
			.texture = sheet.image->texture->GetBindlessIndex(),
			.textureSampler = sheet.sheet.GetFilter() == Sprites::SpriteFilter::Point ? RHI::c_pointClampSampler : linearSampler,
			.alphaCutoff = alphaCutoff,
			.cutout = cutout ? 1u : 0u,
			.slice = sheet.GetSlice(frame),
		};
		commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
		commandList.DispatchMesh(c_groupsPerSprite);
	}
}
