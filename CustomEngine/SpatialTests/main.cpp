// Tests the spatial module through worlds that use it: the bounds of each kind of component (meshes and the skinned fox of the
// built assets, the fox in random poses, sprites and billboards, colliders, parented game objects), that sphere, box and nearest
// queries find what tests of each game object find and in the same order, the refresh once per frame and after deletes, the same
// results with the null graphics module, the light limits that a graphics module takes, the argument checks, and that a frustum
// keeps every game object that meets it. Also tests the octree that the module keeps the game objects in.
// Prints every failed check and returns 1 if there is one.

#include "TestComponents.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "..\Meshes\MeshFile.h"
#include "..\Meshes\Skeleton.h"
#include "..\Modules\AppModule.h"
#include "..\Physics\CharacterController.h"
#include "..\Physics\Collider.h"
#include "..\Physics\PhysicsModule.h"
#include "..\Renderer\GraphicsModule.h"
#include "..\Scene\Camera.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Scene\World.h"
#include "..\Spatial\Octree.h"
#include "..\Spatial\SpatialModule.h"
#include "..\Sprites\Billboard.h"
#include "..\Sprites\Sprite.h"
#include "..\Sprites\SpriteSheet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
	using Math::Vector3;
	using Scene::GameObject;
	using Scene::Level;
	using Scene::World;
	using Spatial::Bounds;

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

	// Passes if the function throws a TException whose message contains `part`.
	template <typename TException, typename TFunction>
	void CheckThrows(TFunction function, const std::string& part, const std::string& expectation,
		const std::source_location& location = std::source_location::current())
	{
		std::string message = "nothing";
		try
		{
			function();
		}
		catch (const TException& exception)
		{
			message = exception.what();
		}
		catch (const std::exception& exception)
		{
			message = std::string("another exception: ") + exception.what();
		}
		Check(message.find(part) != std::string::npos, std::format("{}: the message has \"{}\", not \"{}\"", expectation, part, message),
			location);
	}

	float Uniform(std::minstd_rand& random, float low, float high)
	{
		return low + (high - low) * static_cast<float>(random() - std::minstd_rand::min()) /
			static_cast<float>(std::minstd_rand::max() - std::minstd_rand::min());
	}

	Vector3 UniformVector(std::minstd_rand& random, float length)
	{
		return { Uniform(random, -length, length), Uniform(random, -length, length), Uniform(random, -length, length) };
	}

	Math::Quaternion RandomRotation(std::minstd_rand& random)
	{
		constexpr float c_maxAngle = 3.0f;
		return Math::QuaternionFromAxisAngle(Math::Normalize(UniformVector(random, 1.0f)), Uniform(random, 0.0f, c_maxAngle));
	}

	// ------------------------------------------------------------------------------------------------------------- Octree

	struct TestProxy
	{
		uint32_t id;
		int32_t proxy;
		Spatial::Bounds bounds;
	};

	// The ids of the proxies whose bounds meet, ascending, found by testing each.
	template <typename TMeets>
	std::vector<uint32_t> ProxiesThatMeet(const std::vector<TestProxy>& proxies, const TMeets& meets)
	{
		std::vector<uint32_t> ids;
		for (const TestProxy& proxy : proxies)
		{
			if (meets(proxy.bounds))
			{
				ids.push_back(proxy.id);
			}
		}
		return ids;
	}

	Spatial::Bounds Moved(const Spatial::Bounds& bounds, const Vector3& offset)
	{
		return { bounds.min + offset, bounds.max + offset };
	}

	using Path = std::tuple<Spatial::Bounds, Vector3, float>;

	// Boxes of many sizes around the origin and over several roots, some of no size or on the edges of cubes, and a few larger than a
	// root, far from the origin, beyond the grid or not finite.
	Spatial::Bounds RandomOctreeBounds(std::minstd_rand& random)
	{
		constexpr float c_near = 20.0f;
		constexpr float c_spread = 3000.0f;
		constexpr float c_smallestCell = 0.25f;
		constexpr int c_edges = 80;			// Of the smallest cubes, on each side of the origin.
		constexpr float c_far = 5e11f;		// Within the grid.
		constexpr float c_beyond = 1e13f;	// Beyond it.
		const auto around = [](const Vector3& center, const Vector3& half) { return Spatial::Bounds{ center - half, center + half }; };
		const auto edge = [&]
		{
			return c_smallestCell * static_cast<float>(static_cast<int>(random() % (2 * c_edges + 1)) - c_edges);
		};
		constexpr int c_kinds = 10;
		switch (random() % c_kinds)
		{
		case 0:
		case 1:
		case 2:
		case 3:
			return around(UniformVector(random, c_near), Vector3{ Uniform(random, 0.0f, 1.5f), Uniform(random, 0.0f, 1.5f), Uniform(random, 0.0f, 1.5f) });
		case 4:
			return around(UniformVector(random, c_spread), Vector3{ Uniform(random, 0.0f, 100.0f), Uniform(random, 0.0f, 100.0f), Uniform(random, 0.0f, 100.0f) });
		case 5:
		{
			const Vector3 corner = { edge(), edge(), edge() };
			return { corner, random() % 2 == 0 ? corner : corner + Vector3{ c_smallestCell, c_smallestCell, c_smallestCell } };
		}
		case 6:
			return around(UniformVector(random, c_spread), Vector3{ Uniform(random, 600.0f, 1500.0f), Uniform(random, 0.0f, 10.0f), Uniform(random, 0.0f, 10.0f) });
		case 7:
			return around(Vector3{ random() % 2 == 0 ? c_far : -c_far, Uniform(random, -c_far, c_far), 0.0f }, Vector3{ 1.0f, 1.0f, 1.0f });
		case 8:
			return around(Vector3{ c_beyond, Uniform(random, -c_near, c_near), 0.0f }, Vector3{ 1.0f, 1.0f, 1.0f });
		default:
			switch (random() % 4)
			{
			case 0:
				return { Vector3{ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, Vector3{ 1.0f, 1.0f, 1.0f } };
			case 1:
				return { Vector3{ -std::numeric_limits<float>::infinity(), 0.0f, 0.0f }, Vector3{ 1.0f, 1.0f, 1.0f } };
			default:
				return around(UniformVector(random, c_near), Vector3{ 0.0f, 0.0f, 0.0f });
			}
		}
	}

	Path RandomPath(std::minstd_rand& random)
	{
		const Spatial::Bounds from = RandomOctreeBounds(random);
		const Vector3 start = std::isfinite(from.min.x) && std::isfinite(from.max.x) ? from.min : Vector3{ 0.0f, 0.0f, 0.0f };
		const Spatial::Bounds box = random() % 2 == 0 ? Spatial::Bounds{ start, start } :
			Spatial::Bounds{ start, start + Vector3{ Uniform(random, 0.0f, 5.0f), Uniform(random, 0.0f, 5.0f), Uniform(random, 0.0f, 5.0f) } };
		Vector3 direction = Math::Normalize(UniformVector(random, 1.0f));
		switch (random() % 4)
		{
		case 0:
			direction = { 0.0f, direction.y < 0.0f ? -1.0f : 1.0f, 0.0f };
			break;
		case 1:
			direction.z = 0.0f;
			break;
		default:
			break;
		}
		constexpr float c_maxDistance = 5000.0f;
		const float distance = random() % 3 == 0 ? std::numeric_limits<float>::infinity() : Uniform(random, 0.0f, c_maxDistance);
		return { box, direction, distance };
	}

	// The space on the inner side of six planes around a point, which need not be closed.
	Spatial::Frustum RandomFrustum(std::minstd_rand& random)
	{
		constexpr float c_maxOffset = 300.0f;
		Spatial::Bounds around = RandomOctreeBounds(random);
		const Vector3 center = std::isfinite(around.min.x) && std::isfinite(around.max.x) ? around.min : Vector3{ 0.0f, 0.0f, 0.0f };
		Spatial::Frustum frustum;
		for (Math::Vector4& plane : frustum)
		{
			const Vector3 normal = Math::Normalize(UniformVector(random, 1.0f));
			plane = { normal.x, normal.y, normal.z, Uniform(random, 1.0f, c_maxOffset) - Math::Dot(normal, center) };
		}
		return frustum;
	}

	struct OctreeQueries
	{
		std::vector<Spatial::Bounds> boxes;
		std::vector<Path> paths;
		std::vector<Spatial::Frustum> frustums;
	};

	// Checks that each query of the octree finds the items that tests of each item find, ascending, that it finds the pairs of
	// items that overlap or touch, each once, and that it keeps no more nodes than it may.
	void CheckOctree(const Spatial::Octree& octree, const std::vector<TestProxy>& items, const OctreeQueries& queries,
		const std::string& when, const std::source_location& location = std::source_location::current())
	{
		std::vector<uint32_t> found;
		int queryCount = 0;
		int mismatches = 0;
		size_t foundCount = 0;
		const auto compare = [&](const std::vector<uint32_t>& expected)
		{
			queryCount++;
			mismatches += found == expected ? 0 : 1;
			foundCount += expected.size();
		};
		for (const Spatial::Bounds& box : queries.boxes)
		{
			octree.FindOverlapping(box, found);
			compare(ProxiesThatMeet(items, [&](const Spatial::Bounds& bounds) { return Spatial::Overlap(box, bounds); }));
		}
		for (const auto& [box, direction, distance] : queries.paths)
		{
			octree.FindAlong(box, direction, distance, found);
			compare(ProxiesThatMeet(items, [&](const Spatial::Bounds& bounds) { return Spatial::OverlapAlong(box, direction, distance, bounds); }));
		}
		for (const Spatial::Frustum& frustum : queries.frustums)
		{
			octree.FindInFrustum(frustum, found);
			compare(ProxiesThatMeet(items, [&](const Spatial::Bounds& bounds) { return Spatial::OverlapFrustum(bounds, frustum); }));
		}
		Check(mismatches == 0, std::format("{}: {} of {} queries find other items than tests of each item", when, mismatches, queryCount),
			location);
		Check(items.empty() || foundCount > 0, when + ": the queries find items", location);

		std::vector<std::pair<uint32_t, uint32_t>> expectedPairs;
		for (size_t i = 0; i < items.size(); i++)
		{
			for (size_t j = i + 1; j < items.size(); j++)
			{
				if (Spatial::Overlap(items[i].bounds, items[j].bounds))
				{
					expectedPairs.push_back(std::minmax(items[i].id, items[j].id));
				}
			}
		}
		std::ranges::sort(expectedPairs);
		std::vector<std::pair<uint32_t, uint32_t>> pairs;
		octree.FindPairs(pairs);
		Check(pairs == expectedPairs, std::format("{}: the {} pairs found are the {} that overlap, in order", when, pairs.size(),
			expectedPairs.size()), location);
		Check(octree.GetNodeCount() <= items.size() * (Spatial::Octree::c_maxDepth + 1), std::format("{}: {} nodes for {} items", when,
			octree.GetNodeCount(), items.size()), location);
	}

	void TestOverlapAlongAndFrustum()
	{
		const Spatial::Bounds unit = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } };
		constexpr Vector3 c_right = { 1.0f, 0.0f, 0.0f };
		constexpr float c_infinity = std::numeric_limits<float>::infinity();
		const auto point = [](const Vector3& at) { return Spatial::Bounds{ at, at }; };
		Check(Spatial::OverlapAlong(point({ -5.0f, 0.5f, 0.5f }), c_right, 10.0f, unit), "a ray through a box reaches it");
		Check(Spatial::OverlapAlong(point({ -5.0f, 0.5f, 0.5f }), c_right, 5.0f, unit), "a ray that ends on a box reaches it");
		Check(!Spatial::OverlapAlong(point({ -5.0f, 0.5f, 0.5f }), c_right, 4.9f, unit), "a ray that ends before a box does not reach it");
		Check(!Spatial::OverlapAlong(point({ -5.0f, 0.5f, 0.5f }), c_right * -1.0f, c_infinity, unit), "a ray away from a box does not reach it");
		Check(!Spatial::OverlapAlong(point({ -5.0f, 2.0f, 0.5f }), c_right, c_infinity, unit), "a ray beside a box does not reach it");
		Check(Spatial::OverlapAlong(point({ -1e6f, 0.5f, 0.5f }), c_right, c_infinity, unit), "an infinite ray reaches a box far along it");
		Check(Spatial::OverlapAlong(point({ 0.5f, 0.5f, 0.5f }), c_right, 0.0f, unit), "a ray of no length inside a box reaches it");
		const Vector3 downRight = Math::Normalize(Vector3{ 1.0f, -1.0f, 0.0f });
		Check(Spatial::OverlapAlong(point({ -1.0f, 2.5f, 0.5f }), downRight, c_infinity, unit), "a slanted ray through a box reaches it");
		Check(!Spatial::OverlapAlong(point({ -1.0f, 3.5f, 0.5f }), downRight, c_infinity, unit),
			"a slanted ray that passes the box within the bounds of its path does not reach it");
		const Spatial::Bounds moving = { { -3.0f, 0.0f, 0.0f }, { -2.0f, 1.0f, 1.0f } };
		Check(Spatial::OverlapAlong(moving, c_right, 2.0f, unit), "a box that moves until it touches another reaches it");
		Check(!Spatial::OverlapAlong(moving, c_right, 1.9f, unit), "a box that stops short of another does not reach it");
		Check(!Spatial::OverlapAlong(moving, { 0.0f, 0.0f, 0.0f }, c_infinity, unit), "a box that does not move reaches nothing apart");
		Check(Spatial::OverlapAlong(unit, { 0.0f, 0.0f, 0.0f }, c_infinity, unit), "a box that does not move reaches what it overlaps");
		const Spatial::Bounds nan = { { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } };
		Check(!Spatial::OverlapAlong(point({ -5.0f, 0.5f, 0.5f }), c_right, c_infinity, nan), "a ray reaches no box of NaN");

		// The box from -1 to 1 on each axis.
		const Spatial::Frustum cube = { Math::Vector4{ 1.0f, 0.0f, 0.0f, 1.0f }, Math::Vector4{ -1.0f, 0.0f, 0.0f, 1.0f },
			Math::Vector4{ 0.0f, 1.0f, 0.0f, 1.0f }, Math::Vector4{ 0.0f, -1.0f, 0.0f, 1.0f }, Math::Vector4{ 0.0f, 0.0f, 1.0f, 1.0f },
			Math::Vector4{ 0.0f, 0.0f, -1.0f, 1.0f } };
		Check(Spatial::OverlapFrustum({ { 0.5f, 0.5f, 0.5f }, { 2.0f, 2.0f, 2.0f } }, cube), "a box partly in a frustum overlaps it");
		Check(Spatial::OverlapFrustum({ { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } }, cube), "a box in a frustum overlaps it");
		Check(Spatial::OverlapFrustum({ { -5.0f, -5.0f, -5.0f }, { 5.0f, 5.0f, 5.0f } }, cube), "a box around a frustum overlaps it");
		Check(Spatial::OverlapFrustum({ { 1.0f, 0.0f, 0.0f }, { 2.0f, 0.5f, 0.5f } }, cube), "a box that touches a frustum overlaps it");
		Check(!Spatial::OverlapFrustum({ { 2.0f, 2.0f, 2.0f }, { 3.0f, 3.0f, 3.0f } }, cube), "a box outside a frustum does not overlap it");
		Check(!Spatial::OverlapFrustum({ { 1.1f, -0.5f, -0.5f }, { 2.0f, 0.5f, 0.5f } }, cube), "a box beyond one plane does not overlap");
	}

	void TestOctree()
	{
		TestOverlapAlongAndFrustum();

		constexpr int c_count = 400;
		constexpr int c_queries = 40;
		constexpr int c_frustums = 12;
		constexpr int c_rounds = 3;
		constexpr int c_movesPerRound = 300;
		constexpr float c_nudge = 0.05f;
		constexpr float c_jump = 50.0f;
		std::minstd_rand random(5);
		OctreeQueries queries;
		for (int i = 0; i < c_queries; i++)
		{
			queries.boxes.push_back(RandomOctreeBounds(random));
			queries.paths.push_back(RandomPath(random));
		}
		for (int i = 0; i < c_frustums; i++)
		{
			queries.frustums.push_back(RandomFrustum(random));
		}
		constexpr float c_huge = 1e14f;
		queries.boxes.push_back({ { -c_huge, -c_huge, -c_huge }, { c_huge, c_huge, c_huge } });
		queries.paths.push_back({ { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } }, { 1.0f, 0.0f, 0.0f }, std::numeric_limits<float>::infinity() });

		Spatial::Octree octree;
		std::vector<TestProxy> items;
		uint32_t nextId = 3;
		const auto add = [&](const Spatial::Bounds& bounds)
		{
			items.push_back({ nextId, octree.Add(nextId, bounds), bounds });
			nextId += 5;	// Ids that are not handles.
		};
		for (int i = 0; i < c_count; i++)
		{
			add(RandomOctreeBounds(random));
		}
		CheckOctree(octree, items, queries, "the octree after adding");

		for (int round = 0; round < c_rounds; round++)
		{
			for (int move = 0; move < c_movesPerRound; move++)
			{
				TestProxy& item = items[random() % items.size()];
				Spatial::Bounds bounds = item.bounds;
				constexpr int c_kinds = 4;
				switch (random() % c_kinds)
				{
				case 0:
					bounds = Moved(bounds, UniformVector(random, c_nudge));
					break;
				case 1:
					bounds = Moved(bounds, UniformVector(random, c_jump));
					break;
				case 2:
				{
					const Vector3 center = (bounds.min + bounds.max) * 0.5f;
					const float scale = Uniform(random, 0.1f, 10.0f);
					bounds = { center + (bounds.min - center) * scale, center + (bounds.max - center) * scale };
					break;
				}
				default:
					bounds = RandomOctreeBounds(random);
					break;
				}
				item.bounds = bounds;
				octree.Move(item.proxy, bounds);
			}
			CheckOctree(octree, items, queries, std::format("the octree after moves in round {}", round));

			constexpr size_t c_removed = 4;
			for (size_t i = items.size(); i-- > 0;)
			{
				if (random() % c_removed == 0)
				{
					octree.Remove(items[i].proxy);
					items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
				}
			}
			CheckOctree(octree, items, queries, std::format("the octree after removing some in round {}", round));
			while (items.size() < c_count)
			{
				add(RandomOctreeBounds(random));
			}
			CheckOctree(octree, items, queries, std::format("the octree after adding others in round {}", round));
		}

		// The same items added the other way round find the same, in the same order.
		Spatial::Octree reversed;
		for (auto item = items.rbegin(); item != items.rend(); item++)
		{
			reversed.Add(item->id, item->bounds);
		}
		bool same = true;
		std::vector<uint32_t> found;
		std::vector<uint32_t> foundReversed;
		for (const Spatial::Bounds& box : queries.boxes)
		{
			octree.FindOverlapping(box, found);
			reversed.FindOverlapping(box, foundReversed);
			same = same && found == foundReversed;
		}
		for (const auto& [box, direction, distance] : queries.paths)
		{
			octree.FindAlong(box, direction, distance, found);
			reversed.FindAlong(box, direction, distance, foundReversed);
			same = same && found == foundReversed;
		}
		std::vector<std::pair<uint32_t, uint32_t>> pairs;
		std::vector<std::pair<uint32_t, uint32_t>> pairsReversed;
		octree.FindPairs(pairs);
		reversed.FindPairs(pairsReversed);
		Check(same && pairs == pairsReversed, "an octree of the same items added in another order finds the same in the same order");

		for (const TestProxy& item : items)
		{
			octree.Remove(item.proxy);
		}
		items.clear();
		CheckOctree(octree, items, queries, "the octree after removing every item");
		Check(octree.GetNodeCount() == 0, std::format("an octree without items frees its nodes, {} left", octree.GetNodeCount()));

		// Items of no size, on the edges of roots and cubes, and touching.
		const std::vector<std::pair<uint32_t, Spatial::Bounds>> edges = {
			{ 1, { { -1.0f, -1.0f, -1.0f }, { 0.0f, 0.0f, 0.0f } } },
			{ 2, { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } } },
			{ 3, { { 1024.0f, 0.0f, 0.0f }, { 1024.0f, 0.0f, 0.0f } } },
			{ 4, { { 1024.0f, 0.0f, 0.0f }, { 1025.0f, 1.0f, 1.0f } } },
			{ 5, { { 0.25f, 0.5f, -0.75f }, { 0.25f, 0.5f, -0.75f } } },
		};
		for (const auto& [id, bounds] : edges)
		{
			items.push_back({ id, octree.Add(id, bounds), bounds });
		}
		octree.FindOverlapping({ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } }, found);
		Check(found == std::vector<uint32_t>{ 1, 2 }, "a point finds the point there and the box whose corner it is");
		octree.FindAlong({ { -5.0f, 0.0f, 0.0f }, { -5.0f, 0.0f, 0.0f } }, { 1.0f, 0.0f, 0.0f }, std::numeric_limits<float>::infinity(), found);
		Check(found == std::vector<uint32_t>{ 1, 2, 3, 4 }, "a ray along an edge finds the points and the boxes on it");
		octree.FindPairs(pairs);
		Check(pairs == std::vector<std::pair<uint32_t, uint32_t>>{ { 1, 2 }, { 3, 4 } }, "points pair with the boxes that they touch");
		CheckOctree(octree, items, queries, "the octree of items on edges");
		for (const TestProxy& item : items)
		{
			octree.Remove(item.proxy);
		}
		items.clear();

		// Far items: within the grid they make a root of their own, beyond it they go outside the trees.
		constexpr float c_far = 5e11f;
		constexpr float c_beyond = 1e13f;
		const Spatial::Bounds farItem = { { -c_far, c_far, 0.0f }, { -c_far, c_far, 1.0f } };
		const Spatial::Bounds beyondItem = { { c_beyond, 0.0f, 0.0f }, { c_beyond, 1.0f, 1.0f } };
		const Spatial::Bounds hugeItem = { { -2000.0f, 0.0f, 0.0f }, { 2000.0f, 1.0f, 1.0f } };
		items.push_back({ 1, octree.Add(1, farItem), farItem });
		Check(octree.GetNodeCount() <= Spatial::Octree::c_maxDepth + 1, std::format("a far item takes {} nodes", octree.GetNodeCount()));
		items.push_back({ 2, octree.Add(2, beyondItem), beyondItem });
		items.push_back({ 3, octree.Add(3, hugeItem), hugeItem });
		Check(octree.GetNodeCount() <= Spatial::Octree::c_maxDepth + 1, "items beyond the grid or larger than a root take no nodes");
		octree.FindOverlapping(farItem, found);
		Check(found == std::vector<uint32_t>{ 1 }, "a box at a far item finds it");
		octree.FindOverlapping(beyondItem, found);
		Check(found == std::vector<uint32_t>{ 2 }, "a box at an item beyond the grid finds it");
		octree.FindAlong({ { -3000.0f, 0.5f, 0.5f }, { -3000.0f, 0.5f, 0.5f } }, { 1.0f, 0.0f, 0.0f }, std::numeric_limits<float>::infinity(), found);
		Check(found == std::vector<uint32_t>{ 2, 3 }, "a ray finds an item beyond the grid and one larger than a root");
		items[1].bounds = farItem;
		octree.Move(items[1].proxy, farItem);
		octree.FindPairs(pairs);
		Check(pairs == std::vector<std::pair<uint32_t, uint32_t>>{ { 1, 2 } }, "an item moved from beyond the grid to a far item pairs with it");
		CheckOctree(octree, items, queries, "the octree of far items");
		for (const TestProxy& item : items)
		{
			octree.Remove(item.proxy);
		}
		items.clear();

		// Many in the same place.
		constexpr uint32_t c_stacked = 120;
		const Spatial::Bounds place = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } };
		for (uint32_t id = 0; id < c_stacked; id++)
		{
			items.push_back({ id, octree.Add(id, place), place });
		}
		octree.FindPairs(pairs);
		Check(pairs.size() == c_stacked * (c_stacked - 1) / 2, std::format("{} items in one place make {} pairs", c_stacked, pairs.size()));
		octree.FindOverlapping(place, found);
		Check(found.size() == c_stacked, "a box finds every item in its place");
		CheckOctree(octree, items, queries, "the octree of items in one place");
	}

	// ------------------------------------------------------------------------------------------------------------- Spatial module

	constexpr float c_step = Physics::c_fixedStepSeconds;
	// Beyond every scene of the tests, for boxes that do not limit an axis.
	constexpr float c_wide = 1e6f;
	constexpr int c_axes = 3;
	constexpr int c_boxCorners = 8;
	constexpr Bounds c_unitCube = { { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } };
	constexpr Bounds c_everywhere = { { -c_wide, -c_wide, -c_wide }, { c_wide, c_wide, c_wide } };

	constexpr char c_rockMesh[] = "Meshes/Hill/Rock.mesh";
	constexpr char c_hillMesh[] = "Meshes/Hill/Hill.mesh";
	constexpr char c_foxMesh[] = "Meshes/Fox/Fox.mesh";
	constexpr char c_spriteSheet[] = "Sprites/WorldSprites.json";
	constexpr char c_spriteFrame[] = "sign";

	// The assets that the build converts, in x64\<configuration>\Assets beside the test program.
	std::filesystem::path BuiltAssets()
	{
		std::wstring path(MAX_PATH, L'\0');
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
		path.resize(length);
		return std::filesystem::path(path).parent_path() / "Assets";
	}

	// A world with the spatial module last, as the app adds it, after the modules that a test asks for.
	struct SpatialWorld
	{
		World world;
		Level& level;

		explicit SpatialWorld(Physics::CreatePhysicsFunction createPhysics = nullptr, bool nullGraphics = false) : level(world.AddLevel())
		{
			if (nullGraphics)
			{
				world.AddModule(CustomEngine::CreateNullGraphicsModule(nullptr, 1, BuiltAssets(), {}));
			}
			if (createPhysics != nullptr)
			{
				world.AddModule(createPhysics(Physics::BroadPhaseKind::AabbTree, BuiltAssets()));
			}
			world.AddModule(Spatial::CreateSpatialModule(world, BuiltAssets()));
		}

		Spatial::SpatialModule& Index() const
		{
			return world.GetModule<Spatial::SpatialModule>();
		}
	};

	float& Axis(Vector3& vector, int axis)
	{
		return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
	}

	float Axis(const Vector3& vector, int axis)
	{
		return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
	}

	// The box from low to high along the axis that reaches c_wide along the others.
	Bounds Slab(int axis, float low, float high)
	{
		Bounds slab = c_everywhere;
		Axis(slab.min, axis) = low;
		Axis(slab.max, axis) = high;
		return slab;
	}

	Bounds BoundsOf(std::span<const Vector3> points)
	{
		Bounds bounds = { points.front(), points.front() };
		for (const Vector3& point : points)
		{
			bounds = Spatial::Union(bounds, point);
		}
		return bounds;
	}

	// The box along the world axes around the corners of the box moved by the matrix.
	Bounds TransformedBox(const Bounds& box, const Math::Matrix4x4& matrix)
	{
		std::array<Vector3, c_boxCorners> corners;
		for (int corner = 0; corner < c_boxCorners; corner++)
		{
			// Bit i of the corner picks the max along axis i.
			const Vector3 local = { (corner & 1) != 0 ? box.max.x : box.min.x, (corner & 2) != 0 ? box.max.y : box.min.y,
				(corner & 4) != 0 ? box.max.z : box.min.z };
			corners[corner] = Math::TransformPoint(local, matrix);
		}
		return BoundsOf(corners);
	}

	Bounds Grown(const Bounds& box, float amount)
	{
		const Vector3 reach = { amount, amount, amount };
		return { box.min - reach, box.max + reach };
	}

	Vector3 PositionOf(const GameObject& gameObject)
	{
		const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
		return { world.m[3][0], world.m[3][1], world.m[3][2] };
	}

	double DistanceSquared(const Vector3& point, const Bounds& box)
	{
		double sum = 0.0;
		for (int axis = 0; axis < c_axes; axis++)
		{
			const double coordinate = Axis(point, axis);
			const double outside = std::max({ Axis(box.min, axis) - coordinate, 0.0, coordinate - Axis(box.max, axis) });
			sum += outside * outside;
		}
		return sum;
	}

	bool Finds(Spatial::SpatialModule& spatial, const Bounds& box, const GameObject* gameObject)
	{
		std::vector<GameObject*> found;
		spatial.FindInBox(box, found);
		return std::ranges::find(found, gameObject) != found.end();
	}

	std::string Describe(const Bounds& box)
	{
		return std::format("({}, {}, {}) to ({}, {}, {})", box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z);
	}

	// Checks through boxes that touch them that the bounds of the game object are the expected ones within the tolerance.
	void CheckBounds(Spatial::SpatialModule& spatial, const GameObject* gameObject, const Bounds& expected, float tolerance,
		const std::string& what, const std::source_location& location = std::source_location::current())
	{
		bool same = true;
		for (int axis = 0; axis < c_axes; axis++)
		{
			const float low = Axis(expected.min, axis);
			const float high = Axis(expected.max, axis);
			same = same && Finds(spatial, Slab(axis, high - tolerance, high), gameObject) &&
				!Finds(spatial, Slab(axis, high + tolerance, high + 2.0f * tolerance), gameObject) &&
				Finds(spatial, Slab(axis, low, low + tolerance), gameObject) &&
				!Finds(spatial, Slab(axis, low - 2.0f * tolerance, low - tolerance), gameObject);
		}
		Check(same, std::format("{}: the bounds are {} within {}", what, Describe(expected), tolerance), location);
	}

	// Checks that the bounds of the game object hold the box: they reach its faces on each axis.
	void CheckHolds(Spatial::SpatialModule& spatial, const GameObject* gameObject, const Bounds& inner, const std::string& what,
		const std::source_location& location = std::source_location::current())
	{
		bool holds = true;
		for (int axis = 0; axis < c_axes; axis++)
		{
			holds = holds && Finds(spatial, Slab(axis, Axis(inner.max, axis), Axis(inner.max, axis)), gameObject) &&
				Finds(spatial, Slab(axis, Axis(inner.min, axis), Axis(inner.min, axis)), gameObject);
		}
		Check(holds, std::format("{}: the bounds hold {}", what, Describe(inner)), location);
	}

	// Checks that the bounds of the game object lie inside the box.
	void CheckWithin(Spatial::SpatialModule& spatial, const GameObject* gameObject, const Bounds& outer, const std::string& what,
		const std::source_location& location = std::source_location::current())
	{
		bool within = true;
		for (int axis = 0; axis < c_axes; axis++)
		{
			within = within && !Finds(spatial, Slab(axis, Axis(outer.max, axis), c_wide), gameObject) &&
				!Finds(spatial, Slab(axis, -c_wide, Axis(outer.min, axis)), gameObject);
		}
		Check(within, std::format("{}: the bounds lie within {}", what, Describe(outer)), location);
	}

	GameObject* Place(Level& level, const char* name, const Vector3& position, const Math::Quaternion& rotation, const Vector3& scale)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->transform.rotation = rotation;
		gameObject->transform.scale = scale;
		return gameObject;
	}

	GameObject* AddCube(Level& level, const std::string& name, const Vector3& position)
	{
		GameObject* const gameObject = level.CreateGameObject(name);
		gameObject->transform.position = position;
		gameObject->AddComponent<Scene::MeshRenderer>();
		return gameObject;
	}

	Bounds MeshBounds(const char* path)
	{
		const Meshes::MeshData data = Meshes::LoadMeshFile(BuiltAssets() / path);
		std::vector<Vector3> positions;
		for (const Meshes::MeshVertex& vertex : data.vertices)
		{
			positions.push_back(vertex.position);
		}
		return BoundsOf(positions);
	}

	// The corners of a frame as the graphics module places them: a corner (u, v) of the frame, x to the right and y down from 0
	// to 1, lies at (u w - pivot.x w, pivot.y h - v h) for the frame w wide and h high in units.
	std::array<Vector3, 4> FrameCorners(const Sprites::SpriteFrame& frame, float pixelsPerUnit)
	{
		const float width = static_cast<float>(frame.width) / pixelsPerUnit;
		const float height = static_cast<float>(frame.height) / pixelsPerUnit;
		std::array<Vector3, 4> corners;
		for (int corner = 0; corner < 4; corner++)
		{
			const float u = static_cast<float>(corner & 1);
			const float v = static_cast<float>(corner >> 1);
			corners[corner] = { (u - frame.pivot.x) * width, (frame.pivot.y - v) * height, 0.0f };
		}
		return corners;
	}

	Bounds TransformedPoints(std::span<const Vector3> points, const Math::Matrix4x4& matrix)
	{
		std::vector<Vector3> moved;
		for (const Vector3& point : points)
		{
			moved.push_back(Math::TransformPoint(point, matrix));
		}
		return BoundsOf(moved);
	}

	void TestComponentBounds()
	{
		constexpr float c_tolerance = 1e-3f;
		constexpr float c_pixelsPerUnit = 32.0f;
		SpatialWorld scene(Physics::CreateImpulsePhysicsModule);
		Level& level = scene.level;
		const Math::Quaternion turn = Math::QuaternionFromAxisAngle({ 1.0f, 2.0f, 0.5f }, 0.7f);
		const Math::Quaternion otherTurn = Math::QuaternionFromAxisAngle({ -0.5f, 0.3f, 1.0f }, 1.9f);
		const Math::Quaternion noTurn = { 0.0f, 0.0f, 0.0f, 1.0f };

		GameObject* const cube = Place(level, "Cube", { 3.0f, 1.0f, -2.0f }, turn, { 1.0f, 2.0f, 0.5f });
		cube->AddComponent<Scene::MeshRenderer>();
		GameObject* const rock = Place(level, "Rock", { -4.0f, 0.5f, 6.0f }, otherTurn, { 2.0f, 1.0f, 1.5f });
		rock->AddComponent<Scene::MeshRenderer>()->mesh = c_rockMesh;
		GameObject* const mirrored = Place(level, "Mirrored rock", { 4.0f, 2.0f, 6.0f }, turn, { -1.0f, 1.0f, 2.0f });
		mirrored->AddComponent<Scene::MeshRenderer>()->mesh = c_rockMesh;

		const Sprites::SpriteSheet sheet = Sprites::SpriteSheet::LoadFile(BuiltAssets() / c_spriteSheet);
		const Sprites::SpriteFrame& frame = *sheet.FindFrame(c_spriteFrame);
		const auto addSprite = [&](GameObject* gameObject, bool billboard)
		{
			Sprites::SpriteRenderer* const sprite = gameObject->AddComponent<Sprites::SpriteRenderer>();
			sprite->sheet = c_spriteSheet;
			sprite->frame = c_spriteFrame;
			sprite->pixelsPerUnit = c_pixelsPerUnit;
			sprite->billboard = billboard;
		};
		GameObject* const sign = Place(level, "Sign", { 1.0f, 2.0f, 3.0f }, turn, { 2.0f, 3.0f, 1.0f });
		addSprite(sign, false);
		GameObject* const billboard = Place(level, "Billboard", { -2.0f, 1.0f, -5.0f }, turn, { 2.0f, 3.0f, 4.0f });
		addSprite(billboard, true);

		GameObject* const box = Place(level, "Box", { 6.0f, 0.0f, 0.0f }, turn, { 1.0f, 2.0f, 3.0f });
		box->AddComponent<Physics::BoxCollider>()->size = { 0.5f, 1.0f, 2.0f };
		GameObject* const ball = Place(level, "Ball", { -6.0f, 0.0f, 0.0f }, turn, { 1.0f, 3.0f, 2.0f });
		ball->AddComponent<Physics::SphereCollider>()->radius = 0.75f;
		GameObject* const character = Place(level, "Character", { 0.0f, 0.0f, 9.0f }, turn, { 2.0f, 2.0f, 2.0f });
		Physics::CharacterController* const controller = character->AddComponent<Physics::CharacterController>();
		controller->radius = 0.5f;
		controller->height = 2.5f;
		GameObject* const hull = Place(level, "Hull", { 0.0f, 0.0f, -9.0f }, turn, { 1.0f, 2.0f, 1.0f });
		Physics::MeshCollider* const hullCollider = hull->AddComponent<Physics::MeshCollider>();
		hullCollider->mesh = c_rockMesh;
		hullCollider->convex = true;
		GameObject* const ground = Place(level, "Ground", { 30.0f, -1.0f, 30.0f }, noTurn, { 1.0f, 1.0f, 1.0f });
		ground->AddComponent<Physics::MeshCollider>()->mesh = c_hillMesh;
		GameObject* const both = Place(level, "Cube and box", { 9.0f, 5.0f, -4.0f }, otherTurn, { 1.0f, 1.0f, 1.0f });
		both->AddComponent<Scene::MeshRenderer>();
		both->AddComponent<Physics::BoxCollider>()->size = { 3.0f, 0.2f, 0.2f };

		GameObject* const parent = Place(level, "Parent", { 1.0f, -3.0f, 2.0f }, turn, { 2.0f, 1.0f, 1.0f });
		GameObject* const child = Place(level, "Child", { 1.0f, 1.0f, 0.0f }, otherTurn, { 1.0f, 1.0f, 2.0f });
		child->transform.SetParent(&parent->transform);
		child->AddComponent<Scene::MeshRenderer>();
		GameObject* const empty = Place(level, "Empty", { 7.0f, 7.0f, 7.0f }, turn, { 3.0f, 3.0f, 3.0f });
		GameObject* const screen = Place(level, "Screen sprite", { -7.0f, 3.0f, 1.0f }, turn, { 3.0f, 3.0f, 3.0f });
		Sprites::ScreenSprite* const screenSprite = screen->AddComponent<Sprites::ScreenSprite>();
		screenSprite->sheet = c_spriteSheet;
		screenSprite->frame = c_spriteFrame;

		scene.world.Update(c_step);
		Spatial::SpatialModule& spatial = scene.Index();
		const auto worldOf = [](const GameObject* gameObject) { return gameObject->transform.GetWorldMatrix(); };

		CheckBounds(spatial, cube, TransformedBox(c_unitCube, worldOf(cube)), c_tolerance, "a MeshRenderer without a mesh file");
		const Bounds rockBounds = MeshBounds(c_rockMesh);
		CheckBounds(spatial, rock, TransformedBox(rockBounds, worldOf(rock)), c_tolerance, "a MeshRenderer of the rock");
		CheckBounds(spatial, mirrored, TransformedBox(rockBounds, worldOf(mirrored)), c_tolerance, "a mirrored MeshRenderer of the rock");
		const std::array<Vector3, 4> corners = FrameCorners(frame, c_pixelsPerUnit);
		CheckBounds(spatial, sign, TransformedPoints(corners, worldOf(sign)), c_tolerance, "a SpriteRenderer");

		// Any turn of the camera or the light keeps the billboard in its bounds.
		std::minstd_rand random(3);
		constexpr int c_turns = 64;
		bool billboardHolds = true;
		for (int i = 0; i < c_turns; i++)
		{
			const Math::Matrix4x4 rotation = i % 2 == 0 ? Math::ToMatrix(RandomRotation(random)) :
				Sprites::ShadowBillboardRotation(PositionOf(*billboard), { Uniform(random, -1.0f, 1.0f), Uniform(random, -1.0f, 1.0f),
					Uniform(random, -1.0f, 1.0f), static_cast<float>(i % 4 == 1) });
			const Bounds turned = TransformedPoints(corners, Sprites::Billboard(worldOf(billboard), rotation));
			for (int axis = 0; axis < c_axes; axis++)
			{
				billboardHolds = billboardHolds && Finds(spatial, Slab(axis, Axis(turned.max, axis), Axis(turned.max, axis)), billboard) &&
					Finds(spatial, Slab(axis, Axis(turned.min, axis), Axis(turned.min, axis)), billboard);
			}
		}
		Check(billboardHolds, "the bounds of a billboard hold its frame in any turn toward a camera or a light");
		// The corners of the frame scaled by the game object reach at most this far from its position.
		const float reachX = std::max(std::abs(corners[0].x), std::abs(corners[1].x)) * 2.0f;
		const float reachY = std::max(std::abs(corners[0].y), std::abs(corners[2].y)) * 3.0f;
		const float reach = std::sqrt(reachX * reachX + reachY * reachY);
		CheckBounds(spatial, billboard, Grown({ PositionOf(*billboard), PositionOf(*billboard) }, reach), c_tolerance,
			"a billboard reaches as far as the corners of its frame in every direction");

		CheckBounds(spatial, box, TransformedBox({ { -0.25f, -0.5f, -1.0f }, { 0.25f, 0.5f, 1.0f } }, worldOf(box)), c_tolerance,
			"a BoxCollider");
		CheckBounds(spatial, ball, Grown({ PositionOf(*ball), PositionOf(*ball) }, 0.75f * 3.0f), c_tolerance,
			"a SphereCollider, whose radius scales by the largest scale factor");
		CheckBounds(spatial, character, { PositionOf(*character) - Vector3{ 0.5f, 1.25f, 0.5f }, PositionOf(*character) + Vector3{ 0.5f, 1.25f, 0.5f } },
			c_tolerance, "a CharacterController stands upright and unscaled");
		Check(hullCollider->GetCollisionMesh() != nullptr, "the convex MeshCollider has loaded its mesh");
		CheckBounds(spatial, hull, TransformedBox(rockBounds, worldOf(hull)), c_tolerance, "a convex MeshCollider");
		CheckBounds(spatial, ground, TransformedBox(MeshBounds(c_hillMesh), worldOf(ground)), c_tolerance, "a MeshCollider of triangles");
		CheckBounds(spatial, both, Spatial::Union(TransformedBox(c_unitCube, worldOf(both)),
			TransformedBox({ { -1.5f, -0.1f, -0.1f }, { 1.5f, 0.1f, 0.1f } }, worldOf(both))), c_tolerance,
			"a game object with a cube and a BoxCollider has the union of their bounds");
		CheckBounds(spatial, child, TransformedBox(c_unitCube, worldOf(child)), c_tolerance, "a cube below a parent, with its world matrix");
		CheckBounds(spatial, parent, { PositionOf(*parent), PositionOf(*parent) }, c_tolerance, "a game object without bounds is its position");
		CheckBounds(spatial, empty, { PositionOf(*empty), PositionOf(*empty) }, c_tolerance, "an empty game object is its position");
		CheckBounds(spatial, screen, { PositionOf(*screen), PositionOf(*screen) }, c_tolerance, "a ScreenSprite has no bounds in the world");

		// Moving the parent moves the bounds of the child from the next refresh.
		parent->transform.position = { -20.0f, 4.0f, 0.0f };
		scene.world.Update(c_step);
		CheckBounds(spatial, child, TransformedBox(c_unitCube, worldOf(child)), c_tolerance, "a cube below a moved parent");

		// Physics that loads nothing leaves the mesh of a MeshCollider out.
		SpatialWorld unloaded(Physics::CreateNullPhysicsModule);
		GameObject* const unloadedHull = Place(unloaded.level, "Unloaded", { 2.0f, 3.0f, 4.0f }, turn, { 1.0f, 1.0f, 1.0f });
		unloadedHull->AddComponent<Physics::MeshCollider>()->mesh = c_rockMesh;
		unloaded.world.Update(c_step);
		CheckBounds(unloaded.Index(), unloadedHull, { PositionOf(*unloadedHull), PositionOf(*unloadedHull) }, c_tolerance,
			"a MeshCollider that has not loaded its mesh adds no bounds");
	}

	void TestSkinnedBounds()
	{
		SpatialWorld scene;
		GameObject* const fox = Place(scene.level, "Fox", { 2.0f, 0.0f, -3.0f }, Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.2f }, 0.8f),
			{ 0.02f, 0.03f, 0.025f });
		Scene::SkinnedMeshRenderer* const renderer = fox->AddComponent<Scene::SkinnedMeshRenderer>();
		renderer->mesh = c_foxMesh;

		const Meshes::MeshData data = Meshes::LoadMeshFile(BuiltAssets() / c_foxMesh);
		const std::vector<Meshes::Joint>& joints = data.skeleton.joints;
		// Where the graphics module puts each vertex: its position times the weighted sum of the joint matrices of its joints, then
		// the world matrix.
		const auto skinnedBounds = [&](std::span<const Meshes::JointPose> poses)
		{
			std::vector<Math::Matrix4x4> jointMatrices(joints.size());
			Meshes::ComputeJointMatrices(data.skeleton, poses, jointMatrices);
			const Math::Matrix4x4 world = fox->transform.GetWorldMatrix();
			std::vector<Vector3> points;
			for (size_t vertex = 0; vertex < data.vertices.size(); vertex++)
			{
				const Meshes::SkinVertex& skin = data.skin[vertex];
				Vector3 skinned = { 0.0f, 0.0f, 0.0f };
				for (uint32_t slot = 0; slot < Meshes::c_jointsPerVertex; slot++)
				{
					const uint32_t joint = (skin.joints >> (slot * Meshes::c_jointIndexBits)) & Meshes::c_jointIndexMask;
					skinned = skinned + Math::TransformPoint(data.vertices[vertex].position, jointMatrices[joint]) * skin.weights[slot];
				}
				points.push_back(Math::TransformPoint(skinned, world));
			}
			return BoundsOf(points);
		};
		// Bounds are not much larger than the mesh: the boxes of the joints are within the mesh, turned at most.
		const auto checkPose = [&](std::span<const Meshes::JointPose> poses, const std::string& what)
		{
			const Bounds expected = skinnedBounds(poses);
			CheckHolds(scene.Index(), fox, expected, what);
			const Vector3 size = expected.max - expected.min;
			CheckWithin(scene.Index(), fox, Grown(expected, std::max({ size.x, size.y, size.z })), what);
		};

		std::vector<Meshes::JointPose> bind;
		std::ranges::transform(joints, std::back_inserter(bind), &Meshes::Joint::bind);
		scene.world.Update(c_step);
		checkPose(bind, "the fox without poses, in the bind pose");

		std::minstd_rand random(7);
		constexpr int c_poses = 12;
		constexpr float c_maxTurn = 1.2f;
		constexpr float c_maxStretch = 0.3f;
		for (int pose = 0; pose < c_poses; pose++)
		{
			std::vector<Meshes::JointPose> poses = bind;
			for (Meshes::JointPose& joint : poses)
			{
				joint.rotation = joint.rotation * Math::QuaternionFromAxisAngle(Math::Normalize(UniformVector(random, 1.0f)),
					Uniform(random, 0.0f, c_maxTurn));
				joint.scale = joint.scale * Uniform(random, 1.0f - c_maxStretch, 1.0f + c_maxStretch);
			}
			renderer->poseMesh = renderer->mesh;
			renderer->poses = poses;
			fox->transform.position = UniformVector(random, 10.0f);
			fox->transform.rotation = RandomRotation(random);
			scene.world.Update(c_step);
			checkPose(poses, std::format("the fox in random pose {}", pose));
		}

		// Poses that are not for its mesh, or not one for each joint, leave it in the bind pose, as the graphics module draws it.
		std::vector<Meshes::JointPose> farPose = bind;
		for (size_t joint = 0; joint < joints.size(); joint++)
		{
			if (joints[joint].parent == Meshes::c_noParent)
			{
				farPose[joint].translation = farPose[joint].translation + Vector3{ 1e4f, 0.0f, 0.0f };
			}
		}
		renderer->poseMesh = "Meshes/Other.mesh";
		renderer->poses = farPose;
		scene.world.Update(c_step);
		const Bounds bindBounds = skinnedBounds(bind);
		const Vector3 size = bindBounds.max - bindBounds.min;
		Check(!Spatial::Overlap(skinnedBounds(farPose), Grown(bindBounds, std::max({ size.x, size.y, size.z }))), "the far pose moves the fox away");
		checkPose(bind, "the fox with poses for another mesh, in the bind pose");
		renderer->poseMesh = renderer->mesh;
		renderer->poses.pop_back();
		scene.world.Update(c_step);
		checkPose(bind, "the fox with a pose too few, in the bind pose");
	}

	// ------------------------------------------------------------------------------------------------------------- Queries

	// What the queries should find, by testing each active game object of the world in order: a game object with a MeshRenderer
	// is the cube, any other its position.
	struct Expected
	{
		GameObject* gameObject;
		Bounds bounds;
	};

	std::vector<Expected> ExpectedGameObjects(const World& world)
	{
		std::vector<Expected> expected;
		for (const std::unique_ptr<Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<GameObject>& gameObject : level->GetGameObjects())
			{
				if (!gameObject->IsActiveInHierarchy())
				{
					continue;
				}
				const Vector3 position = PositionOf(*gameObject);
				expected.push_back({ gameObject.get(), gameObject->GetComponent<Scene::MeshRenderer>() != nullptr ?
					TransformedBox(c_unitCube, gameObject->transform.GetWorldMatrix()) : Bounds{ position, position } });
			}
		}
		return expected;
	}

	constexpr float c_sceneHalf = 50.0f;

	// Cubes and empty game objects with random transforms in the levels, some below others and some inactive.
	void AddRandomGameObjects(std::span<Level* const> levels, std::minstd_rand& random, int count, std::vector<GameObject*>& made)
	{
		constexpr float c_minScale = 0.1f;
		constexpr float c_maxScale = 3.0f;
		constexpr uint32_t c_kinds = 4;		// One in this many is empty.
		constexpr uint32_t c_parented = 5;	// One in this many has a parent.
		constexpr uint32_t c_inactive = 8;	// One in this many is inactive.
		for (int i = 0; i < count; i++)
		{
			Level& level = *levels[random() % levels.size()];
			GameObject* const gameObject = level.CreateGameObject(std::format("Object {}", made.size()));
			gameObject->transform.position = UniformVector(random, c_sceneHalf);
			gameObject->transform.rotation = RandomRotation(random);
			gameObject->transform.scale = { Uniform(random, c_minScale, c_maxScale), Uniform(random, c_minScale, c_maxScale),
				Uniform(random, c_minScale, c_maxScale) };
			if (random() % c_kinds != 0)
			{
				gameObject->AddComponent<Scene::MeshRenderer>();
			}
			if (random() % c_parented == 0)
			{
				std::vector<GameObject*> sameLevel;
				std::ranges::copy_if(made, std::back_inserter(sameLevel), [&](GameObject* other) { return &other->GetLevel() == &level; });
				if (!sameLevel.empty())
				{
					gameObject->transform.position = UniformVector(random, 2.0f);
					gameObject->transform.SetParent(&sameLevel[random() % sameLevel.size()]->transform);
				}
			}
			gameObject->active = random() % c_inactive != 0;
			made.push_back(gameObject);
		}
	}

	// Checks random sphere, box and nearest queries against tests of each game object, and the order of the game objects.
	void CheckQueries(Spatial::SpatialModule& spatial, const World& world, std::minstd_rand& random, const std::string& when,
		const std::source_location& location = std::source_location::current())
	{
		constexpr int c_queries = 150;
		constexpr float c_maxRadius = 25.0f;
		constexpr uint32_t c_filterKinds = 3;
		const std::vector<Expected> expected = ExpectedGameObjects(world);
		std::vector<GameObject*> inOrder;
		std::ranges::transform(expected, std::back_inserter(inOrder), &Expected::gameObject);
		const std::span<GameObject* const> indexed = spatial.GetGameObjects();
		Check(std::ranges::equal(indexed, inOrder), when + ": the module holds the active game objects in the order of the world", location);

		int mismatches = 0;
		size_t foundCount = 0;
		std::vector<GameObject*> found;
		std::vector<GameObject*> wanted;
		const auto compare = [&]
		{
			mismatches += found == wanted ? 0 : 1;
			foundCount += wanted.size();
		};
		for (int i = 0; i < c_queries; i++)
		{
			const Vector3 center = UniformVector(random, c_sceneHalf);
			const float radius = Uniform(random, 0.0f, c_maxRadius);
			spatial.FindInSphere(center, radius, found);
			wanted.clear();
			for (const Expected& each : expected)
			{
				if (DistanceSquared(center, each.bounds) <= static_cast<double>(radius) * radius)
				{
					wanted.push_back(each.gameObject);
				}
			}
			compare();

			const Vector3 corner = UniformVector(random, c_sceneHalf);
			const Bounds box = { corner, corner + Vector3{ Uniform(random, 0.0f, c_maxRadius), Uniform(random, 0.0f, c_maxRadius),
				Uniform(random, 0.0f, c_maxRadius) } };
			spatial.FindInBox(box, found);
			wanted.clear();
			for (const Expected& each : expected)
			{
				if (Spatial::Overlap(box, each.bounds))
				{
					wanted.push_back(each.gameObject);
				}
			}
			compare();

			const Vector3 point = UniformVector(random, c_sceneHalf);
			const float maxDistance = i % 4 == 0 ? std::numeric_limits<float>::infinity() : Uniform(random, 0.0f, c_maxRadius);
			const char skipped = static_cast<char>('0' + random() % c_filterKinds);
			const auto filter = [&](const GameObject& gameObject) { return gameObject.name.back() % c_filterKinds != skipped % c_filterKinds; };
			GameObject* const nearest = spatial.FindNearest(point, maxDistance, filter);
			GameObject* best = nullptr;
			double bestSquared = 0.0;
			for (const Expected& each : expected)
			{
				const double distanceSquared = DistanceSquared(point, each.bounds);
				if (distanceSquared <= static_cast<double>(maxDistance) * maxDistance && (best == nullptr || distanceSquared < bestSquared) &&
					filter(*each.gameObject))
				{
					best = each.gameObject;
					bestSquared = distanceSquared;
				}
			}
			mismatches += nearest == best ? 0 : 1;
			foundCount += best != nullptr ? 1 : 0;
		}
		Check(mismatches == 0, std::format("{}: {} of {} queries find other game objects than tests of each", when, mismatches,
			3 * c_queries), location);
		Check(foundCount > 0, when + ": the queries find game objects", location);
	}

	void TestQueriesMatchTests()
	{
		constexpr int c_count = 300;
		constexpr int c_rounds = 4;
		constexpr int c_changes = 60;
		std::minstd_rand random(9);
		SpatialWorld scene;
		Level& second = scene.world.AddLevel();
		const std::array<Level*, 2> levels = { &scene.level, &second };
		std::vector<GameObject*> made;
		AddRandomGameObjects(levels, random, c_count, made);
		scene.world.Update(c_step);
		CheckQueries(scene.Index(), scene.world, random, "a random scene");
		std::set<const GameObject*> destroyed;
		for (int round = 0; round < c_rounds; round++)
		{
			for (int change = 0; change < c_changes; change++)
			{
				GameObject* const gameObject = made[random() % made.size()];
				switch (random() % 4)
				{
				case 0:
					gameObject->transform.position = UniformVector(random, c_sceneHalf);
					break;
				case 1:
					gameObject->transform.rotation = RandomRotation(random);
					gameObject->transform.scale = gameObject->transform.scale * 0.5f;
					break;
				case 2:
					gameObject->active = !gameObject->active;
					break;
				default:
					gameObject->Destroy();
					destroyed.insert(gameObject);
					break;
				}
			}
			// Destroying a parent destroys its children.
			std::erase_if(made, [&](GameObject* gameObject)
			{
				for (const Scene::Transform* ancestor = &gameObject->transform; ancestor != nullptr; ancestor = ancestor->GetParent())
				{
					if (destroyed.contains(&ancestor->GetGameObject()))
					{
						return true;
					}
				}
				return false;
			});
			destroyed.clear();
			AddRandomGameObjects(levels, random, c_changes / 2, made);
			scene.world.Update(c_step);
			CheckQueries(scene.Index(), scene.world, random, std::format("the random scene after {} rounds of changes", round + 1));
		}
	}

	void TestNearest()
	{
		SpatialWorld scene;
		Level& level = scene.level;
		GameObject* const left = AddCube(level, "Left", { -5.0f, 0.0f, 0.0f });
		GameObject* const right = AddCube(level, "Right", { 5.0f, 0.0f, 0.0f });
		GameObject* const up = AddCube(level, "Up", { 0.0f, 5.0f, 0.0f });
		GameObject* const point = level.CreateGameObject("Point");
		point->transform.position = { 0.0f, 0.0f, 20.0f };
		GameObject* const around = AddCube(level, "Around", { 0.0f, 0.0f, -20.0f });
		around->transform.scale = { 4.0f, 4.0f, 4.0f };
		GameObject* const inside = AddCube(level, "Inside", { 0.5f, 0.0f, -20.0f });
		scene.world.Update(c_step);
		Spatial::SpatialModule& spatial = scene.Index();
		const auto all = [](const GameObject&) { return true; };
		const Vector3 origin = { 0.0f, 0.0f, 0.0f };

		Check(spatial.FindNearest(origin, 10.0f, all) == left, "of game objects equally near, the first in order is the nearest");
		Check(spatial.FindNearest(origin, 10.0f, [&](const GameObject& gameObject) { return &gameObject != left; }) == right,
			"the filter leaves out game objects");
		Check(spatial.FindNearest(origin, 10.0f, [&](const GameObject& gameObject) { return &gameObject == up; }) == up,
			"the nearest is the one that the filter keeps");
		Check(spatial.FindNearest(origin, 4.5f, all) == left, "a game object at the maximum distance is found");
		Check(spatial.FindNearest(origin, 4.4f, all) == nullptr, "nothing is found beyond the maximum distance");
		Check(spatial.FindNearest(origin, 10.0f, [](const GameObject&) { return false; }) == nullptr, "nothing passes a filter that keeps nothing");
		Check(spatial.FindNearest({ 0.0f, 0.0f, 19.0f }, 1.0f, all) == point, "a game object without bounds is found at its position");
		Check(spatial.FindNearest({ 0.5f, 0.0f, -20.0f }, 0.0f, all) == around,
			"of game objects whose bounds hold the point, at distance 0, the first in order is the nearest");
		Check(spatial.FindNearest({ 0.5f, 0.0f, -20.0f }, 0.0f, [&](const GameObject& gameObject) { return &gameObject == inside; }) == inside,
			"a point inside the bounds is at distance 0");
		Check(spatial.FindNearest(origin, std::numeric_limits<float>::infinity(), [&](const GameObject& gameObject) { return &gameObject == point; }) ==
			point, "an infinite maximum distance reaches every game object");
	}

	// ------------------------------------------------------------------------------------------------------------- Refresh

	// Whether each game object is one of the world, which no deleted one is.
	bool AllAlive(std::span<GameObject* const> found, const World& world)
	{
		std::set<const GameObject*> alive;
		for (const std::unique_ptr<Level>& level : world.GetLevels())
		{
			for (const std::unique_ptr<GameObject>& gameObject : level->GetGameObjects())
			{
				alive.insert(gameObject.get());
			}
		}
		return std::ranges::all_of(found, [&](const GameObject* gameObject) { return alive.contains(gameObject); });
	}

	// Queries the spatial module in its EndUpdate, before that of the spatial module.
	class QueryModule : public Scene::Module
	{
	public:
		explicit QueryModule(World& world) : m_world(world) {}

		void EndUpdate() override
		{
			std::vector<GameObject*> found;
			m_world.GetModule<Spatial::SpatialModule>().FindInBox(c_everywhere, found);
			allAlive = allAlive && AllAlive(found, m_world);
			queries++;
		}

		bool allAlive = true;
		int queries = 0;

	private:
		World& m_world;
	};

	// The bounds hold only what is enabled, from the next refresh, and the game object stays in the queries at its position.
	void TestEnabled()
	{
		SpatialWorld scene(Physics::CreateImpulsePhysicsModule);
		Spatial::SpatialModule& spatial = scene.Index();
		GameObject* const cube = AddCube(scene.level, "Cube", { 0.0f, 0.0f, 0.0f });
		Physics::BoxCollider* const collider = cube->AddComponent<Physics::BoxCollider>();
		collider->size = { 4.0f, 4.0f, 4.0f };
		Scene::MeshRenderer* const renderer = cube->GetComponent<Scene::MeshRenderer>();
		const auto reaches = [&](float x)
		{
			const Vector3 point = { x, 0.0f, 0.0f };
			return Finds(spatial, { point, point }, cube);
		};
		const auto check = [&](bool collides, bool draws, bool atCollider, bool atCube, const std::string& expectation)
		{
			collider->enabled = collides;
			renderer->enabled = draws;
			scene.world.Update(c_step);
			Check(reaches(1.9f) == atCollider && reaches(0.4f) == atCube && Finds(spatial, c_everywhere, cube), expectation);
		};
		check(true, true, true, true, "the bounds hold the collider and the mesh");
		check(false, true, false, true, "the bounds hold only the mesh while the collider is not enabled");
		check(true, false, true, true, "the bounds hold the collider while the mesh is not enabled");
		check(false, false, false, false, "a game object without enabled components has no bounds, but is found at its position");
		check(true, true, true, true, "the bounds hold both again");
	}

	void TestRefresh()
	{
		SpatialWorld scene;
		Level& level = scene.level;
		Spatial::SpatialModule& spatial = scene.Index();
		const auto at = [&](const Vector3& point, const GameObject* gameObject) { return Finds(spatial, { point, point }, gameObject); };
		constexpr Vector3 c_origin = { 0.0f, 0.0f, 0.0f };
		constexpr Vector3 c_movedTo = { 0.0f, 50.0f, 0.0f };
		constexpr Vector3 c_destroyedAt = { 10.0f, 0.0f, 0.0f };
		constexpr Vector3 c_deactivatedAt = { 20.0f, 0.0f, 0.0f };
		constexpr Vector3 c_createdAt = { 30.0f, 0.0f, 0.0f };
		GameObject* const moved = AddCube(level, "Moved", c_origin);
		GameObject* const destroyed = AddCube(level, "Destroyed", c_destroyedAt);
		GameObject* const deactivated = AddCube(level, "Deactivated", c_deactivatedAt);
		Check(spatial.GetGameObjects().size() == 3 && at(c_origin, moved), "a query before the first EndUpdate refreshes first");
		scene.world.Update(c_step);
		Check(spatial.GetGameObjects().size() == 3 && at(c_origin, moved), "EndUpdate refreshes");

		moved->transform.position = c_movedTo;
		destroyed->Destroy();
		deactivated->active = false;
		GameObject* const created = AddCube(level, "Created", c_createdAt);
		Check(at(c_origin, moved) && !at(c_movedTo, moved), "a game object moved since the refresh is where the refresh saw it");
		Check(at(c_destroyedAt, destroyed), "a destroyed game object is found until the world deletes it");
		Check(at(c_deactivatedAt, deactivated), "a game object deactivated since the refresh is found");
		Check(!at(c_createdAt, created), "a game object created since the refresh is not found");
		scene.world.Update(c_step);
		Check(!at(c_origin, moved) && at(c_movedTo, moved), "the next refresh finds the moved game object where it is");
		std::vector<GameObject*> found;
		spatial.FindInBox(c_everywhere, found);
		Check(AllAlive(found, scene.world) && found.size() == 2, "the next refresh drops the deleted game object");
		Check(!at(c_deactivatedAt, deactivated), "the next refresh drops the inactive game object");
		Check(at(c_createdAt, created), "the next refresh finds the created game object");
		deactivated->active = true;
		scene.world.Update(c_step);
		Check(at(c_deactivatedAt, deactivated), "a game object activated again is found from the next refresh");

		// Deletes before the refresh of the frame: OnDestroy in a later pass of the deletes and EndUpdate of a module before the
		// spatial module find no deleted game object.
		World world;
		Level& deleting = world.AddLevel();
		QueryModule* const query = new QueryModule(world);
		world.AddModule(std::unique_ptr<QueryModule>(query));
		world.AddModule(Spatial::CreateSpatialModule(world, BuiltAssets()));
		GameObject* const first = AddCube(deleting, "First", c_origin);
		GameObject* const second = AddCube(deleting, "Second", c_destroyedAt);
		AddCube(deleting, "Kept", c_deactivatedAt);
		Testing::DestroyAction* const firstAction = first->AddComponent<Testing::DestroyAction>();
		Testing::DestroyAction* const secondAction = second->AddComponent<Testing::DestroyAction>();
		world.Update(c_step);
		bool laterPassAlive = false;
		size_t laterPassFound = 0;
		firstAction->onDestroy = [&] { second->Destroy(); };
		secondAction->onDestroy = [&]
		{
			std::vector<GameObject*> inPass;
			world.GetModule<Spatial::SpatialModule>().FindInBox(c_everywhere, inPass);
			laterPassAlive = AllAlive(inPass, world);
			laterPassFound = inPass.size();
		};
		first->Destroy();
		world.Update(c_step);
		Check(laterPassAlive && laterPassFound == 2, std::format("OnDestroy after the first game object is deleted finds the {} others, "
			"not the deleted one", laterPassFound));
		Check(query->allAlive && query->queries == 2, "EndUpdate of a module before the spatial module finds no deleted game object");
		world.GetModule<Spatial::SpatialModule>().FindInBox(c_everywhere, found);
		Check(AllAlive(found, world) && found.size() == 1, "after the frame only the kept game object is found");

		// A refresh that throws leaves nothing for the next query, which refreshes again.
		SpatialWorld failing;
		GameObject* const broken = AddCube(failing.level, "Broken", c_origin);
		broken->GetComponent<Scene::MeshRenderer>()->mesh = "Meshes/Missing.mesh";
		CheckThrows<std::runtime_error>([&] { failing.world.Update(c_step); }, "Missing.mesh", "a mesh file that is missing");
		CheckThrows<std::runtime_error>([&] { failing.Index().FindInBox(c_everywhere, found); }, "Missing.mesh",
			"a query after a refresh that threw refreshes again");
		broken->GetComponent<Scene::MeshRenderer>()->mesh.clear();
		failing.Index().FindInBox(c_everywhere, found);
		Check(found == std::vector<GameObject*>{ broken }, "once the mesh is fixed a query refreshes and finds the game object");
	}

	// GetBounds has the box of each of GetGameObjects at its place, also after the world deleted some since the refresh.
	void TestBoundsInOrder()
	{
		constexpr double c_slack = 2e-5;	// Twice the part of their distance from the origin by which bounds reach further.
		constexpr int c_objects = 200;
		SpatialWorld scene;
		std::minstd_rand random(1);
		std::vector<GameObject*> made;
		Level* const levels[] = { &scene.level, &scene.world.AddLevel() };
		AddRandomGameObjects(levels, random, c_objects, made);
		Spatial::SpatialModule& spatial = scene.Index();
		const auto check = [&](const char* when)
		{
			const std::span<const Bounds> bounds = spatial.GetBounds();
			const std::vector<Expected> expected = ExpectedGameObjects(scene.world);
			bool same = bounds.size() == expected.size() && spatial.GetGameObjects().size() == expected.size();
			for (size_t i = 0; same && i < expected.size(); i++)
			{
				const auto fits = [&](float low, float high, float expectedLow, float expectedHigh)
				{
					const double slack = c_slack * std::max(std::abs(double{ expectedLow }), std::abs(double{ expectedHigh }));
					return low <= expectedLow + slack && low >= expectedLow - slack && high >= expectedHigh - slack && high <= expectedHigh + slack;
				};
				const Bounds& wanted = expected[i].bounds;
				same = fits(bounds[i].min.x, bounds[i].max.x, wanted.min.x, wanted.max.x) && fits(bounds[i].min.y, bounds[i].max.y, wanted.min.y, wanted.max.y) &&
					fits(bounds[i].min.z, bounds[i].max.z, wanted.min.z, wanted.max.z);
			}
			Check(same, std::format("{}: the bounds are those of the game objects in order", when));
		};
		scene.world.Update(c_step);
		check("after a refresh");

		// The second pass of the deletes calls OnDestroy of `second` when the world no longer has `first`, before EndUpdate refreshes.
		GameObject* const first = AddCube(scene.level, "First", {});
		GameObject* const second = AddCube(scene.level, "Second", {});
		Testing::DestroyAction* const firstAction = first->AddComponent<Testing::DestroyAction>();
		Testing::DestroyAction* const secondAction = second->AddComponent<Testing::DestroyAction>();
		scene.world.Update(c_step);
		firstAction->onDestroy = [&] { second->Destroy(); };
		secondAction->onDestroy = [&]
		{
			// Alone, so that nothing else of the module refreshes first.
			const size_t count = spatial.GetBounds().size();
			Check(count == ExpectedGameObjects(scene.world).size(), "after deletes and before the next refresh the bounds lose the deleted game object");
			check("after deletes and before the next refresh");
		};
		first->Destroy();
		scene.world.Update(c_step);
		check("after the deletes");
	}

	// The index of the game object in GetGameObjects, or the count if it is not there.
	uint32_t IndexOf(Spatial::SpatialModule& spatial, const GameObject* gameObject)
	{
		const std::span<GameObject* const> gameObjects = spatial.GetGameObjects();
		return static_cast<uint32_t>(std::ranges::find(gameObjects, gameObject) - gameObjects.begin());
	}

	bool Near(const Bounds& actual, const Bounds& expected, float tolerance)
	{
		for (int axis = 0; axis < c_axes; axis++)
		{
			if (!(std::abs(Axis(actual.min, axis) - Axis(expected.min, axis)) <= tolerance &&
				std::abs(Axis(actual.max, axis) - Axis(expected.max, axis)) <= tolerance))
			{
				return false;
			}
		}
		return true;
	}

	// With a MeshInstances, the mesh and the collider are at each object: the bounds of the game object hold all of them, and
	// GetInstanceBounds gives those of the mesh at each object.
	void TestInstanceBounds()
	{
		constexpr float c_tolerance = 1e-3f;
		const Math::Quaternion noTurn = { 0.0f, 0.0f, 0.0f, 1.0f };
		SpatialWorld scene(Physics::CreateImpulsePhysicsModule);
		Spatial::SpatialModule& spatial = scene.Index();
		GameObject* const rocks = Place(scene.level, "Rocks", { 10.0f, 0.0f, 0.0f }, Math::QuaternionFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 0.6f),
			{ 2.0f, 2.0f, 2.0f });
		rocks->AddComponent<Scene::MeshRenderer>()->mesh = c_rockMesh;
		// The second MeshRenderer is at the objects too, but GetInstanceBounds gives those of the first.
		rocks->AddComponent<Scene::MeshRenderer>();
		Scene::MeshInstances* const rockObjects = rocks->AddComponent<Scene::MeshInstances>();
		rockObjects->positions = { { 1.0f, 0.0f, 0.0f }, { -3.0f, 2.0f, 1.0f } };
		rockObjects->rotations = { noTurn, Math::QuaternionFromAxisAngle({ -0.5f, 0.3f, 1.0f }, 1.9f) };
		rockObjects->scales = { { 1.0f, 1.0f, 1.0f }, { 0.5f, 1.0f, -2.0f } };
		// Cubes at y = 5 and -5 from the game object, in boxes of 3 m.
		GameObject* const cubes = AddCube(scene.level, "Cubes", { -10.0f, 0.0f, 0.0f });
		cubes->AddComponent<Physics::BoxCollider>()->size = { 3.0f, 3.0f, 3.0f };
		Scene::MeshInstances* const cubeObjects = cubes->AddComponent<Scene::MeshInstances>();
		cubeObjects->positions = { { 0.0f, 5.0f, 0.0f }, { 0.0f, -5.0f, 0.0f } };
		cubeObjects->rotations = { noTurn, noTurn };
		cubeObjects->scales = { { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } };
		GameObject* const none = AddCube(scene.level, "None", { 0.0f, 0.0f, 20.0f });
		none->AddComponent<Scene::MeshInstances>();
		GameObject* const plain = AddCube(scene.level, "Plain", { 0.0f, 0.0f, -20.0f });
		scene.world.Update(c_step);

		const Math::Matrix4x4 rocksMatrix = rocks->transform.GetWorldMatrix();
		const Bounds rockBounds = MeshBounds(c_rockMesh);
		const uint32_t rocksIndex = IndexOf(spatial, rocks);
		const std::span<const Bounds> perRock = spatial.GetInstanceBounds(rocksIndex);
		std::optional<Bounds> all;
		bool same = perRock.size() == 2;
		for (uint32_t i = 0; same && i < 2; i++)
		{
			const Math::Matrix4x4 matrix = rockObjects->GetLocalMatrix(i) * rocksMatrix;
			const Bounds expected = TransformedBox(rockBounds, matrix);
			same = Near(perRock[i], expected, c_tolerance);
			const Bounds both = Spatial::Union(expected, TransformedBox({ { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } }, matrix));
			all = all ? Spatial::Union(*all, both) : both;
		}
		Check(same, "the bounds of the mesh at each object");
		if (all)
		{
			CheckBounds(spatial, rocks, *all, c_tolerance, "a mesh and a cube at objects");
			Check(Finds(spatial, Grown({ perRock[1].min, perRock[1].min }, c_tolerance), rocks), "a box at the second object finds the game object");
		}

		const std::span<const Bounds> perCube = spatial.GetInstanceBounds(IndexOf(spatial, cubes));
		Check(perCube.size() == 2 && Near(perCube[0], { { -10.5f, 4.5f, -0.5f }, { -9.5f, 5.5f, 0.5f } }, c_tolerance) &&
			Near(perCube[1], { { -10.5f, -5.5f, -0.5f }, { -9.5f, -4.5f, 0.5f } }, c_tolerance), "the bounds of the cube at each object");
		CheckBounds(spatial, cubes, { { -11.5f, -6.5f, -1.5f }, { -8.5f, 6.5f, 1.5f } }, c_tolerance, "boxes at objects");
		Check(spatial.GetInstanceBounds(IndexOf(spatial, none)).empty() && spatial.GetInstanceBounds(IndexOf(spatial, plain)).empty(),
			"no bounds of objects without objects or without a MeshInstances");
		CheckBounds(spatial, none, { { 0.0f, 0.0f, 20.0f }, { 0.0f, 0.0f, 20.0f } }, c_tolerance,
			"a game object without objects is the point at its position");

		cubes->transform.position = { -10.0f, 0.0f, 30.0f };
		scene.world.Update(c_step);
		CheckBounds(spatial, cubes, { { -11.5f, -6.5f, 28.5f }, { -8.5f, 6.5f, 31.5f } }, c_tolerance, "boxes at objects after a move");

		SpatialWorld uneven;
		Scene::MeshInstances* const unevenObjects = AddCube(uneven.level, "Uneven", {})->AddComponent<Scene::MeshInstances>();
		unevenObjects->positions = { {} };
		bool threw = false;
		try
		{
			uneven.world.Update(c_step);
		}
		catch (const std::logic_error& error)
		{
			threw = std::string_view(error.what()).find("has 1 positions, 0 rotations and 0 scales") != std::string_view::npos;
		}
		Check(threw, "arrays of other lengths throw when the module computes the bounds");
	}

	// The same scene with the null graphics module finds the same game objects as without a graphics module.
	void TestNullGraphics()
	{
		constexpr int c_count = 200;
		constexpr int c_queries = 50;
		const auto run = [&](bool nullGraphics)
		{
			std::minstd_rand random(13);
			SpatialWorld scene(nullptr, nullGraphics);
			const std::array<Level*, 1> levels = { &scene.level };
			std::vector<GameObject*> made;
			AddRandomGameObjects(levels, random, c_count, made);
			scene.world.Update(c_step);
			std::vector<std::string> names;
			std::vector<GameObject*> found;
			for (int i = 0; i < c_queries; i++)
			{
				const Vector3 corner = UniformVector(random, c_sceneHalf);
				scene.Index().FindInBox({ corner, corner + Vector3{ 20.0f, 20.0f, 20.0f } }, found);
				std::ranges::transform(found, std::back_inserter(names), &GameObject::name);
				names.push_back("|");
			}
			return names;
		};
		const std::vector<std::string> without = run(false);
		Check(without.size() > c_queries, "the queries without a graphics module find game objects");
		Check(run(true) == without, "the null graphics module finds the same game objects in the same order");
	}

	// The light limits of a graphics module: the least and the most, and one above the most of each kind, which changes nothing.
	void TestLightLimits()
	{
		using Scene::LightLimits;
		const std::unique_ptr<Scene::Module> module = CustomEngine::CreateNullGraphicsModule(nullptr, 1, {}, {});
		CustomEngine::GraphicsModule& graphics = dynamic_cast<CustomEngine::GraphicsModule&>(*module);
		Check(graphics.GetLightLimits() == LightLimits{ .directional = 4, .point = 16, .spot = 16, .shadowSpot = 8 }, "the limits at first");

		// 32 MiB of lights of 32, 32 and 64 bytes, and 256 slices less the 6 faces of the point light.
		constexpr LightLimits c_most = { .directional = 1u << 20, .point = 1u << 20, .spot = 1u << 19, .shadowSpot = 250 };
		for (const LightLimits& limits : { c_most, LightLimits{ 0, 0, 0, 0 }, LightLimits{ .spot = 1, .shadowSpot = 2 } })
		{
			graphics.SetLightLimits(limits);
			Check(graphics.GetLightLimits() == limits, std::format("the limits {}, {}, {} and {} are kept", limits.directional, limits.point,
				limits.spot, limits.shadowSpot));
		}

		const LightLimits before = graphics.GetLightLimits();
		const auto rejects = [&](uint32_t LightLimits::* limit, uint32_t value, const std::string& part)
		{
			LightLimits limits;
			limits.*limit = value;
			CheckThrows<std::invalid_argument>([&] { graphics.SetLightLimits(limits); }, part, "a limit above the most");
			Check(graphics.GetLightLimits() == before, "a rejected limit keeps the limits before");
		};
		// The bytes of 2^27 and 2^26 lights are 0 in 32 bits.
		for (const uint32_t value : { c_most.directional + 1, 1u << 27, UINT32_MAX })
		{
			rejects(&LightLimits::directional, value, std::format("{} directional lights is above 1048576", value));
			rejects(&LightLimits::point, value, std::format("{} point lights is above 1048576", value));
		}
		for (const uint32_t value : { c_most.spot + 1, 1u << 26, UINT32_MAX })
		{
			rejects(&LightLimits::spot, value, std::format("{} spot lights is above 524288", value));
		}
		for (const uint32_t value : { c_most.shadowSpot + 1, UINT32_MAX - 5, UINT32_MAX })
		{
			rejects(&LightLimits::shadowSpot, value, std::format("{} spot lights that cast shadows is above 250", value));
		}
	}

	void TestArgumentChecks()
	{
		SpatialWorld scene;
		AddCube(scene.level, "Cube", { 100.0f, 0.0f, 0.0f });
		scene.world.Update(c_step);
		Spatial::SpatialModule& spatial = scene.Index();
		std::vector<GameObject*> found;
		const float nan = std::numeric_limits<float>::quiet_NaN();
		const float infinity = std::numeric_limits<float>::infinity();
		const auto all = [](const GameObject&) { return true; };
		CheckThrows<std::invalid_argument>([&] { spatial.FindInSphere({ nan, 0.0f, 0.0f }, 1.0f, found); }, "not finite",
			"a sphere with a NaN center");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInSphere({ 0.0f, infinity, 0.0f }, 1.0f, found); }, "not finite",
			"a sphere with an infinite center");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInSphere({ 0.0f, 0.0f, 0.0f }, -1.0f, found); }, "radius",
			"a sphere with a negative radius");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInSphere({ 0.0f, 0.0f, 0.0f }, nan, found); }, "radius",
			"a sphere with a NaN radius");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInSphere({ 0.0f, 0.0f, 0.0f }, infinity, found); }, "radius",
			"a sphere with an infinite radius");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInBox({ { nan, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } }, found); }, "not finite",
			"a box with a NaN corner");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInBox({ { 0.0f, 0.0f, 0.0f }, { 1.0f, infinity, 1.0f } }, found); }, "not finite",
			"a box with an infinite corner");
		CheckThrows<std::invalid_argument>([&] { spatial.FindInBox({ { 0.0f, 2.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } }, found); }, "min above its max",
			"a box whose min is above its max");
		CheckThrows<std::invalid_argument>([&] { spatial.FindNearest({ 0.0f, 0.0f, nan }, 1.0f, all); }, "not finite", "a NaN point");
		CheckThrows<std::invalid_argument>([&] { spatial.FindNearest({ 0.0f, 0.0f, 0.0f }, -1.0f, all); }, "maximum distance",
			"a negative maximum distance");
		CheckThrows<std::invalid_argument>([&] { spatial.FindNearest({ 0.0f, 0.0f, 0.0f }, nan, all); }, "maximum distance",
			"a NaN maximum distance");
		CheckThrows<std::invalid_argument>([&] { spatial.FindNearest({ 0.0f, 0.0f, 0.0f }, 1.0f, {}); }, "empty filter", "an empty filter");

		found.push_back(nullptr);
		spatial.FindInSphere({ 100.0f, 0.0f, 0.0f }, 0.0f, found);
		Check(found.size() == 1 && found[0]->name == "Cube", "a sphere of radius 0 finds the bounds that hold its center, replacing the list");
		spatial.FindInBox({ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } }, found);
		Check(found.empty(), "a query that finds nothing empties the list");
	}

	// ------------------------------------------------------------------------------------------------------------- Frustums

	constexpr int c_clipPlanes = 6;

	// How far inside each bound of the clip space of the view-projection matrix the point lies, negative outside it: w + x, w - x,
	// w + y, w - y, depth, w - depth.
	std::array<float, c_clipPlanes> ClipDistances(const Vector3& point, const Math::Matrix4x4& viewProjection)
	{
		std::array<float, 4> clip;
		for (int column = 0; column < 4; column++)
		{
			clip[column] = point.x * viewProjection.m[0][column] + point.y * viewProjection.m[1][column] + point.z * viewProjection.m[2][column] +
				viewProjection.m[3][column];
		}
		const float w = clip[3];
		return { w + clip[0], w - clip[0], w + clip[1], w - clip[1], clip[2], w - clip[2] };
	}

	bool InClipSpace(const Vector3& point, const Math::Matrix4x4& viewProjection)
	{
		return std::ranges::all_of(ClipDistances(point, viewProjection), [](float distance) { return distance >= 0.0f; });
	}

	// Random perspective and orthographic views of random cubes: every cube with a point that the view sees is found, and none
	// whose bounds lie wholly beyond one of the bounds of the clip space.
	void TestFrustums()
	{
		constexpr int c_count = 400;
		constexpr int c_views = 80;
		constexpr int c_samples = 24;
		std::minstd_rand random(11);
		SpatialWorld scene;
		const std::array<Level*, 1> levels = { &scene.level };
		std::vector<GameObject*> made;
		AddRandomGameObjects(levels, random, c_count, made);
		scene.world.Update(c_step);
		Spatial::SpatialModule& spatial = scene.Index();
		const std::span<GameObject* const> gameObjects = spatial.GetGameObjects();

		int missed = 0;
		std::array<int, c_clipPlanes> keptBeyond = {};
		size_t foundCount = 0;
		size_t seenCount = 0;
		std::vector<uint32_t> indices;
		for (int view = 0; view < c_views; view++)
		{
			const Scene::Camera camera = { UniformVector(random, c_sceneHalf), RandomRotation(random), Uniform(random, 0.3f, 2.5f),
				Uniform(random, 0.05f, 2.0f), 0.0f };
			const float farZ = camera.nearZ + Uniform(random, 5.0f, 120.0f);
			Math::Matrix4x4 projection;
			if (view % 3 == 0)
			{
				const float halfWidth = Uniform(random, 1.0f, 30.0f);
				const float halfHeight = Uniform(random, 1.0f, 30.0f);
				const float shift = Uniform(random, -5.0f, 5.0f);
				projection = Math::OrthographicOffCenterRH(shift - halfWidth, shift + halfWidth, -halfHeight, halfHeight,
					Uniform(random, -30.0f, 1.0f), farZ);
			}
			else
			{
				projection = Math::PerspectiveFovRH(camera.fovAngleY, Uniform(random, 0.5f, 2.5f), camera.nearZ, farZ);
			}
			const Math::Matrix4x4 viewProjection = Scene::ViewMatrix(camera) * projection;
			spatial.FindInFrustum(Spatial::ToFrustum(viewProjection), indices);
			foundCount += indices.size();
			for (uint32_t index = 0; index < gameObjects.size(); index++)
			{
				GameObject& gameObject = *gameObjects[index];
				const bool found = std::ranges::binary_search(indices, index);
				const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
				const bool cube = gameObject.GetComponent<Scene::MeshRenderer>() != nullptr;
				const Bounds local = cube ? c_unitCube : Bounds{};
				bool seen = false;
				for (int sample = 0; sample < c_boxCorners + c_samples && !seen; sample++)
				{
					// The corners, then points on and in the cube.
					const Vector3 corner = { (sample & 1) != 0 ? local.max.x : local.min.x, (sample & 2) != 0 ? local.max.y : local.min.y,
						(sample & 4) != 0 ? local.max.z : local.min.z };
					const Vector3 inside = { Uniform(random, local.min.x, local.max.x), Uniform(random, local.min.y, local.max.y),
						Uniform(random, local.min.z, local.max.z) };
					seen = InClipSpace(Math::TransformPoint(sample < c_boxCorners ? corner : inside, world), viewProjection);
				}
				seenCount += seen ? 1 : 0;
				missed += seen && !found ? 1 : 0;
				const Bounds bounds = TransformedBox(local, world);
				std::array<bool, c_clipPlanes> beyond;
				beyond.fill(true);
				for (int corner = 0; corner < c_boxCorners; corner++)
				{
					const std::array<float, c_clipPlanes> distances = ClipDistances({ (corner & 1) != 0 ? bounds.max.x : bounds.min.x,
						(corner & 2) != 0 ? bounds.max.y : bounds.min.y, (corner & 4) != 0 ? bounds.max.z : bounds.min.z }, viewProjection);
					for (int plane = 0; plane < c_clipPlanes; plane++)
					{
						beyond[plane] = beyond[plane] && distances[plane] < 0.0f;
					}
				}
				for (int plane = 0; plane < c_clipPlanes; plane++)
				{
					keptBeyond[plane] += beyond[plane] && found ? 1 : 0;
				}
			}
		}
		Check(missed == 0, std::format("{} game objects that a view sees are left out", missed));
		Check(keptBeyond == std::array<int, c_clipPlanes>{}, std::format("game objects wholly beyond the bounds of the clip space are kept: "
			"{} beyond -x, {} beyond +x, {} beyond -y, {} beyond +y, {} before the near plane, {} beyond the far plane", keptBeyond[0],
			keptBeyond[1], keptBeyond[2], keptBeyond[3], keptBeyond[4], keptBeyond[5]));
		Check(seenCount > 0 && foundCount < static_cast<size_t>(c_views) * gameObjects.size() / 2,
			std::format("the views see {} game objects and keep {} of {}", seenCount, foundCount, static_cast<size_t>(c_views) * gameObjects.size()));
	}
}

int main()
{
	try
	{
		TestOctree();
		TestComponentBounds();
		TestSkinnedBounds();
		TestQueriesMatchTests();
		TestNearest();
		TestRefresh();
		TestEnabled();
		TestBoundsInOrder();
		TestInstanceBounds();
		TestNullGraphics();
		TestLightLimits();
		TestArgumentChecks();
		TestFrustums();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
