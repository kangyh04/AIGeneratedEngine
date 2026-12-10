#include "NetworkModule.h"

namespace Network
{
	namespace
	{
		class NullNetwork final : public NetworkModule
		{
		};
	}

	std::unique_ptr<NetworkModule> CreateNullNetworkModule()
	{
		return std::make_unique<NullNetwork>();
	}
}
