#include "Octree.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace Spatial
{
	namespace
	{
		// Boxes in doubles, in which the cubes and the loose cubes of the trees are exact and boxes of floats convert exactly. So a loose
		// cube holds the boxes of its items to the bit, and since each test below compares boxes, or computes the same monotonic
		// operations on their corners, a query that meets a box also meets every loose cube around it.
		struct Box
		{
			std::array<double, 3> min;
			std::array<double, 3> max;
		};

		Box ToBox(const Bounds& bounds)
		{
			return { { bounds.min.x, bounds.min.y, bounds.min.z }, { bounds.max.x, bounds.max.y, bounds.max.z } };
		}

		bool Contains(const Box& outer, const Box& inner)
		{
			for (int axis = 0; axis < 3; axis++)
			{
				if (!(outer.min[axis] <= inner.min[axis] && inner.max[axis] <= outer.max[axis]))
				{
					return false;
				}
			}
			return true;
		}

		// As Overlap of the bounds.
		bool Meets(const Box& a, const Box& b)
		{
			for (int axis = 0; axis < 3; axis++)
			{
				if (!(a.min[axis] <= b.max[axis] && b.min[axis] <= a.max[axis]))
				{
					return false;
				}
			}
			return true;
		}

		// A box that moves by the direction times 0 to the distance.
		struct Path
		{
			Box box;
			std::array<double, 3> direction;
			double distance;
		};

		Path ToPath(const Bounds& box, const Math::Vector3& direction, float distance)
		{
			return { ToBox(box), { direction.x, direction.y, direction.z }, distance };
		}

		// Along each axis the box overlaps the target for an interval of lengths, and the box meets the target where the intervals of
		// the three axes and [0, distance] share one: the slabs of the target grown by the box (Ericson, "Real-Time Collision
		// Detection", 5.3.3).
		bool Meets(const Path& path, const Box& target)
		{
			double enter = 0.0;
			double exit = path.distance;
			for (int axis = 0; axis < 3; axis++)
			{
				// The box overlaps the target along the axis while it has moved from `low` to `high` along it.
				const double low = target.min[axis] - path.box.max[axis];
				const double high = target.max[axis] - path.box.min[axis];
				if (!(low <= high))
				{
					return false;	// Also for NaN.
				}
				const double direction = path.direction[axis];
				if (direction == 0.0)
				{
					if (!(low <= 0.0 && 0.0 <= high))
					{
						return false;
					}
					continue;
				}
				const double first = (direction > 0.0 ? low : high) / direction;
				const double last = (direction > 0.0 ? high : low) / direction;
				enter = std::max(enter, first);
				exit = std::min(exit, last);
			}
			return enter <= exit;
		}

		using Planes = std::array<std::array<double, 4>, c_frustumPlaneCount>;

		Planes ToPlanes(const Frustum& frustum)
		{
			Planes planes;
			for (size_t plane = 0; plane < c_frustumPlaneCount; plane++)
			{
				planes[plane] = { frustum[plane].x, frustum[plane].y, frustum[plane].z, frustum[plane].w };
			}
			return planes;
		}

		// The corner of the box furthest along the normal of each plane has to be on its inner side or on it.
		bool Meets(const Planes& planes, const Box& box)
		{
			for (const std::array<double, 4>& plane : planes)
			{
				double distance = plane[3];
				for (int axis = 0; axis < 3; axis++)
				{
					distance += plane[axis] * (plane[axis] >= 0.0 ? box.max[axis] : box.min[axis]);
				}
				if (!(distance >= 0.0))
				{
					return false;	// Also for NaN.
				}
			}
			return true;
		}

		// The edges of the cubes of each level.
		constexpr std::array<double, Octree::c_maxDepth + 1> c_cellSizes = []
			{
				std::array<double, Octree::c_maxDepth + 1> sizes = {};
				for (int level = 0; level <= Octree::c_maxDepth; level++)
				{
					sizes[level] = Octree::c_rootSize / static_cast<double>(int64_t{ 1 } << level);
				}
				return sizes;
			}();

		Box LooseCube(const std::array<int64_t, 3>& cell, int32_t level)
		{
			const double edge = c_cellSizes[level];
			Box box;
			for (int axis = 0; axis < 3; axis++)
			{
				box.min[axis] = (static_cast<double>(cell[axis]) - 0.5) * edge;
				box.max[axis] = (static_cast<double>(cell[axis]) + 1.5) * edge;
			}
			return box;
		}

		// The level of the smallest cubes whose edge the largest side of the box fits, or -1 for a box that is not finite or that no
		// root fits.
		int32_t LevelFor(const Box& box)
		{
			double size = 0.0;
			for (int axis = 0; axis < 3; axis++)
			{
				if (!(std::isfinite(box.min[axis]) && std::isfinite(box.max[axis]) && box.min[axis] <= box.max[axis]))
				{
					return -1;
				}
				size = std::max(size, box.max[axis] - box.min[axis]);
			}
			int32_t level = Octree::c_maxDepth;
			while (level >= 0 && c_cellSizes[level] < size)
			{
				level--;
			}
			return level;
		}

		int Octant(const std::array<int64_t, 3>& cell)
		{
			return static_cast<int>((cell[0] & 1) | (cell[1] & 1) << 1 | (cell[2] & 1) << 2);
		}
	}

	bool OverlapAlong(const Bounds& box, const Math::Vector3& direction, float distance, const Bounds& target)
	{
		return Meets(ToPath(box, direction, distance), ToBox(target));
	}

	bool OverlapFrustum(const Bounds& bounds, const Frustum& frustum)
	{
		return Meets(ToPlanes(frustum), ToBox(bounds));
	}

	// The planes of the clip space, each a sum of columns of the matrix (Gribb and Hartmann, "Fast Extraction of Viewing Frustum
	// Planes from the World-View-Projection Matrix", 2001): w + x, w - x, w + y, w - y, z and w - z.
	Frustum ToFrustum(const Math::Matrix4x4& viewProjection)
	{
		constexpr int c_x = 0;
		constexpr int c_y = 1;
		constexpr int c_z = 2;
		constexpr int c_w = 3;
		const auto column = [&](int index)
		{
			return Math::Vector4{ viewProjection.m[0][index], viewProjection.m[1][index], viewProjection.m[2][index], viewProjection.m[3][index] };
		};
		const Math::Vector4 w = column(c_w);
		const Math::Vector4 x = column(c_x);
		const Math::Vector4 y = column(c_y);
		const Math::Vector4 z = column(c_z);
		return { w + x, w - x, w + y, w - y, z, w - z };
	}

	// shortcut: every query tests the loose cube of every root and every item outside the trees; look up the roots in the range of
	// the query, and give items larger than a root a coarser grid, if worlds spread over many roots or hold many such items.
	template <typename TMeets, typename TFound>
	void Octree::Visit(const TMeets& meets, const TFound& found) const
	{
		for (int32_t item = m_firstOutside; item != c_none; item = m_items[item].next)
		{
			if (meets(ToBox(m_items[item].bounds)))
			{
				found(item);
			}
		}
		std::array<int32_t, c_maxStack> stack;
		for (const auto& [cell, root] : m_roots)
		{
			size_t size = 0;
			stack[size++] = root;
			while (size > 0)
			{
				const Node& node = m_nodes[stack[--size]];
				if (!meets(LooseCube(node.cell, node.level)))
				{
					continue;
				}
				for (int32_t item = node.firstItem; item != c_none; item = m_items[item].next)
				{
					if (meets(ToBox(m_items[item].bounds)))
					{
						found(item);
					}
				}
				for (const int32_t child : node.children)
				{
					if (child != c_none)
					{
						assert(size < stack.size() && "a walk keeps at most seven children of each level");
						stack[size++] = child;
					}
				}
			}
		}
	}

	int32_t Octree::Add(uint32_t id, const Bounds& bounds)
	{
		int32_t handle = m_freeItem;
		if (handle == c_none)
		{
			handle = static_cast<int32_t>(m_items.size());
			m_items.emplace_back();
		}
		else
		{
			m_freeItem = m_items[handle].next;
		}
		m_items[handle].bounds = bounds;
		m_items[handle].id = id;
		const Place place = FindPlace(bounds);
		Link(handle, place.level == c_outside ? c_outside : FindOrMakeNode(place));
		return handle;
	}

	void Octree::Move(int32_t handle, const Bounds& bounds)
	{
		assert(handle >= 0 && handle < static_cast<int32_t>(m_items.size()) && m_items[handle].node != c_none && "the item is not in the tree");
		Item& item = m_items[handle];
		item.bounds = bounds;
		if (item.node != c_outside)
		{
			const Node& node = m_nodes[item.node];
			const Box box = ToBox(bounds);
			if (LevelFor(box) == node.level && Contains(LooseCube(node.cell, node.level), box))
			{
				return;
			}
		}
		const Place place = FindPlace(bounds);
		if (item.node == c_outside && place.level == c_outside)
		{
			return;
		}
		Unlink(handle);
		Link(handle, place.level == c_outside ? c_outside : FindOrMakeNode(place));
	}

	void Octree::Remove(int32_t handle)
	{
		assert(handle >= 0 && handle < static_cast<int32_t>(m_items.size()) && m_items[handle].node != c_none && "the item is not in the tree");
		Unlink(handle);
		m_items[handle].node = c_none;
		m_items[handle].next = m_freeItem;
		m_freeItem = handle;
	}

	void Octree::FindOverlapping(const Bounds& bounds, std::vector<uint32_t>& ids) const
	{
		ids.clear();
		const Box query = ToBox(bounds);
		Visit([&](const Box& box) { return Meets(query, box); }, [&](int32_t item) { ids.push_back(m_items[item].id); });
		std::ranges::sort(ids);
	}

	void Octree::FindAlong(const Bounds& box, const Math::Vector3& direction, float distance, std::vector<uint32_t>& ids) const
	{
		assert(distance >= 0.0f && "the distance cannot be negative or NaN");
		ids.clear();
		const Path path = ToPath(box, direction, distance);
		Visit([&](const Box& target) { return Meets(path, target); }, [&](int32_t item) { ids.push_back(m_items[item].id); });
		std::ranges::sort(ids);
	}

	void Octree::FindInFrustum(const Frustum& frustum, std::vector<uint32_t>& ids) const
	{
		ids.clear();
		const Planes planes = ToPlanes(frustum);
		Visit([&](const Box& box) { return Meets(planes, box); }, [&](int32_t item) { ids.push_back(m_items[item].id); });
		std::ranges::sort(ids);
	}

	// shortcut: each call finds the pairs of every item again, which makes steps of thousands of colliders several times as long as
	// with the tree broad phase; keep the pairs between calls and query only the items that moved, as the tree does, if needed.
	void Octree::FindPairs(std::vector<std::pair<uint32_t, uint32_t>>& pairs) const
	{
		pairs.clear();
		for (int32_t handle = 0; handle < static_cast<int32_t>(m_items.size()); handle++)
		{
			const Item& item = m_items[handle];
			if (item.node == c_none)
			{
				continue;
			}
			const Box box = ToBox(item.bounds);
			Visit([&](const Box& other) { return Meets(box, other); }, [&](int32_t other)
				{
					// Each of the two finds the other, since a query that meets a box meets the loose cubes around it.
					if (other > handle)
					{
						pairs.push_back(std::minmax(item.id, m_items[other].id));
					}
				});
		}
		std::ranges::sort(pairs);
	}

	Octree::Place Octree::FindPlace(const Bounds& bounds)
	{
		const Box box = ToBox(bounds);
		std::array<double, 3> center;
		for (int axis = 0; axis < 3; axis++)
		{
			center[axis] = 0.5 * (box.min[axis] + box.max[axis]);
		}
		// The cube around the center at the level of the size holds the box unless rounding moved the center; a larger cube then does.
		for (int32_t level = LevelFor(box); level >= 0; level--)
		{
			const double maxIndex = static_cast<double>(c_maxRootIndex) * static_cast<double>(int64_t{ 1 } << level);
			Cell cell;
			for (int axis = 0; axis < 3; axis++)
			{
				const double index = std::floor(center[axis] / c_cellSizes[level]);
				if (!(std::abs(index) <= maxIndex))
				{
					return { c_outside, {} };
				}
				cell[axis] = static_cast<int64_t>(index);
			}
			if (Contains(LooseCube(cell, level), box))
			{
				return { level, cell };
			}
		}
		return { c_outside, {} };
	}

	int32_t Octree::FindOrMakeNode(const Place& place)
	{
		Cell rootCell;
		for (int axis = 0; axis < 3; axis++)
		{
			rootCell[axis] = place.cell[axis] >> place.level;	// Rounds toward negative infinity, as the cells of all levels do.
		}
		int32_t node;
		if (const auto found = m_roots.find(rootCell); found != m_roots.end())
		{
			node = found->second;
		}
		else
		{
			node = MakeNode(rootCell, 0, c_none);
			m_roots.emplace(rootCell, node);
		}
		for (int32_t level = 1; level <= place.level; level++)
		{
			Cell cell;
			for (int axis = 0; axis < 3; axis++)
			{
				cell[axis] = place.cell[axis] >> (place.level - level);
			}
			const int octant = Octant(cell);
			int32_t child = m_nodes[node].children[octant];
			if (child == c_none)
			{
				child = MakeNode(cell, level, node);
				m_nodes[node].children[octant] = child;
				m_nodes[node].childCount++;
			}
			node = child;
		}
		return node;
	}

	int32_t Octree::MakeNode(const Cell& cell, int32_t level, int32_t parent)
	{
		int32_t index = m_freeNode;
		if (index == c_none)
		{
			index = static_cast<int32_t>(m_nodes.size());
			m_nodes.emplace_back();
		}
		else
		{
			m_freeNode = m_nodes[index].parent;
		}
		Node& node = m_nodes[index];
		node.cell = cell;
		node.level = level;
		node.parent = parent;
		node.children.fill(c_none);
		node.childCount = 0;
		node.firstItem = c_none;
		m_nodeCount++;
		return index;
	}

	void Octree::Link(int32_t handle, int32_t node)
	{
		int32_t& first = node == c_outside ? m_firstOutside : m_nodes[node].firstItem;
		Item& item = m_items[handle];
		item.node = node;
		item.previous = c_none;
		item.next = first;
		if (first != c_none)
		{
			m_items[first].previous = handle;
		}
		first = handle;
	}

	// Takes the item out of its list, and frees its node and the ancestors of the node that are left without items and children.
	void Octree::Unlink(int32_t handle)
	{
		const Item& item = m_items[handle];
		if (item.previous != c_none)
		{
			m_items[item.previous].next = item.next;
		}
		else if (item.node == c_outside)
		{
			m_firstOutside = item.next;
		}
		else
		{
			m_nodes[item.node].firstItem = item.next;
		}
		if (item.next != c_none)
		{
			m_items[item.next].previous = item.previous;
		}
		if (item.node == c_outside)
		{
			return;
		}
		for (int32_t index = item.node; index != c_none && m_nodes[index].firstItem == c_none && m_nodes[index].childCount == 0;)
		{
			const int32_t parent = m_nodes[index].parent;
			if (parent == c_none)
			{
				m_roots.erase(m_nodes[index].cell);
			}
			else
			{
				m_nodes[parent].children[Octant(m_nodes[index].cell)] = c_none;
				m_nodes[parent].childCount--;
			}
			m_nodes[index].parent = m_freeNode;
			m_freeNode = index;
			m_nodeCount--;
			index = parent;
		}
	}
}
