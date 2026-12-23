#include "pch.h"
#include "SpritePass.h"

#include "GraphicsModule.h"

#include "..\Common\Win32Helper.h"
#include "..\Scene\AssetPath.h"
#include "..\Sprites\ScreenTransform.h"
#include "..\Sprites\Sprite.h"
#include "..\Sprites\SpriteOrder.h"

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

		// Matches WorldSpriteDrawConstants in WorldSprite.hlsli.
		struct WorldSpriteDrawConstants
		{
			Math::Vector4 light;
			InstanceDraw instances;
			uint32_t frameConstants;
			uint32_t sprites;
			uint32_t towardLight;
		};
		static_assert(sizeof(WorldSpriteDrawConstants) <= RHI::c_maxDrawConstantsSize);

		// The quad of a sprite has its two triangles in one group.
		constexpr uint32_t c_groupsPerSprite = 1;
		constexpr std::array<uint32_t, 1> c_instanceGroupCounts = { c_groupsPerSprite };

		// World sprites are seen at an angle, unless they are billboards, and screen sprites never are.
		constexpr uint32_t c_worldSampler = RHI::AnisotropicSampler(RHI::TextureWrap::Clamp, RHI::TextureWrap::Clamp);
		constexpr uint32_t c_screenSampler = RHI::c_linearClampSampler;

		// Only opaque sprites, which cut out, read the cutoff.
		constexpr float c_unusedCutoff = 0.0f;

		// Calls `draw` with each enabled component of the type and its game object, for the active game objects of the world in order.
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
						if (const TComponent* const typed = dynamic_cast<const TComponent*>(component.get()); typed != nullptr && typed->enabled)
						{
							draw(*typed, *gameObject);
						}
					}
				}
			}
		}

		// The frame around its pivot in units, y up: its top left corner and its size, the height below 0, so that a corner of the
		// frame, x to the right and y down from 0 to 1, is at xy + corner * zw.
		Math::Vector4 LocalQuad(const Sprites::SpriteFrame& frame, float pixelsPerUnit)
		{
			const float width = static_cast<float>(frame.width) / pixelsPerUnit;
			const float height = static_cast<float>(frame.height) / pixelsPerUnit;
			return { -frame.pivot.x * width, frame.pivot.y * height, width, -height };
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

		// Draws the sprites of the batches that the view shows, with the pipeline set before.
		void DrawBatches(RHI::CommandList& commandList, const InstanceCulling& instances, std::span<const InstanceCulling::Batch> batches,
			uint32_t view, WorldSpriteDrawConstants constants)
		{
			for (const InstanceCulling::Batch& batch : batches)
			{
				constants.instances = instances.GetInstanceDraw(batch, view);
				commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
				instances.Draw(commandList, batch, view, 0);
			}
		}
	}

	SpritePass::SpritePass(RHI::Device& device, RHI::Format sceneFormat, RHI::Format renderTargetFormat, RHI::Format depthFormat,
		uint32_t sampleCount, RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot) :
		m_device(device),
		m_assetRoot(std::move(assetRoot))
	{
		const std::vector<std::byte> worldMeshShader = ReadData(L"WorldSpriteMeshShader.cso");
		const std::vector<std::byte> cutoutPixelShader = ReadData(L"SpriteCutoutPixelShader.cso");
		m_opaquePipeline = CreatePipeline(device, worldMeshShader, cutoutPixelShader, sceneFormat, depthFormat, RHI::BlendMode::None,
			RHI::DepthMode::TestAndWrite, sampleCount, "Opaque sprite pipeline");
		m_translucentPipeline = CreatePipeline(device, worldMeshShader, ReadData(L"WorldSpritePixelShader.cso"), sceneFormat, depthFormat,
			RHI::BlendMode::PremultipliedAlpha, RHI::DepthMode::TestOnly, sampleCount, "Translucent sprite pipeline");
		m_screenPipeline = CreatePipeline(device, ReadData(L"SpriteMeshShader.cso"), ReadData(L"SpritePixelShader.cso"), renderTargetFormat, {},
			RHI::BlendMode::PremultipliedAlpha, RHI::DepthMode::Off, 1, "Screen sprite pipeline");
		// No culling, as for the other sprites: a sprite that is not a billboard may show the light its back.
		const std::vector<std::byte> shadowPixelShader = ReadData(L"SpriteShadowPixelShader.cso");
		m_shadowPipeline = device.CreateGraphicsPipeline({
			.MeshShader = worldMeshShader,
			.PixelShader = shadowPixelShader,
			.DepthFormat = shadowFormat,
			.Blend = RHI::BlendMode::None,
			.Depth = RHI::DepthMode::TestAndWrite,
			.Cull = RHI::CullMode::None,
			.Bias = shadowBias }, "Sprite shadow pipeline");
	}

	void SpritePass::AddInstances(InstanceCulling& instances, std::span<Scene::GameObject* const> gameObjects,
		std::span<const Spatial::Bounds> bounds, const Math::Matrix4x4& view)
	{
		m_worldSprites.clear();
		m_instances.clear();
		m_translucent.clear();
		for (uint32_t index = 0; index < gameObjects.size(); index++)
		{
			Scene::GameObject& gameObject = *gameObjects[index];
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				const auto* const sprite = dynamic_cast<const Sprites::SpriteRenderer*>(component.get());
				if (sprite == nullptr || !sprite->enabled || sprite->sheet.empty())
				{
					continue;
				}
				if (!(sprite->pixelsPerUnit > 0.0f && sprite->pixelsPerUnit <= FLT_MAX))
				{
					throw std::runtime_error(std::format("The SpriteRenderer of the game object \"{}\" has the pixelsPerUnit {}, which is not "
						"finite and more than 0.", gameObject.name, sprite->pixelsPerUnit));
				}
				const LoadedSheet& sheet = GetSheet(sprite->sheet);
				const Sprites::SpriteFrame& frame = FindFrame(*sprite, sheet);
				const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
				const Spatial::Bounds& box = bounds[index];
				const Instance instance = { Math::Transpose(world), box.min, static_cast<uint32_t>(m_worldSprites.size()), box.max };
				m_worldSprites.push_back({
					.quad = LocalQuad(frame, sprite->pixelsPerUnit),
					.uvRect = sheet.GetUvRect(frame),
					.color = sprite->color,
					.texture = sheet.image->texture->GetBindlessIndex(),
					.textureSampler = sheet.sheet.GetFilter() == Sprites::SpriteFilter::Point ? RHI::c_pointClampSampler : c_worldSampler,
					.alphaCutoff = sprite->alphaCutoff,
					.cutout = sprite->translucent ? 0u : 1u,
					.slice = sheet.GetSlice(frame),
					.billboard = sprite->billboard ? 1u : 0u,
				});
				if (sprite->translucent)
				{
					// The camera looks along -z of view space.
					m_translucent.push_back({ instance, -Math::TransformPoint(Row(world, 3), view).z, static_cast<uint32_t>(m_translucent.size()) });
				}
				else
				{
					m_instances.push_back(instance);
				}
			}
		}
		m_opaqueBatches = instances.Add(m_instances, c_instanceGroupCounts);
		Sprites::SortFarToNear(std::span(m_translucent));
		m_instances.clear();
		std::ranges::transform(m_translucent, std::back_inserter(m_instances), &TranslucentSprite::instance);
		m_translucentBatches = instances.Add(m_instances, c_instanceGroupCounts);
		if (!m_worldSprites.empty())
		{
			m_worldSpritesIndex = m_worldSpriteBuffer.Write(m_device, m_worldSprites);
		}
	}

	void SpritePass::DrawWorld(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view)
	{
		const WorldSpriteDrawConstants constants = { .frameConstants = frameConstants, .sprites = m_worldSpritesIndex, .towardLight = 0 };
		commandList.BeginEvent("Draw world sprites");
		commandList.SetPipeline(*m_opaquePipeline);
		DrawBatches(commandList, instances, m_opaqueBatches, view, constants);
		commandList.SetPipeline(*m_translucentPipeline);
		DrawBatches(commandList, instances, m_translucentBatches, view, constants);
		commandList.EndEvent();
	}

	void SpritePass::DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view,
		const Math::Vector4& light)
	{
		commandList.SetPipeline(*m_shadowPipeline);
		DrawBatches(commandList, instances, m_opaqueBatches, view,
			{ .light = light, .frameConstants = frameConstants, .sprites = m_worldSpritesIndex, .towardLight = 1 });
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
