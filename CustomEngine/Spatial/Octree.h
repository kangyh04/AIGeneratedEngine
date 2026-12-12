#pragma once

#include "Bounds.h"

#include "..\Math\Matrix4x4.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace Spatial
{
	// A frustum as the planes that bound it. A plane (x, y, z, w) has the points p with x p.x + y p.y + z p.z + w >= 0 on its inner
	// side, so its normal points into the frustum.
	constexpr size_t c_frustumPlaneCount = 6;
	using Frustum = std::array<Math::Vector4, c_frustumPlaneCount>;

	// True if the box, moved from where it is by the direction times any length from 0 to the distance, overlaps or touches the
	// target somewhere; a box of no size is a point, which this way follows a ray. The distance is 0 or more and can be infinite.
	bool OverlapAlong(const Bounds& box, const Math::Vector3& direction, float distance, const Bounds& target);

	// False if the box lies wholly on the outer side of one of the planes, true otherwise, which includes some boxes outside the
	// frustum near its edges and corners.
	bool OverlapFrustum(const Bounds& bounds, const Frustum& frustum);

	// The frustum of the points that a view-projection matrix, for row vectors as the matrices of Math, takes into its clip space:
	// x and y from -w to w and depth from 0 to w, as Math::PerspectiveFovRH and Math::OrthographicOffCenterRH make it.
	Frustum ToFrustum(const Math::Matrix4x4& viewProjection);

	// A loose octree (Ulrich, "Loose Octrees", Game Programming Gems, 2000) of items, each an id of the caller and an axis-aligned
	// box. It finds the items whose boxes overlap or touch a box (Overlap), a moving box or a ray (OverlapAlong) or a frustum
	// (OverlapFrustum), and the pairs of items whose boxes overlap or touch each other.
	// - Cubes of c_rootSize meters tile space on a grid. Each that holds items is the root of a tree of up to c_maxDepth levels below
	//   it, whose cubes halve their edge with each level. A node holds items whose boxes lie in its loose cube, its cube grown to
	//   twice its edge around the same center. An item goes to the smallest cube whose edge its largest side fits and that holds the
	//   center of its box, and keeps its node while it moves as long as its box stays in that loose cube and its size asks for the
	//   same level. So space needs no size beforehand, and far items make roots of their own.
	// - Items whose box is not finite, has a side longer than c_rootSize or lies beyond c_maxRootIndex roots from the origin are kept
	//   in a list outside the trees, which every query walks.
	// - A tree has at most c_maxDepth + 1 levels, and there are at most c_maxDepth + 1 nodes for each item.
	// - Each query replaces the ids that it is given with those of the items that it finds, ascending, so that the order depends only
	//   on the items.
	class Octree
	{
	public:
		static constexpr double c_rootSize = 1024.0;	// Meters, a power of 2.
		static constexpr int c_maxDepth = 12;			// The smallest cubes have edges of c_rootSize / 2^c_maxDepth, 0.25 m.
		// About 2.2e12 m: the cubes of every level have integer coordinates that a double holds exactly.
		static constexpr int64_t c_maxRootIndex = int64_t{ 1 } << 31;

		// Returns the handle of the item, for Move and Remove. A removed item leaves its handle to a later one.
		int32_t Add(uint32_t id, const Bounds& bounds);
		void Move(int32_t handle, const Bounds& bounds);
		void Remove(int32_t handle);

		void FindOverlapping(const Bounds& bounds, std::vector<uint32_t>& ids) const;
		void FindAlong(const Bounds& box, const Math::Vector3& direction, float distance, std::vector<uint32_t>& ids) const;
		void FindInFrustum(const Frustum& frustum, std::vector<uint32_t>& ids) const;

		// Replaces the pairs with the ids of each two items whose boxes overlap or touch, once each, the smaller id first, ascending.
		void FindPairs(std::vector<std::pair<uint32_t, uint32_t>>& pairs) const;

		size_t GetNodeCount() const { return m_nodeCount; }

	private:
		static constexpr int32_t c_none = -1;
		static constexpr int32_t c_outside = -2;	// The node of an item in the list outside the trees, and the level of its place.
		static constexpr int c_octants = 8;
		// A walk down a tree keeps the children of each node on the way that it has not visited yet.
		static constexpr int c_maxStack = (c_octants - 1) * c_maxDepth + 1;

		// The coordinates of a cube at its level: its lowest corner over its edge.
		using Cell = std::array<int64_t, 3>;

		struct Item
		{
			Bounds bounds;
			uint32_t id;
			int32_t node;		// c_outside, or c_none for a removed item.
			int32_t previous;	// In the list of its node or of the items outside.
			int32_t next;		// Of a removed item, the next removed one.
		};

		struct Node
		{
			Cell cell;
			int32_t level;		// 0 for a root.
			int32_t parent;		// c_none for a root; of a free node, the next free one.
			std::array<int32_t, c_octants> children;
			int32_t childCount;
			int32_t firstItem;
		};

		// Where an item goes: a level and a cube, or c_outside.
		struct Place
		{
			int32_t level;
			Cell cell;
		};

		static Place FindPlace(const Bounds& bounds);
		int32_t FindOrMakeNode(const Place& place);
		int32_t MakeNode(const Cell& cell, int32_t level, int32_t parent);
		void Link(int32_t handle, int32_t node);
		void Unlink(int32_t handle);

		// Calls found with each item whose box meets, skipping the trees below loose cubes that do not.
		template <typename TMeets, typename TFound>
		void Visit(const TMeets& meets, const TFound& found) const;

		std::vector<Item> m_items;
		int32_t m_freeItem = c_none;
		std::vector<Node> m_nodes;
		int32_t m_freeNode = c_none;
		size_t m_nodeCount = 0;
		std::map<Cell, int32_t> m_roots;
		int32_t m_firstOutside = c_none;
	};
}
