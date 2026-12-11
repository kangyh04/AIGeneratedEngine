#pragma once

#include "SpritePass.h"

#include "Fonts\FontFile.h"
#include "RHI\Device.h"
#include "Scene\World.h"
#include "UI\Button.h"
#include "UI\Text.h"
#include "UI\TextLayout.h"

#include <map>

namespace CustomEngine
{
	// Draws the UI::Button and UI::Text components of the active game objects of a world over everything, each button and each
	// glyph with one mesh shader group. Loads each font once, on the first draw that needs it, so a new device needs a new pass;
	// the sheets of the buttons come from the SpritePass. Throws std::runtime_error for a font or a sheet that cannot be loaded, a
	// frame that the sheet of a button lacks, what UI::CheckButton and UI::CheckText reject, and more quads in a frame than
	// c_maxQuadsPerFrame.
	class UIPass
	{
	public:
		// Buttons and glyphs that one frame can draw.
		static constexpr uint32_t c_maxQuadsPerFrame = 8192;

		// The device and the sprite pass must outlive the pass. Fonts are named by asset paths below the root.
		UIPass(RHI::Device& device, RHI::Format renderTargetFormat, RHI::Format depthFormat, std::filesystem::path assetRoot,
			SpritePass& sprites);

		// After the screen sprites, without depth, at pixels of a window of this client size, whatever the size of the render
		// target: the buttons and the texts by the order of their ScreenRect, of equal orders by the order of their game objects,
		// and on a game object the buttons before the texts.
		void Draw(RHI::CommandList& commandList, const Scene::World& world, uint32_t windowWidth, uint32_t windowHeight);

	private:
		struct LoadedFont
		{
			Fonts::FontData font;
			std::unique_ptr<RHI::SampledTexture> atlas;
		};

		// Matches UIQuad in UI.hlsli.
		struct UIQuad
		{
			Math::Vector4 rect;
			Math::Vector4 uvRect;
		};

		// A button or a text.
		struct ElementDraw
		{
			const UI::Button* button;	// One of the two is set.
			const UI::Text* text;
			UI::Rect rect;
			int32_t order;
			uint32_t sequence;
			std::u32string codepoints;	// Of the text.
			uint32_t firstQuad;	// In m_quads.
			uint32_t quadCount;
		};

		const LoadedFont& GetFont(const std::string& path);
		// The sheet of the button and its frame.
		std::pair<const SpritePass::LoadedSheet*, const Sprites::SpriteFrame*> GetFrame(const UI::Button& button);

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		SpritePass& m_sprites;
		std::unique_ptr<RHI::GraphicsPipeline> m_pipeline;
		std::unique_ptr<RHI::PerFrameBuffer> m_quadBuffer;

		// By asset path.
		std::map<std::string, LoadedFont, std::less<>> m_fonts;

		// Of the frame being drawn, kept so that their memory is reused.
		std::vector<ElementDraw> m_elements;
		std::vector<UI::GlyphQuad> m_layout;
		std::vector<UIQuad> m_quads;
	};
}
