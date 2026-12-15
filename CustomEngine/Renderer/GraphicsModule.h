#pragma once

#include "..\Scene\Module.h"
#include "..\Sprites\Png.h"

#include <cstdint>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace CustomEngine
{
	class WorldPass;

	// A texture made while the game runs (GraphicsModule::AddTexture) is a sprite sheet of this one frame, which covers the image,
	// with its pivot at the top left corner.
	constexpr char c_textureFrame[] = "image";
	// The name of such a texture starts with this, which no asset path does (Scene::AssetFilePath rejects ':').
	constexpr std::string_view c_texturePrefix = "texture:";

	// Throws std::invalid_argument for a texture name without c_texturePrefix.
	inline void CheckTextureName(std::string_view name)
	{
		if (!name.starts_with(c_texturePrefix))
		{
			throw std::invalid_argument(std::format("The texture name \"{}\" does not start with \"{}\".", name, c_texturePrefix));
		}
	}

	// The game objects that draw in the world, the active ones with a Scene::MeshRenderer, a Scene::SkinnedMeshRenderer with a
	// mesh or a Sprites::SpriteRenderer with a sheet, and how many of them the camera pass of the last frame drew: those whose
	// bounds (Spatial::SpatialModule) may meet the view of the camera. Of the meshlets of the meshes of the MeshRenderer components,
	// those that the camera pass drew in a frame a few before the last, which the GPU counts, and all of them in the last frame.
	struct DrawStats
	{
		uint32_t drawnGameObjects;
		uint32_t gameObjects;
		uint32_t drawnMeshlets;
		uint32_t meshlets;
	};

	// The graphics module of a world, as its components see it: World::GetModule<CustomEngine::GraphicsModule>().
	class GraphicsModule : public Scene::Module
	{
	public:
		// All 0 before the first frame that a camera draws and under a module that draws nothing.
		virtual DrawStats GetDrawStats() const = 0;

		// The passes of the plugins (WorldRenderer.h), in order, until the next frame: none under a module that draws nothing.
		// Modules find what they need of them with dynamic_cast.
		virtual std::span<const std::unique_ptr<WorldPass>> GetWorldPasses() const = 0;

		// Makes the image, R8G8B8A8 sRGB with premultiplied alpha (Sprites::PngAlpha::Premultiplied), a sprite sheet named `name`
		// for the sprites of the world, whose frame is c_textureFrame, until RemoveTexture, which frees it once the GPU no longer
		// uses it. A sprite that draws with a name that no texture has throws as one with a sheet that cannot be loaded. Throws
		// std::invalid_argument for a name without c_texturePrefix, one that a texture has (AddTexture) or no texture has
		// (RemoveTexture), and an image that the device rejects (RHI::Device::CreateTexture). A module that draws nothing keeps
		// only the names.
		virtual void AddTexture(const std::string& name, Sprites::Image image) = 0;
		virtual void RemoveTexture(const std::string& name) = 0;

		// Whether the frames from the next one on skip the meshlets of static meshes that the camera or a shadow map does not show,
		// which draws the same picture (CustomEngine::MeshPass::BeginViews). On at first.
		void SetMeshletCulling(bool on) { m_meshletCulling = on; }
		bool GetMeshletCulling() const { return m_meshletCulling; }

	protected:
		bool m_meshletCulling = true;
	};
}
