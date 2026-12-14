#pragma once

#include "ImageTexture.h"

#include "Math\Matrix4x4.h"
#include "Math\Quaternion.h"
#include "RHI\Device.h"
#include "Scene\World.h"
#include "Sprites\Png.h"
#include "Sprites\SpriteSheet.h"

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
	// Draws the Sprites::SpriteRenderer components of game objects and the Sprites::ScreenSprite components of the active game
	// objects of a world, each with one mesh shader group. Loads each sheet and each image once, on the first draw or GetSheet that
	// needs it, so a new device needs a new pass. Throws std::runtime_error for a sheet or an image that cannot be loaded, a texture
	// file made with another sheet, a frame that the sheet lacks, and a pixelsPerUnit that is not finite and more than 0.
	class SpritePass
	{
	public:
		// The device must outlive the pass. The scene format, the depth format and the sample count are those of the targets of
		// DrawWorld, the render target format that of DrawScreen, the shadow format and bias those of the shadow maps that
		// DrawShadows draws into.
		SpritePass(RHI::Device& device, RHI::Format sceneFormat, RHI::Format renderTargetFormat, RHI::Format depthFormat, uint32_t sampleCount,
			RHI::Format shadowFormat, const RHI::DepthBias& shadowBias, std::filesystem::path assetRoot);

		// Finds the world sprites of the game objects, the active ones of the world in order (Spatial::SpatialModule::GetGameObjects).
		// Once per frame, before DrawShadows and DrawWorld, which draw those of the visible game objects: indices into these,
		// ascending.
		void Prepare(std::span<Scene::GameObject* const> gameObjects);

		// Between BeginRendering and EndRendering of a slice of a shadow map: only the depth of the opaque world sprites, cut out as
		// DrawWorld cuts them out, through the view-projection matrix. Billboards turn toward the light, a direction toward it with
		// w 0 or its position with w 1 (Sprites\Billboard.h).
		void DrawShadows(RHI::CommandList& commandList, std::span<const uint32_t> visible, const Math::Vector4& light,
			const Math::Matrix4x4& viewProjection);

		// After the opaque meshes: the opaque world sprites, which test and write depth, then the translucent ones from far to
		// near, which only test it. The opaque ones cut out each sample of a pixel on its own, so that the edges inside an image are as
		// smooth as those of its quad. The camera looks along -z of its rotation in world space.
		void DrawWorld(RHI::CommandList& commandList, std::span<const uint32_t> visible, const Math::Matrix4x4& view,
			const Math::Matrix4x4& viewProjection, const Math::Quaternion& cameraRotation);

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
		// A world sprite of the frame: the index of its game object in Prepare and its world matrix.
		struct WorldSprite
		{
			uint32_t index;
			const Sprites::SpriteRenderer* sprite;
			Math::Matrix4x4 world;
		};

		struct WorldDraw
		{
			const Sprites::SpriteRenderer* sprite;
			Math::Matrix4x4 world;	// Of the quad with the pivot at the origin.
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

		// Of the frame being drawn, kept so that their memory is reused.
		std::vector<WorldSprite> m_worldSprites;
		std::vector<WorldDraw> m_opaque;
		std::vector<WorldDraw> m_translucent;
		std::vector<ScreenDraw> m_screen;
	};
}
