#pragma once

#include "..\Renderer\DrawConstants.hlsli"

static const uint c_cellsPerRow = 32;
static const uint c_noCounter = 0xFFFFFFFF;

// Matches KeptCellsConstants in main.cpp.
struct KeptCellsConstants
{
	uint4 keep;		// Of each row, a bit for each cell of it that draws.
	uint rows;
	uint counter;	// A RWStructuredBuffer<uint> whose first element counts the cells that draw, or c_noCounter.
};

DRAW_CONSTANTS(KeptCellsConstants, g_constants);

// What a task shader group passes to the mesh shader groups that it launches: one for each cell of its row that draws.
struct KeptCellsPayload
{
	uint row;
	uint cells[c_cellsPerRow];
};
