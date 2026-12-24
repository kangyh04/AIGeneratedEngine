#pragma once

#include "ImageTexture.h"
#include "InstanceCulling.h"

#include "Math\Matrix4x4.h"
#include "RHI\Device.h"
#include "Scene\World.h"
#include "Spatial\Bounds.h"
#include "Sprites\Png.h"
#include "Sprites\SpriteSheet.h"

#include <array>
#include <map>
#include <span>
#include <vector>

namespace Sprites
{
	class Sprite;
	class SpriteRenderer;
	class ScreenSprite;
}

namespace CustomEngine
{
	// Draws the Sprites::SpriteRenderer components of game objects as instances of InstanceCulling and the Sprites::ScreenSprite
	// components of the active game objects of a world, each with one mesh shader group. Loads each sheet and each image once, on the
	// first GetSheet, which WorldRenderer calls for the sheets of each new level, AddInstances or draw that needs it, so a new device
	// needs a new pass. Throws std::runtime_error for a sheet or an image that cannot be loaded, a texture file made
	// with another sheet, a frame that the sheet lacks, and a pixelsPerUnit that is not finite and more than 0.
	class SpritePass
	{
	public:
		// The device must outlive the pass. The scene format, the depth format and the sample count are those of the targets of
		// DrawWorld, the render target format that of DrawScreen, the shadow format and bias those of the shadow maps that
		// DrawShadows draws into.
		SpritePass(RHI::Device& device, RHI::Format sceneFormat, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
			RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Once per frame, before InstanceCulling::Cull: adds the world sprites of the game objects, the active ones of the world in
		// order (Spatial::SpatialModule::GetGameObjects), with the bounds of their game objects, to the instances: the opaque ones in
		// that order, then the translucent ones from far to near in the view matrix of the camera, ties in that order.
		void AddInstances(InstanceCulling& instances, std::span<Scene::GameObject* const> gameObjects, std::span<const Spatial::Bounds> bounds,
			const Math::Matrix4x4& view);

		// Between BeginRendering and EndRendering of a slice of a shadow map: only the depth of the opaque world sprites that the view
		// of the instances shows, cut out as DrawWorld cuts them out, through the view and projection of the frame constants (the
		// bindless index of a StructuredBuffer<FrameConstants>). Billboards turn toward the light, a direction toward it with w 0 or
		// its position with w 1 (Sprites\Billboard.h).
		void DrawShadows(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view,
			const Math::Vector4& light);

		// After the opaque meshes, the world sprites that the view of the instances shows: the opaque ones, which test and write
		// depth, then the translucent ones from far to near, which only test it. The opaque ones cut out each sample of a pixel on its
		// own, so that the edges inside an image are as smooth as those of its quad. Billboards face the camera, whose rotation the view
		// matrix of the frame constants has.
		void DrawWorld(RHI::CommandList& commandList, uint32_t frameConstants, const InstanceCulling& instances, uint32_t view);

		// The screen sprites by order, into a render target of one sample without a depth buffer, at pixels of a window of this client
		// size, whatever the size of the render target.
		void DrawScreen(RHI::CommandList& commandList, const Scene::World& world, uint32_t windowWidth, uint32_t windowHeight);

		struct LoadedSheet
		{
			Sprites::SpriteSheet sheet;
			const ImageTexture* image;

			// The top left corner and the size of a frame of the sheet in texture coordinates of its slice.
			Math::Vector4 GetUvRect(const Sprites::SpriteFrame& frame) const;
			uint32_t GetSlice(const Sprites::SpriteFrame& frame) const { return image->frameInSlice ? frame.index : 0; }
		};

		// The sheet at the asset path with its image, loaded on the first call and kept with the pass, which UIPass draws buttons
		// from too, or the texture of that name (AddTexture).
		const LoadedSheet& GetSheet(const std::string& path);

		// The image, R8G8B8A8 sRGB with premultiplied alpha, as the sheet `name` of one frame CustomEngine::c_textureFrame over all
		// of it, until RemoveTexture, which destroys the texture, so that the device frees it once the GPU is done with it. The name
		// is one that no asset path can be (GraphicsModule.h). Throws std::invalid_argument for a name that a texture has or no
		// texture has, and as CreateImageTexture.
		void AddTexture(const std::string& name, const Sprites::Image& image);
		void RemoveTexture(const std::string& name);

	private:
		// Matches WorldSprite in WorldSprite.hlsli: what a world sprite of the frame draws, which its instance names.
		struct WorldSprite
		{
			Math::Vector4 quad;	// The frame around its pivot in units, y up: its top left corner and its size, the height below 0.
			Math::Vector4 uvRect;
			Math::Vector4 color;
			uint32_t texture;
			uint32_t textureSampler;
			float alphaCutoff;
			uint32_t cutout;
			uint32_t slice;
			uint32_t billboard;
			std::array<uint32_t, 2> padding;
		};

		struct TranslucentSprite
		{
			Instance instance;
			float viewDepth;
			uint32_t sequence;
		};

		struct ScreenDraw
		{
			const Sprites::ScreenSprite* sprite;
			int32_t order;
			uint32_t sequence;
		};

		// Sets the draw constants and draws. `quadToClip` takes a corner of the frame, x to the right and y down from 0 to 1, and
		// linearSampler samples a sheet with the linear filter.
		void Draw(RHI::CommandList& commandList, const Sprites::Sprite& sprite, const Math::Matrix4x4& quadToClip,
			const LoadedSheet& sheet, const Sprites::SpriteFrame& frame, uint32_t linearSampler, float alphaCutoff, bool cutout);

		const Sprites::SpriteFrame& FindFrame(const Sprites::Sprite& sprite, const LoadedSheet& sheet) const;

		RHI::Device& m_device;
		std::filesystem::path m_assetRoot;
		std::unique_ptr<RHI::GraphicsPipeline> m_opaquePipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_translucentPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_screenPipeline;
		std::unique_ptr<RHI::GraphicsPipeline> m_shadowPipeline;	// The opaque world sprites into a shadow map.

		// By asset path.
		std::map<std::string, ImageTexture, std::less<>> m_images;
		std::map<std::string, LoadedSheet, std::less<>> m_sheets;

		// Apart from those of the assets, so that removing one leaves no sheet with its image.
		struct AddedTexture
		{
			ImageTexture image;
			LoadedSheet sheet;	// Of the image above, which a map node keeps in place.
		};
		std::map<std::string, AddedTexture, std::less<>> m_textures;	// By name.

		GrowingFrameBuffer<WorldSprite> m_worldSpriteBuffer{ "World sprites" };
		uint32_t m_worldSpritesIndex = 0;	// The bindless index of m_worldSprites.
		std::vector<InstanceCulling::Batch> m_opaqueBatches;
		std::vector<InstanceCulling::Batch> m_translucentBatches;

		// Of the frame being drawn, kept so that their memory is reused.
		std::vector<WorldSprite> m_worldSprites;
		std::vector<Instance> m_instances;	// Of one call of InstanceCulling::Add.
		std::vector<TranslucentSprite> m_translucent;
		std::vector<ScreenDraw> m_screen;
	};
}
