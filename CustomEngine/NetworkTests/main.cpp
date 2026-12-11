// Tests the null network module in a world: the world finds it as a Network::NetworkModule, updates with it for frames and
// destroys it with itself. Prints every failed check and returns 1 if there is one.

#include "..\Plugins\Network\NetworkModule.h"
#include "..\Scene\World.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <source_location>
#include <string>
#include <utility>

namespace
{
	constexpr float c_step = 1.0f / 60.0f;
	constexpr int c_frames = 3;

	int g_checks = 0;
	int g_failures = 0;

	void Check(bool condition, const std::string& expectation, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!condition)
		{
			g_failures++;
			std::printf("FAILED line %u: %s\n", location.line(), expectation.c_str());
		}
	}

	void TestNullNetwork()
	{
		std::unique_ptr<Network::NetworkModule> module = Network::CreateNullNetworkModule();
		Check(module != nullptr, "CreateNullNetworkModule makes a module");
		if (module == nullptr)
		{
			return;
		}
		const Network::NetworkModule* const created = module.get();

		// The world destroys the module at the end of the block.
		Scene::World world;
		world.AddModule(std::move(module));
		Check(&world.GetModule<Network::NetworkModule>() == created, "the world finds it as a NetworkModule");
		for (int frame = 0; frame < c_frames; frame++)
		{
			world.Update(c_step);
		}
		Check(&world.GetModule<Network::NetworkModule>() == created, "it stays in the world through frames");
	}
}

int main()
{
	// A failed assert writes to the console and does not open a window.
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

	try
	{
		TestNullNetwork();
		std::printf("%d checks, %d failed\n", g_checks, g_failures);
		return g_failures == 0 ? 0 : 1;
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}
}
