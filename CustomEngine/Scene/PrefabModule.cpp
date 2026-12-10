#include "PrefabModule.h"

#include "LevelFile.h"
#include "World.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace Scene
{
	namespace
	{
		class PrefabFiles final : public PrefabModule
		{
		public:
			explicit PrefabFiles(std::filesystem::path assetRoot) : m_assetRoot(std::move(assetRoot)) {}

			GameObject& Instantiate(Level& level, std::string_view prefab, Transform* parent) override
			{
				assert(std::ranges::any_of(level.GetWorld().GetModules(), [this](const std::unique_ptr<Module>& module) { return module.get() == this; }) &&
					"the level is not one of the world of the prefab module");
				return LevelFile::Instantiate(level, m_assetRoot, prefab, parent);
			}

		private:
			std::filesystem::path m_assetRoot;
		};
	}

	std::unique_ptr<PrefabModule> CreatePrefabModule(std::filesystem::path assetRoot)
	{
		return std::make_unique<PrefabFiles>(std::move(assetRoot));
	}
}
