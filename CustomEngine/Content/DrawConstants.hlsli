#pragma once

// Declares the values that CommandList::SetDrawConstants sets: root constants in Direct3D 12, push constants in Vulkan.
#ifdef __spirv__
#define DRAW_CONSTANTS(Type, Name) [[vk::push_constant]] Type Name
#else
#define DRAW_CONSTANTS(Type, Name) ConstantBuffer<Type> Name : register(b0)
#endif
