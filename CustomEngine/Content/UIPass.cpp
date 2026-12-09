#include "pch.h"
#include "UIPass.h"

#include "..\Common\Win32Helper.h"
#include "..\Scene\AssetPath.h"
#include "..\Sprites\SpriteOrder.h"

namespace CustomEngine
{
	namespace
	{
		// Matches the c_ui* kinds in UI.hlsli.
		enum class UIKind : uint32_t
		{
			Glyphs,
			Solid,
			Image,
		};

		// Matches UIDrawConstants in UI.hlsli.
		struct UIDrawConstants
		{
			uint32_t quads;
			uint32_t firstQuad;
			uint32_t texture;
			uint32_t textureSampler;
			Math::Vector4 color;
			Math::Vector2 toClip;
			float edgeValue;
			float valuePerTexel;
			Math::Vector2 atlasSize;
			UIKind kind;
		};
		static_assert(sizeof(UIDrawConstants) <= RHI::c_maxDrawConstantsSize);
		static_assert(Fonts::c_maxAtlasSize <= RHI::c_maxTextureSize, "Every atlas that a font file can have fits in a texture.");
		static_assert(UIPass::c_maxQuadsPerFrame <= RHI::c_maxMeshGroupCount, "One draw can have the quads of a frame.");

		// A solid button reads no texture.
		constexpr Math::Vector4 c_noUvRect = { 0.0f, 0.0f, 0.0f, 0.0f };

		// Calls `add` for each component of the type on the game object.
		template <typename TComponent, typename TFunction>
		void ForEachComponent(const Scene::GameObject& gameObject, TFunction add)
		{
			for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
			{
				if (const TComponent* const typed = dynamic_cast<const TComponent*>(component.get()))
				{
					add(*typed);
				}
			}
		}
	}

	UIPass::UIPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, std::filesystem::path assetRoot,
		SpritePass& sprites) :
		m_device(device),
		m_assetRoot(std::move(assetRoot)),
		m_sprites(sprites),
		m_quadBuffer(device.CreatePerFrameBuffer(sizeof(UIQuad), c_maxQuadsPerFrame, "UI quads")),
		m_quads(c_maxQuadsPerFrame)
	{
		const std::vector<std::byte> meshShader = ReadData(L"UIMeshShader.cso");
		const std::vector<std::byte> pixelShader = ReadData(L"UIPixelShader.cso");
		m_pipeline = device.CreateGraphicsPipeline({
			.MeshShader = meshShader,
			.PixelShader = pixelShader,
			.RenderTargetFormat = renderTargetFormat,
			.DepthFormat = depthFormat,
			.Blend = RHI::BlendMode::PremultipliedAlpha,
			.Depth = RHI::DepthMode::Off,
			.Cull = RHI::CullMode::None }, "UI pipeline");
	}

	// shortcut: every frame walks all game objects, lays out every text again and draws each element with its own DispatchMesh;
	// keep the layout of texts that did not change when UIs have many of them.
	void UIPass::Draw(RHI::CommandList& commandList, const Scene::World& world, uint32_t windowWidth, uint32_t windowHeight)
	{
		m_elements.clear();
		uint32_t sequence = 0;
		for (const std::unique_ptr<Scene::Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
			{
				if (!gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				ForEachComponent<UI::Button>(*gameObject, [&](const UI::Button& button)
				{
					const UI::CheckedButton checked = UI::CheckButton(button, windowWidth, windowHeight);
					m_elements.push_back({ &button, nullptr, checked.rect, checked.order, sequence++, {}, 0, 0 });
				});
				ForEachComponent<UI::Text>(*gameObject, [&](const UI::Text& text)
				{
					if (!text.font.empty())
					{
						UI::CheckedText checked = UI::CheckText(text, windowWidth, windowHeight);
						m_elements.push_back({ nullptr, &text, checked.rect, checked.order, sequence++, std::move(checked.codepoints), 0, 0 });
					}
				});
			}
		}
		if (m_elements.empty())
		{
			return;
		}
		Sprites::SortByOrder(std::span(m_elements));

		// The quads of each element follow those of the elements before it.
		uint32_t quadCount = 0;
		const auto reserve = [&](size_t count)
		{
			if (count > c_maxQuadsPerFrame - quadCount)
			{
				throw std::runtime_error(std::format("The UI of the frame has more than the {} quads that UIPass draws in a frame.",
					c_maxQuadsPerFrame));
			}
		};
		for (ElementDraw& draw : m_elements)
		{
			draw.firstQuad = quadCount;
			const Math::Vector4 rect = { draw.rect.x, draw.rect.y, draw.rect.width, draw.rect.height };
			if (draw.button != nullptr)
			{
				Math::Vector4 uvRect = c_noUvRect;
				if (!draw.button->sheet.empty())
				{
					const auto [sheet, frame] = GetFrame(*draw.button);
					const float imageWidth = static_cast<float>(sheet->image->width);
					const float imageHeight = static_cast<float>(sheet->image->height);
					uvRect = { static_cast<float>(frame->x) / imageWidth, static_cast<float>(frame->y) / imageHeight,
						static_cast<float>(frame->width) / imageWidth, static_cast<float>(frame->height) / imageHeight };
				}
				reserve(1);
				m_quads[quadCount++] = { rect, uvRect };
			}
			else
			{
				const LoadedFont& loaded = GetFont(draw.text->font);
				m_layout.clear();
				UI::LayoutText(loaded.font, draw.codepoints, draw.text->size, draw.rect, draw.text->alignment, draw.text->wrap, m_layout);
				reserve(m_layout.size());
				const float atlasWidth = static_cast<float>(loaded.font.atlasWidth);
				const float atlasHeight = static_cast<float>(loaded.font.atlasHeight);
				for (const UI::GlyphQuad& quad : m_layout)
				{
					m_quads[quadCount++] = {
						{ quad.rect.x, quad.rect.y, quad.rect.width, quad.rect.height },
						{ quad.glyph->x / atlasWidth, quad.glyph->y / atlasHeight, quad.glyph->width / atlasWidth, quad.glyph->height / atlasHeight } };
				}
			}
			draw.quadCount = quadCount - draw.firstQuad;
		}
		const uint32_t quads = m_quadBuffer->Write(std::as_bytes(std::span(m_quads)));
		const Math::Vector2 toClip = { 2.0f / static_cast<float>(windowWidth), 2.0f / static_cast<float>(windowHeight) };

		commandList.BeginEvent("Draw UI");
		commandList.SetPipeline(*m_pipeline);
		for (const ElementDraw& draw : m_elements)
		{
			if (draw.quadCount == 0)
			{
				continue;
			}
			UIDrawConstants constants = { .quads = quads, .firstQuad = draw.firstQuad, .toClip = toClip };
			if (draw.button == nullptr)
			{
				const LoadedFont& loaded = GetFont(draw.text->font);
				constants.texture = loaded.atlas->GetBindlessIndex();
				constants.textureSampler = RHI::c_linearClampSampler;
				constants.color = draw.text->color;
				constants.edgeValue = loaded.font.edgeValue;
				constants.valuePerTexel = loaded.font.valuePerTexel;
				constants.atlasSize = { static_cast<float>(loaded.font.atlasWidth), static_cast<float>(loaded.font.atlasHeight) };
				constants.kind = UIKind::Glyphs;
			}
			else if (draw.button->sheet.empty())
			{
				constants.color = draw.button->GetColor();
				constants.kind = UIKind::Solid;
			}
			else
			{
				const SpritePass::LoadedSheet& sheet = *GetFrame(*draw.button).first;
				constants.texture = sheet.image->texture->GetBindlessIndex();
				constants.textureSampler =
					sheet.sheet.GetFilter() == Sprites::SpriteFilter::Point ? RHI::c_pointClampSampler : RHI::c_linearClampSampler;
				constants.color = draw.button->GetColor();
				constants.kind = UIKind::Image;
			}
			commandList.SetDrawConstants(std::as_bytes(std::span(&constants, 1)));
			commandList.DispatchMesh(draw.quadCount);
		}
		commandList.EndEvent();
	}

	const UIPass::LoadedFont& UIPass::GetFont(const std::string& path)
	{
		if (const auto found = m_fonts.find(path); found != m_fonts.end())
		{
			return found->second;
		}
		Fonts::FontData font = Fonts::LoadFontFile(Scene::AssetFilePath(m_assetRoot, path));
		std::unique_ptr<RHI::SampledTexture> atlas = m_device.CreateTexture(font.atlasWidth, font.atlasHeight, RHI::Format::R8Unorm,
			std::as_bytes(std::span(font.atlas)), path.c_str());
		std::vector<uint8_t>().swap(font.atlas);	// The texture has a copy, and layout needs only the glyphs.
		return m_fonts.emplace(path, LoadedFont{ std::move(font), std::move(atlas) }).first->second;
	}

	std::pair<const SpritePass::LoadedSheet*, const Sprites::SpriteFrame*> UIPass::GetFrame(const UI::Button& button)
	{
		const SpritePass::LoadedSheet& sheet = m_sprites.GetSheet(button.sheet);
		const Sprites::SpriteFrame* const frame = sheet.sheet.FindFrame(button.frame);
		if (frame == nullptr)
		{
			throw std::runtime_error(std::format("The Button of the game object \"{}\": the sprite sheet {} has no frame \"{}\".",
				button.GetGameObject().name, button.sheet, button.frame));
		}
		return { &sheet, frame };
	}
}
