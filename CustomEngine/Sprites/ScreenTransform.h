#pragma once

#include "SpriteSheet.h"

#include "..\Math\Matrix4x4.h"

#include <cstdint>

namespace Sprites
{
	// From a corner of the frame, (0, 0) at the top left to (1, 1) at the bottom right, to clip space: the pivot at the position
	// in pixels of a window of this client size from its top left corner, and each pixel of the frame `scale` pixels of the
	// window. Clip space does not depend on the render target, which the window shows stretched.
	inline Math::Matrix4x4 QuadToScreen(const SpriteFrame& frame, const Math::Vector2& position, float scale, uint32_t windowWidth,
		uint32_t windowHeight)
	{
		const float toClipX = 2.0f / static_cast<float>(windowWidth);
		const float toClipY = 2.0f / static_cast<float>(windowHeight);
		const float sizeX = static_cast<float>(frame.width) * scale * toClipX;
		const float sizeY = static_cast<float>(frame.height) * scale * toClipY;
		return { {
			{ sizeX, 0.0f, 0.0f, 0.0f },
			{ 0.0f, -sizeY, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 1.0f, 0.0f },
			{ position.x * toClipX - 1.0f - frame.pivot.x * sizeX, 1.0f - position.y * toClipY + frame.pivot.y * sizeY, 0.0f, 1.0f } } };
	}
}
