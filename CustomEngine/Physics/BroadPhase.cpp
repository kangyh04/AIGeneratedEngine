#include "BroadPhase.h"

#include "..\Spatial\Octree.h"

#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <utility>

namespace Physics
{
	namespace
	{
		float Element(const Math::Vector3& vector, int axis)
		{
			return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
		}

		// Proxies in a list whose free places are reused.
		struct ProxyList
		{
			struct Proxy
			{
				Spatial::Bounds bounds;
				uint32_t id;
				bool used;
			};

			int32_t Add(uint32_t id, const Spatial::Bounds& bounds)
			{
				int32_t proxy;
				if (free.empty())
				{
					proxy = static_cast<int32_t>(proxies.size());
					proxies.emplace_back();
				}
				else
				{
					proxy = free.back();
					free.pop_back();
				}
				proxies[proxy] = { bounds, id, true };
				return proxy;
			}

			void Move(int32_t proxy, const Spatial::Bounds& bounds)
			{
				assert(proxies[proxy].used && "the proxy is not in use");
				proxies[proxy].bounds = bounds;
			}

			void Remove(int32_t proxy)
			{
				assert(proxies[proxy].used && "the proxy is not in use");
				proxies[proxy].used = false;
				free.push_back(proxy);
			}

			// Replaces the ids with those of the proxies in use whose bounds meet, ascending.
			template <typename TMeets>
			void Find(const TMeets& meets, std::vector<uint32_t>& ids) const
			{
				ids.clear();
				for (const Proxy& proxy : proxies)
				{
					if (proxy.used && meets(proxy.bounds))
					{
						ids.push_back(proxy.id);
					}
				}
				std::ranges::sort(ids);
			}

			std::vector<Proxy> proxies;
			std::vector<int32_t> free;
		};

		class AllPairs final : public BroadPhase
		{
		public:
			int32_t Add(uint32_t id, const Spatial::Bounds& bounds) override
			{
				return m_list.Add(id, bounds);
			}

			void Move(int32_t proxy, const Spatial::Bounds& bounds) override
			{
				m_list.Move(proxy, bounds);
			}

			void Remove(int32_t proxy) override
			{
				m_list.Remove(proxy);
			}

			void FindPairs(std::vector<uint64_t>& keys) override
			{
				keys.clear();
				const std::vector<ProxyList::Proxy>& proxies = m_list.proxies;
				for (size_t i = 0; i < proxies.size(); i++)
				{
					if (!proxies[i].used)
					{
						continue;
					}
					for (size_t j = i + 1; j < proxies.size(); j++)
					{
						if (proxies[j].used && Overlap(proxies[i].bounds, proxies[j].bounds))
						{
							keys.push_back(PairKey(proxies[i].id, proxies[j].id));
						}
					}
				}
			}

			void FindOverlapping(const Spatial::Bounds& bounds, std::vector<uint32_t>& ids) override
			{
				m_list.Find([&](const Spatial::Bounds& other) { return Overlap(bounds, other); }, ids);
			}

			void FindAlong(const Spatial::Bounds& box, const Math::Vector3& direction, float distance, std::vector<uint32_t>& ids) override
			{
				m_list.Find([&](const Spatial::Bounds& other) { return Spatial::OverlapAlong(box, direction, distance, other); }, ids);
			}

		private:
			ProxyList m_list;
		};

		// Sort and sweep along the axis on which the centers of the bounds spread most (Ericson, "Real-Time Collision Detection",
		// 7.5.2). Insertion sort orders the proxies again from the order of the last call, which takes little time when they move
		// little; a change of axis sorts them from scratch.
		class SweepAndPrune final : public BroadPhase
		{
		public:
			int32_t Add(uint32_t id, const Spatial::Bounds& bounds) override
			{
				const int32_t proxy = m_list.Add(id, bounds);
				m_order.push_back(proxy);
				return proxy;
			}

			void Move(int32_t proxy, const Spatial::Bounds& bounds) override
			{
				m_list.Move(proxy, bounds);
			}

			// shortcut: removing walks the order to find the proxy; keep the place of each proxy if worlds remove many colliders a step.
			void Remove(int32_t proxy) override
			{
				m_list.Remove(proxy);
				m_order.erase(std::ranges::find(m_order, proxy));
			}

			void FindPairs(std::vector<uint64_t>& keys) override
			{
				keys.clear();
				const std::vector<ProxyList::Proxy>& proxies = m_list.proxies;
				const int axis = SpreadAxis();
				// Equal starts go by id, so that the order depends on nothing but the bounds and the ids.
				const auto before = [&](int32_t a, int32_t b)
				{
					const float startA = Element(proxies[a].bounds.min, axis);
					const float startB = Element(proxies[b].bounds.min, axis);
					return startA < startB || (startA == startB && proxies[a].id < proxies[b].id);
				};
				if (axis == m_sortedAxis)
				{
					for (size_t i = 1; i < m_order.size(); i++)
					{
						const int32_t moving = m_order[i];
						size_t place = i;
						for (; place > 0 && before(moving, m_order[place - 1]); place--)
						{
							m_order[place] = m_order[place - 1];
						}
						m_order[place] = moving;
					}
				}
				else
				{
					std::ranges::sort(m_order, before);
					m_sortedAxis = axis;
				}

				for (size_t i = 0; i < m_order.size(); i++)
				{
					const ProxyList::Proxy& a = proxies[m_order[i]];
					const float end = Element(a.bounds.max, axis);
					for (size_t j = i + 1; j < m_order.size() && Element(proxies[m_order[j]].bounds.min, axis) <= end; j++)
					{
						const ProxyList::Proxy& b = proxies[m_order[j]];
						if (Overlap(a.bounds, b.bounds))
						{
							keys.push_back(PairKey(a.id, b.id));
						}
					}
				}
			}

			// shortcut: queries test every proxy, because the order sorts by one end along one axis, which halves a scan at best and
			// is stale after the proxies move; choose the octree or the tree if worlds with many colliders make queries slow.
			void FindOverlapping(const Spatial::Bounds& bounds, std::vector<uint32_t>& ids) override
			{
				m_list.Find([&](const Spatial::Bounds& other) { return Overlap(bounds, other); }, ids);
			}

			void FindAlong(const Spatial::Bounds& box, const Math::Vector3& direction, float distance, std::vector<uint32_t>& ids) override
			{
				m_list.Find([&](const Spatial::Bounds& other) { return Spatial::OverlapAlong(box, direction, distance, other); }, ids);
			}

		private:
			// The axis along which the centers of the bounds have the largest variance, the first of equal ones.
			int SpreadAxis() const
			{
				double sum[3] = {};
				double sumOfSquares[3] = {};
				for (const int32_t proxy : m_order)
				{
					const Spatial::Bounds& bounds = m_list.proxies[proxy].bounds;
					for (int axis = 0; axis < 3; axis++)
					{
						const double center = 0.5 * (static_cast<double>(Element(bounds.min, axis)) + Element(bounds.max, axis));
						sum[axis] += center;
						sumOfSquares[axis] += center * center;
					}
				}
				const double count = static_cast<double>(std::max<size_t>(m_order.size(), 1));
				int spreadAxis = 0;
				double largest = -1.0;
				for (int axis = 0; axis < 3; axis++)
				{
					const double mean = sum[axis] / count;
					const double variance = sumOfSquares[axis] / count - mean * mean;
					if (variance > largest)
					{
						largest = variance;
						spreadAxis = axis;
					}
				}
				return spreadAxis;
			}

			ProxyList m_list;
			std::vector<int32_t> m_order;	// The proxies in use, sorted along m_sortedAxis by the last FindPairs.
			int m_sortedAxis = -1;
		};

		// Room around the bounds of a leaf, Box2D's b2_aabbExtension: a collider that moves less than this changes nothing in the tree.
		constexpr float c_fatMargin = 0.1f;	// Meters.

		bool Contains(const Spatial::Bounds& outer, const Spatial::Bounds& inner)
		{
			return outer.min.x <= inner.min.x && outer.min.y <= inner.min.y && outer.min.z <= inner.min.z && inner.max.x <= outer.max.x &&
				inner.max.y <= outer.max.y && inner.max.z <= outer.max.z;
		}

		float SurfaceArea(const Spatial::Bounds& bounds)
		{
			const Math::Vector3 size = bounds.max - bounds.min;
			return 2.0f * (size.x * size.y + size.y * size.z + size.z * size.x);
		}

		// Box2D's b2DynamicTree and b2BroadPhase (v2.4.1, b2_dynamic_tree.cpp and b2_broad_phase.cpp) in three dimensions, with the
		// surface area where Box2D takes the perimeter: a leaf holds the bounds of a collider with room to move, an insertion picks
		// the sibling that grows the tree least, and rotations keep the heights of the two children of a node within one of each
		// other. Only leaves inserted since the last FindPairs look for new pairs; the pairs of two other leaves stay, because their
		// bounds with room have not changed. Of those pairs, FindPairs gives the ones whose bounds without room overlap. Leaves and
		// branches share one pool of nodes; a proxy is the index of its leaf.
		class AabbTree final : public BroadPhase
		{
		public:
			int32_t Add(uint32_t id, const Spatial::Bounds& bounds) override
			{
				const int32_t leaf = AllocateNode();
				m_exactBounds[leaf] = bounds;
				m_nodes[leaf].bounds = Fatten(bounds);
				m_nodes[leaf].id = id;
				InsertLeaf(leaf);
				MarkInserted(leaf);
				return leaf;
			}

			// shortcut: a collider that moves more than the room in a step is inserted again every step; widen the room in the
			// direction of the move as Box2D does (b2_aabbMultiplier) if fast bodies make steps slow.
			void Move(int32_t proxy, const Spatial::Bounds& bounds) override
			{
				assert(m_nodes[proxy].height == c_leafHeight && "the proxy is not a leaf");
				m_exactBounds[proxy] = bounds;
				if (Contains(m_nodes[proxy].bounds, bounds))
				{
					return;
				}
				RemoveLeaf(proxy);
				m_nodes[proxy].bounds = Fatten(bounds);
				InsertLeaf(proxy);
				MarkInserted(proxy);
			}

			void Remove(int32_t proxy) override
			{
				assert(m_nodes[proxy].height == c_leafHeight && "the proxy is not a leaf");
				RemoveLeaf(proxy);
				FreeNode(proxy);
			}

			void FindPairs(std::vector<uint64_t>& keys) override
			{
				// Keeps the pairs of leaves that stayed: a removed node is no longer a leaf of the same id, and a moved or reused one was
				// inserted.
				m_nextPairs.clear();
				for (const LeafPair& pair : m_pairs)
				{
					if (IsSettledLeaf(pair.a, pair.idA) && IsSettledLeaf(pair.b, pair.idB))
					{
						m_nextPairs.push_back(pair);
					}
				}
				// A node freed and reused is in the list twice.
				std::ranges::sort(m_inserted);
				m_inserted.erase(std::ranges::unique(m_inserted).begin(), m_inserted.end());
				for (const int32_t leaf : m_inserted)
				{
					if (m_nodes[leaf].height == c_leafHeight && m_nodes[leaf].inserted)
					{
						FindOverlaps(leaf);
					}
				}
				for (const int32_t leaf : m_inserted)
				{
					m_nodes[leaf].inserted = false;
				}
				m_inserted.clear();
				std::swap(m_pairs, m_nextPairs);

				keys.clear();
				for (const LeafPair& pair : m_pairs)
				{
					if (Overlap(m_exactBounds[pair.a], m_exactBounds[pair.b]))
					{
						keys.push_back(PairKey(pair.idA, pair.idB));
					}
				}
			}

			void FindOverlapping(const Spatial::Bounds& bounds, std::vector<uint32_t>& ids) override
			{
				Find([&](const Spatial::Bounds& other) { return Overlap(bounds, other); }, ids);
			}

			void FindAlong(const Spatial::Bounds& box, const Math::Vector3& direction, float distance, std::vector<uint32_t>& ids) override
			{
				Find([&](const Spatial::Bounds& other) { return Spatial::OverlapAlong(box, direction, distance, other); }, ids);
			}

		private:
			static constexpr int32_t c_null = -1;
			static constexpr int32_t c_leafHeight = 0;
			static constexpr int32_t c_freeHeight = -1;

			struct Node
			{
				Spatial::Bounds bounds;	// Of a leaf, those of its collider with room to move; of a branch, those of both children.
				int32_t parent;	// Of a free node, the next free node.
				int32_t child1;
				int32_t child2;
				int32_t height;	// c_leafHeight, c_freeHeight, or one more than the taller child.
				uint32_t id;	// Of a leaf.
				bool inserted;	// Of a leaf inserted since the last FindPairs.
			};

			// Two leaves whose bounds with room overlap.
			struct LeafPair
			{
				int32_t a;
				int32_t b;
				uint32_t idA;
				uint32_t idB;
			};

			static Spatial::Bounds Fatten(const Spatial::Bounds& bounds)
			{
				const Math::Vector3 room = { c_fatMargin, c_fatMargin, c_fatMargin };
				return { bounds.min - room, bounds.max + room };
			}

			int32_t AllocateNode()
			{
				int32_t index = m_free;
				if (index == c_null)
				{
					index = static_cast<int32_t>(m_nodes.size());
					m_nodes.emplace_back();
					m_exactBounds.emplace_back();
				}
				else
				{
					m_free = m_nodes[index].parent;
				}
				m_nodes[index] = { .bounds = {}, .parent = c_null, .child1 = c_null, .child2 = c_null, .height = c_leafHeight, .id = 0,
					.inserted = false };
				return index;
			}

			void FreeNode(int32_t index)
			{
				m_nodes[index].parent = m_free;
				m_nodes[index].height = c_freeHeight;
				m_nodes[index].inserted = false;
				m_free = index;
			}

			void MarkInserted(int32_t leaf)
			{
				if (!m_nodes[leaf].inserted)
				{
					m_nodes[leaf].inserted = true;
					m_inserted.push_back(leaf);
				}
			}

			bool IsSettledLeaf(int32_t index, uint32_t id) const
			{
				const Node& node = m_nodes[index];
				return node.height == c_leafHeight && node.id == id && !node.inserted;
			}

			// Adds the pairs of the inserted leaf with the leaves whose bounds overlap its own. A pair of two inserted leaves is added
			// by the one of the smaller index.
			void FindOverlaps(int32_t leaf)
			{
				const Spatial::Bounds& bounds = m_nodes[leaf].bounds;
				m_stack.clear();
				m_stack.push_back(m_root);
				while (!m_stack.empty())
				{
					const int32_t index = m_stack.back();
					m_stack.pop_back();
					const Node& node = m_nodes[index];
					if (!Overlap(node.bounds, bounds))
					{
						continue;
					}
					if (node.height != c_leafHeight)
					{
						m_stack.push_back(node.child1);
						m_stack.push_back(node.child2);
					}
					else if (index != leaf && (!node.inserted || index > leaf))
					{
						m_nextPairs.push_back({ leaf, index, m_nodes[leaf].id, node.id });
					}
				}
			}

			// Replaces the ids with those of the leaves whose bounds without room meet, ascending. The bounds of a node hold those of
			// the leaves below it, with room, so a test that meets a box meets them too.
			template <typename TMeets>
			void Find(const TMeets& meets, std::vector<uint32_t>& ids)
			{
				ids.clear();
				m_stack.clear();
				if (m_root != c_null)
				{
					m_stack.push_back(m_root);
				}
				while (!m_stack.empty())
				{
					const int32_t index = m_stack.back();
					m_stack.pop_back();
					const Node& node = m_nodes[index];
					if (!meets(node.bounds))
					{
						continue;
					}
					if (node.height != c_leafHeight)
					{
						m_stack.push_back(node.child1);
						m_stack.push_back(node.child2);
					}
					else if (meets(m_exactBounds[index]))
					{
						ids.push_back(node.id);
					}
				}
				std::ranges::sort(ids);
			}

			// What going down into the child costs the new leaf: its new bounds for a leaf, which would get a new parent, or how much the
			// bounds of a branch grow.
			float DescentCost(int32_t child, const Spatial::Bounds& leafBounds) const
			{
				const Node& node = m_nodes[child];
				const float area = SurfaceArea(Union(leafBounds, node.bounds));
				return node.height == c_leafHeight ? area : area - SurfaceArea(node.bounds);
			}

			void InsertLeaf(int32_t leaf)
			{
				if (m_root == c_null)
				{
					m_root = leaf;
					m_nodes[leaf].parent = c_null;
					return;
				}

				// Goes down while a child costs less than a new parent here.
				const Spatial::Bounds leafBounds = m_nodes[leaf].bounds;
				int32_t sibling = m_root;
				while (m_nodes[sibling].height != c_leafHeight)
				{
					const Node& node = m_nodes[sibling];
					const float combinedArea = SurfaceArea(Union(node.bounds, leafBounds));
					const float cost = 2.0f * combinedArea;	// Of a new parent for this node and the leaf.
					const float inheritanceCost = 2.0f * (combinedArea - SurfaceArea(node.bounds));	// Of growing this node.
					const float cost1 = DescentCost(node.child1, leafBounds) + inheritanceCost;
					const float cost2 = DescentCost(node.child2, leafBounds) + inheritanceCost;
					if (cost < cost1 && cost < cost2)
					{
						break;
					}
					sibling = cost1 < cost2 ? node.child1 : node.child2;
				}

				const int32_t oldParent = m_nodes[sibling].parent;
				const int32_t newParent = AllocateNode();
				Node& parent = m_nodes[newParent];
				parent.parent = oldParent;
				parent.child1 = sibling;
				parent.child2 = leaf;
				parent.height = m_nodes[sibling].height + 1;
				parent.bounds = Union(leafBounds, m_nodes[sibling].bounds);
				m_nodes[sibling].parent = newParent;
				m_nodes[leaf].parent = newParent;
				ReplaceChild(oldParent, sibling, newParent);
				// From the new parent, which is out of balance if the sibling is a branch of height 2 or more.
				Refit(newParent);
			}

			void RemoveLeaf(int32_t leaf)
			{
				if (leaf == m_root)
				{
					m_root = c_null;
					return;
				}
				const int32_t parent = m_nodes[leaf].parent;
				const int32_t grandparent = m_nodes[parent].parent;
				const int32_t sibling = m_nodes[parent].child1 == leaf ? m_nodes[parent].child2 : m_nodes[parent].child1;
				m_nodes[sibling].parent = grandparent;
				ReplaceChild(grandparent, parent, sibling);
				FreeNode(parent);
				Refit(grandparent);
			}

			// Puts `to` where `from` was under the parent, or at the root without one.
			void ReplaceChild(int32_t parent, int32_t from, int32_t to)
			{
				if (parent == c_null)
				{
					m_root = to;
				}
				else if (m_nodes[parent].child1 == from)
				{
					m_nodes[parent].child1 = to;
				}
				else
				{
					m_nodes[parent].child2 = to;
				}
			}

			// Balances the node and its ancestors and fits their heights and bounds to their children.
			void Refit(int32_t index)
			{
				while (index != c_null)
				{
					index = Balance(index);
					Node& node = m_nodes[index];
					node.height = 1 + std::max(m_nodes[node.child1].height, m_nodes[node.child2].height);
					node.bounds = Union(m_nodes[node.child1].bounds, m_nodes[node.child2].bounds);
					index = node.parent;
				}
			}

			// Lifts the taller child of a node whose children differ in height by more than one into its place, and returns the
			// node now in that place.
			int32_t Balance(int32_t index)
			{
				const Node& node = m_nodes[index];
				if (node.height < 2)
				{
					return index;
				}
				const int32_t balance = m_nodes[node.child2].height - m_nodes[node.child1].height;
				if (balance > 1)
				{
					return Lift(index, true);
				}
				if (balance < -1)
				{
					return Lift(index, false);
				}
				return index;
			}

			// One rotation: the child takes the place of the node `a`, which becomes its first child. The taller child of the lifted
			// child stays under it, and the shorter one takes its old place under `a`.
			int32_t Lift(int32_t indexA, bool liftSecond)
			{
				Node& a = m_nodes[indexA];
				const int32_t indexUp = liftSecond ? a.child2 : a.child1;
				const int32_t indexStay = liftSecond ? a.child1 : a.child2;
				Node& up = m_nodes[indexUp];
				const int32_t first = up.child1;
				const int32_t second = up.child2;

				up.child1 = indexA;
				up.parent = a.parent;
				a.parent = indexUp;
				ReplaceChild(up.parent, indexA, indexUp);

				const bool firstTaller = m_nodes[first].height > m_nodes[second].height;
				const int32_t tall = firstTaller ? first : second;
				const int32_t shorter = firstTaller ? second : first;
				up.child2 = tall;
				(liftSecond ? a.child2 : a.child1) = shorter;
				m_nodes[shorter].parent = indexA;

				a.bounds = Union(m_nodes[indexStay].bounds, m_nodes[shorter].bounds);
				up.bounds = Union(a.bounds, m_nodes[tall].bounds);
				a.height = 1 + std::max(m_nodes[indexStay].height, m_nodes[shorter].height);
				up.height = 1 + std::max(a.height, m_nodes[tall].height);
				return indexUp;
			}

			std::vector<Node> m_nodes;
			int32_t m_root = c_null;
			int32_t m_free = c_null;
			std::vector<int32_t> m_inserted;	// Leaves inserted since the last FindPairs, Box2D's move buffer.
			std::vector<LeafPair> m_pairs;		// Of the last FindPairs.
			std::vector<Spatial::Bounds> m_exactBounds;	// Of each leaf, from the last Add or Move; apart from the nodes, which queries walk.

			// Of FindPairs and the queries, kept so that their memory is reused.
			std::vector<LeafPair> m_nextPairs;
			std::vector<int32_t> m_stack;
		};

		// Spatial::Octree, whose items are the proxies.
		class OctreeBroadPhase final : public BroadPhase
		{
		public:
			int32_t Add(uint32_t id, const Spatial::Bounds& bounds) override
			{
				return m_octree.Add(id, bounds);
			}

			void Move(int32_t proxy, const Spatial::Bounds& bounds) override
			{
				m_octree.Move(proxy, bounds);
			}

			void Remove(int32_t proxy) override
			{
				m_octree.Remove(proxy);
			}

			void FindPairs(std::vector<uint64_t>& keys) override
			{
				m_octree.FindPairs(m_pairs);
				keys.clear();
				for (const auto& [a, b] : m_pairs)
				{
					keys.push_back(PairKey(a, b));
				}
			}

			void FindOverlapping(const Spatial::Bounds& bounds, std::vector<uint32_t>& ids) override
			{
				m_octree.FindOverlapping(bounds, ids);
			}

			void FindAlong(const Spatial::Bounds& box, const Math::Vector3& direction, float distance, std::vector<uint32_t>& ids) override
			{
				m_octree.FindAlong(box, direction, distance, ids);
			}

		private:
			Spatial::Octree m_octree;
			std::vector<std::pair<uint32_t, uint32_t>> m_pairs;	// Of FindPairs, kept so that its memory is reused.
		};
	}

	std::unique_ptr<BroadPhase> CreateBroadPhase(BroadPhaseKind kind)
	{
		switch (kind)
		{
		case BroadPhaseKind::AllPairs:
			return std::make_unique<AllPairs>();
		case BroadPhaseKind::SweepAndPrune:
			return std::make_unique<SweepAndPrune>();
		case BroadPhaseKind::AabbTree:
			return std::make_unique<AabbTree>();
		case BroadPhaseKind::Octree:
			return std::make_unique<OctreeBroadPhase>();
		}
		throw std::invalid_argument("The broad phase kind is not one of BroadPhaseKind.");
	}
}
