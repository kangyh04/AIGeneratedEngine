#pragma once

#include "..\..\Scene\Module.h"

#include <memory>

namespace Network
{
	// The network of a world, as its components see it: World::GetModule<Network::NetworkModule>(). It has no operations.
	class NetworkModule : public Scene::Module
	{
	protected:
		NetworkModule() = default;
	};

	// Connects to nothing and does nothing at any point of a frame.
	std::unique_ptr<NetworkModule> CreateNullNetworkModule();
}
