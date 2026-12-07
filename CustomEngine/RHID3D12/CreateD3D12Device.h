#pragma once

#include "..\RHI\Device.h"

namespace RHI
{
	// Creates a device on the first hardware GPU with feature level 12_0. Throws if there is none or if it lacks a required feature.
	// Debug builds turn on the debug layer and throw if it is not installed.
	std::unique_ptr<Device> CreateD3D12Device();
}
