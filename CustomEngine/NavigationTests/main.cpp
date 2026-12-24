// Tests the nav mesh: a flat floor, a box obstacle, slopes, stairs, low obstacles, low ceilings, separate floors, a turned floor, a
// sphere, triangles, a bridge, the funnel at corners, fields of obstacles, random scenes, points off the mesh, an empty mesh, exclusions, the time to
// build a large mesh, invalid settings and shapes, the limits and determinism. Every mesh is checked to be convex polygons whose neighbors share their edges, and every path to
// start and end at its points, turn at distinct points and lie on the mesh. Prints every failed check and returns 1 if there is
// one.

#include "..\Plugins\AI\NavMesh.h"

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using Math::Vector3;
	using Navigation::Box;
	using Navigation::Exclusion;
	using Navigation::NavMesh;
	using Navigation::Settings;
	using Navigation::Sphere;
	using Navigation::Triangle;
	using Path = std::vector<Vector3>;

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

	// Written so that NaN fails.
	void CheckNear(const std::string& name, double actual, double expected, double tolerance,
		const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(std::abs(actual - expected) <= tolerance))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g instead of %.9g, off by %.3g with %.3g allowed\n", location.line(), name.c_str(),
				actual, expected, std::abs(actual - expected), tolerance);
		}
	}

	void CheckAtLeast(const std::string& name, double actual, double limit, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(actual >= limit))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g, which is below %.9g\n", location.line(), name.c_str(), actual, limit);
		}
	}

	void CheckAtMost(const std::string& name, double actual, double limit, const std::source_location& location = std::source_location::current())
	{
		g_checks++;
		if (!(actual <= limit))
		{
			g_failures++;
			std::printf("FAILED line %u: %s is %.9g, which is above %.9g\n", location.line(), name.c_str(), actual, limit);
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

	// 5 cm columns, 1 cm cells, an agent 10 cm wide (2 columns) and 30 cm tall, 5.5 cm steps (5 cells), 40 degrees.
	constexpr Settings c_settings = { 0.05f, 0.01f, 0.1f, 0.3f, 0.055f, 40.0f };
	constexpr float c_cell = 0.05f;
	constexpr float c_cellHeight = 0.01f;
	constexpr float c_radius = 0.1f;

	// Heights come from whole cells, rounded up, so the mesh can lie up to a cell above a surface.
	constexpr double c_heightTolerance = 1.5 * c_cellHeight;

	// A contour strays up to a column from the cells it outlines, and erosion counts from the center of the edge cell.
	constexpr double c_edgeTolerance = 1.5 * c_cell;

	constexpr Math::Quaternion c_identity = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr Vector3 c_up = { 0.0f, 1.0f, 0.0f };

	// The floor of most tests: 4 m by 2 m with its top at y = 0.
	constexpr Vector3 c_floorLow = { -2.0f, -0.1f, -1.0f };
	constexpr Vector3 c_floorHigh = { 2.0f, 0.0f, 1.0f };

	Box MakeBox(const char* name, const Vector3& low, const Vector3& high)
	{
		return { (low + high) * 0.5f, c_identity, (high - low) * 0.5f, name };
	}

	// A slab whose top goes from (x0, 0) up to (x1, height) along x, reaching a little past both ends, and halfWidth along z.
	Box MakeRamp(const char* name, float x0, float x1, float height, float halfWidth)
	{
		constexpr float thickness = 0.02f;
		constexpr float overlap = 0.02f;
		const float angle = std::atan2(height, x1 - x0);
		const float length = std::sqrt((x1 - x0) * (x1 - x0) + height * height);
		const Math::Quaternion rotation = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, angle);
		const Vector3 normal = Math::Rotate(c_up, rotation);
		const Vector3 topCenter = { (x0 + x1) * 0.5f, height * 0.5f, 0.0f };
		return { topCenter - normal * (thickness * 0.5f), rotation, { length * 0.5f + overlap, thickness * 0.5f, halfWidth }, name };
	}

	float DistanceXZ(const Vector3& a, const Vector3& b)
	{
		return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
	}

	float PathLength(const Path& path)
	{
		float length = 0.0f;
		for (size_t i = 1; i < path.size(); i++)
		{
			length += DistanceXZ(path[i - 1], path[i]);
		}
		return length;
	}

	// The smallest horizontal distance from the path to the point, sampled every millimeter.
	template <typename TDistance>
	float MinDistanceAlong(const Path& path, TDistance distanceTo)
	{
		constexpr float c_step = 0.001f;
		float smallest = FLT_MAX;
		for (size_t i = 1; i < path.size(); i++)
		{
			const int steps = std::max(1, static_cast<int>(DistanceXZ(path[i - 1], path[i]) / c_step));
			for (int step = 0; step <= steps; step++)
			{
				smallest = std::min(smallest, distanceTo(Math::Lerp(path[i - 1], path[i], static_cast<float>(step) / static_cast<float>(steps))));
			}
		}
		return smallest;
	}

	float DistanceToRectangle(const Vector3& point, const Vector3& low, const Vector3& high)
	{
		const float dx = std::max({ low.x - point.x, 0.0f, point.x - high.x });
		const float dz = std::max({ low.z - point.z, 0.0f, point.z - high.z });
		return std::sqrt(dx * dx + dz * dz);
	}

	// Seen from above, x to the right and z down: the vertices of a polygon go counterclockwise in (x, z) with z up.
	float Cross(const Vector3& a, const Vector3& b, const Vector3& c)
	{
		return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
	}

	bool SameXZ(const Vector3& a, const Vector3& b)
	{
		return a.x == b.x && a.z == b.z;
	}

	std::optional<size_t> FindPolygonContaining(const NavMesh& mesh, const Vector3& point)
	{
		for (size_t polygon = 0; polygon < mesh.GetPolygonCount(); polygon++)
		{
			const std::span<const Vector3> vertices = mesh.GetPolygonVertices(polygon);
			bool inside = true;
			for (size_t i = 0; i < vertices.size(); i++)
			{
				inside = inside && Cross(vertices[i], vertices[(i + 1) % vertices.size()], point) > 0.0f;
			}
			if (inside)
			{
				return polygon;
			}
		}
		return std::nullopt;
	}

	// Polygons are convex, wind one way, have 3 to c_maxPolygonVertices vertices, and each neighbor has the same edge the other way
	// round with this polygon across it.
	void CheckMesh(const NavMesh& mesh, const std::string& scene)
	{
		for (size_t polygon = 0; polygon < mesh.GetPolygonCount(); polygon++)
		{
			const std::span<const Vector3> vertices = mesh.GetPolygonVertices(polygon);
			const std::span<const int32_t> neighbors = mesh.GetPolygonNeighbors(polygon);
			const size_t count = vertices.size();
			Check(count >= 3 && count <= Navigation::c_maxPolygonVertices, std::format("{}: polygon {} has {} vertices", scene, polygon, count));
			float area = 0.0f;
			for (size_t i = 0; i < count; i++)
			{
				const Vector3& a = vertices[i];
				const Vector3& b = vertices[(i + 1) % count];
				const Vector3& c = vertices[(i + 2) % count];
				area += a.x * b.z - b.x * a.z;
				// Collinear vertices are allowed; float rounding of their grid positions can turn them by a hair either way.
				constexpr float c_collinearTolerance = 1e-5f;
				Check(Cross(a, b, c) >= -c_collinearTolerance * DistanceXZ(a, b) * DistanceXZ(b, c),
					std::format("{}: polygon {} turns right at vertex {}", scene, polygon, (i + 1) % count));
				const int32_t neighbor = neighbors[i];
				if (neighbor < 0)
				{
					continue;
				}
				const std::span<const Vector3> other = mesh.GetPolygonVertices(static_cast<size_t>(neighbor));
				const std::span<const int32_t> otherNeighbors = mesh.GetPolygonNeighbors(static_cast<size_t>(neighbor));
				bool back = false;
				for (size_t j = 0; j < other.size(); j++)
				{
					back = back || (otherNeighbors[j] == static_cast<int32_t>(polygon) && SameXZ(other[j], b) && SameXZ(other[(j + 1) % other.size()], a));
				}
				Check(back, std::format("{}: polygon {} edge {} has neighbor {}, which does not share it back", scene, polygon, i, neighbor));
			}
			Check(area > 0.0f, std::format("{}: polygon {} has the area {}", scene, polygon, area));
		}
	}

	// The point is on the mesh: the nearest point of the mesh is the point itself.
	void CheckOnMesh(const NavMesh& mesh, const Vector3& point, const std::string& what)
	{
		constexpr float c_search = 0.001f;
		constexpr double c_onMesh = 1e-5;
		const std::optional<Vector3> nearest = mesh.FindNearestPoint(point, { c_search, c_search, c_search });
		Check(nearest.has_value(), std::format("{}: ({}, {}, {}) is on the mesh", what, point.x, point.y, point.z));
		if (nearest)
		{
			CheckNear(what + ": distance to the mesh", Math::Length(*nearest - point), 0.0, c_onMesh);
		}
	}

	// The path from FindPath, checked to start and end at the points on the mesh nearest to them, to turn at distinct points and to
	// lie on the mesh. Start and end at one place make a path of one point.
	std::optional<Path> FindCheckedPath(const NavMesh& mesh, const Vector3& start, const Vector3& end, const std::string& what)
	{
		const std::optional<Path> path = mesh.FindPath(start, end);
		if (!path)
		{
			return path;
		}
		Check(path->size() >= (SameXZ(start, end) ? 1u : 2u), std::format("{}: the path has {} points", what, path->size()));
		CheckNear(what + ": start x", path->front().x, start.x, c_edgeTolerance);
		CheckNear(what + ": start z", path->front().z, start.z, c_edgeTolerance);
		CheckNear(what + ": end x", path->back().x, end.x, c_edgeTolerance);
		CheckNear(what + ": end z", path->back().z, end.z, c_edgeTolerance);
		for (size_t i = 0; i < path->size(); i++)
		{
			CheckOnMesh(mesh, (*path)[i], std::format("{}: point {}", what, i));
			if (i > 0)
			{
				Check(!SameXZ((*path)[i - 1], (*path)[i]), std::format("{}: points {} and {} differ", what, i - 1, i));
			}
		}
		return path;
	}

	void TestFlatFloor()
	{
		const Box floor = MakeBox("Floor", c_floorLow, c_floorHigh);
		const NavMesh mesh(c_settings, { &floor, 1 }, {}, {});
		CheckMesh(mesh, "flat floor");
		Check(mesh.GetPolygonCount() == 1, std::format("a rectangular floor makes {} polygons instead of 1", mesh.GetPolygonCount()));

		const std::optional<Vector3> center = mesh.FindNearestPoint({ 0.3f, 0.0f, -0.2f }, { 0.1f, 0.1f, 0.1f });
		Check(center.has_value(), "the middle of the floor is on the mesh");
		if (center)
		{
			CheckNear("height of the floor", center->y, 0.0, c_heightTolerance);
			CheckNear("x on the floor", center->x, 0.3f, 0.0);
		}

		// A ledge cell is not walkable and erosion keeps the agent radius from it.
		const std::optional<Vector3> edge = mesh.FindNearestPoint({ 2.0f, 0.0f, 0.0f }, { 0.5f, 0.1f, 0.1f });
		Check(edge.has_value(), "the mesh is near the edge of the floor");
		if (edge)
		{
			CheckNear("distance of the mesh from the edge", 2.0 - edge->x, c_radius + c_cell, c_edgeTolerance);
		}
		Check(!mesh.FindNearestPoint({ 1.95f, 0.0f, 0.0f }, { 0.01f, 0.1f, 0.01f }), "within the radius of the edge is off the mesh");
		Check(!mesh.FindNearestPoint({ 0.0f, 0.5f, 0.0f }, { 0.1f, 0.1f, 0.1f }), "half a meter above the floor is off the mesh");

		const std::optional<Path> path = FindCheckedPath(mesh, { -1.5f, 0.0f, -0.5f }, { 1.5f, 0.0f, 0.5f }, "across the floor");
		Check(path.has_value() && path->size() == 2, "a path across an open floor is straight");
		const std::optional<Path> stay = FindCheckedPath(mesh, { 0.5f, 0.0f, 0.5f }, { 0.5f, 0.0f, 0.5f }, "to where it starts");
		Check(stay.has_value() && stay->size() == 1, "a path to where it starts is one point");
	}

	void TestBoxObstacle()
	{
		constexpr Vector3 obstacleLow = { -0.25f, 0.0f, -0.25f };
		constexpr Vector3 obstacleHigh = { 0.25f, 0.5f, 0.25f };
		const Box boxes[] = { MakeBox("Floor", c_floorLow, c_floorHigh), MakeBox("Obstacle", obstacleLow, obstacleHigh) };
		const NavMesh mesh(c_settings, boxes, {}, {});
		CheckMesh(mesh, "box obstacle");

		const std::optional<Vector3> beside = mesh.FindNearestPoint({ 0.3f, 0.0f, 0.0f }, { 0.5f, 0.1f, 0.01f });
		Check(beside.has_value(), "the mesh is beside the obstacle");
		if (beside)
		{
			CheckNear("gap between the obstacle and the mesh", beside->x - obstacleHigh.x, c_radius, c_edgeTolerance);
		}
		Check(!mesh.FindNearestPoint({ 0.27f, 0.0f, 0.0f }, { 0.01f, 0.1f, 0.01f }), "within the radius of the obstacle is off the mesh");

		// The top is 50 cm wide: without its ledge cells and the radius, 20 cm of it is walkable, but no step leads up to it.
		const std::optional<Vector3> top = mesh.FindNearestPoint({ 0.0f, 0.5f, 0.0f }, { 0.01f, 0.1f, 0.01f });
		Check(top.has_value(), "the middle of the top of the obstacle is on the mesh");
		if (top)
		{
			CheckNear("height of the top of the obstacle", top->y, obstacleHigh.y, c_heightTolerance);
		}
		Check(!mesh.FindNearestPoint({ 0.2f, 0.5f, 0.0f }, { 0.01f, 0.1f, 0.01f }), "within the radius of the edge of the top is off the mesh");
		Check(!mesh.FindPath({ -1.0f, 0.0f, 0.0f }, { 0.0f, 0.5f, 0.0f }).has_value(), "no path leads onto the obstacle");

		// Past both sides of the obstacle in both directions, so that the path turns left and right.
		for (const float side : { 1.0f, -1.0f })
		{
			for (const float direction : { 1.0f, -1.0f })
			{
				const Vector3 start = { -direction, 0.0f, 0.1f * side };
				const Vector3 end = { direction, 0.0f, 0.1f * side };
				const std::string what = std::format("around the obstacle from ({}, {})", start.x, start.z);
				const std::optional<Path> path = FindCheckedPath(mesh, start, end, what);
				Check(path.has_value(), what + ": there is a path");
				if (!path)
				{
					continue;
				}
				Check(path->size() >= 3, std::format("{}: the path turns: {} points", what, path->size()));
				const float clearance = MinDistanceAlong(*path, [&](const Vector3& point) { return DistanceToRectangle(point, obstacleLow, obstacleHigh); });
				CheckAtLeast(what + ": clearance from the obstacle", clearance, c_radius - c_edgeTolerance);
				CheckAtMost(what + ": clearance from the obstacle", clearance, c_radius + c_edgeTolerance);
				// Around the corners of the obstacle grown by the radius, on the side of the start and the end.
				const float cornerZ = side > 0.0f ? obstacleHigh.z + c_radius : obstacleLow.z - c_radius;
				const Vector3 corner0 = { direction > 0.0f ? obstacleLow.x - c_radius : obstacleHigh.x + c_radius, 0.0f, cornerZ };
				const Vector3 corner1 = { -corner0.x, 0.0f, cornerZ };
				const float shortest = DistanceXZ(start, corner0) + DistanceXZ(corner0, corner1) + DistanceXZ(corner1, end);
				CheckNear(what + ": length", PathLength(*path), shortest, 2.0 * c_edgeTolerance);
			}
		}
	}

	// A floor and a platform 20 cm higher from x = 1 that a ramp from x = rampStart reaches in the middle.
	NavMesh MakeRampScene(const Settings& settings, float rampStart)
	{
		constexpr float platformHeight = 0.2f;
		const Box boxes[] = {
			MakeBox("Floor", c_floorLow, c_floorHigh),
			MakeBox("Platform", { 1.0f, -0.1f, -1.0f }, { 2.0f, platformHeight, 1.0f }),
			MakeRamp("Ramp", rampStart, 1.0f, platformHeight, 0.3f),
		};
		return NavMesh(settings, boxes, {}, {});
	}

	void TestSlopes()
	{
		constexpr Vector3 start = { -1.5f, 0.0f, 0.0f };
		constexpr Vector3 end = { 1.6f, 0.2f, 0.0f };

		// atan(0.2 / 0.8) = 14 degrees.
		const NavMesh gentle = MakeRampScene(c_settings, 0.2f);
		CheckMesh(gentle, "gentle ramp");
		const std::optional<Path> path = FindCheckedPath(gentle, start, end, "up the gentle ramp");
		Check(path.has_value(), "a ramp of 14 degrees leads to the platform");
		for (const float x : { 0.4f, 0.6f, 0.8f })
		{
			const float surface = 0.2f * (x - 0.2f) / 0.8f;
			const std::optional<Vector3> point = gentle.FindNearestPoint({ x, surface, 0.0f }, { 0.01f, 0.1f, 0.01f });
			Check(point.has_value(), std::format("the ramp at x = {} is on the mesh", x));
			if (point)
			{
				// The highest point of a column is half a column up the slope from its middle.
				CheckNear(std::format("height of the ramp at x = {}", x), point->y, surface, c_heightTolerance + 0.5 * c_cell * 0.25);
			}
		}
		// The floor before the ramp is in a polygon that reaches up the ramp, so only the height of the search excludes it.
		Check(!gentle.FindNearestPoint({ -1.0f, 0.15f, 0.0f }, { 0.01f, 0.05f, 0.01f }).has_value(),
			"15 cm above the floor is off the mesh for a search 5 cm high");

		// atan(0.2 / 0.15) = 53 degrees.
		const NavMesh steep = MakeRampScene(c_settings, 0.85f);
		CheckMesh(steep, "steep ramp");
		Check(!steep.FindPath(start, end).has_value(), "a ramp of 53 degrees does not lead to the platform");
		Check(FindCheckedPath(steep, start, { 0.5f, 0.0f, 0.0f }, "on the floor by the steep ramp").has_value(), "the floor is walkable");
		Check(FindCheckedPath(steep, end, { 1.6f, 0.2f, 0.6f }, "on the platform by the steep ramp").has_value(), "the platform is walkable");

		// With a climb of 12 cm, columns 5 cm apart count as steep above atan(0.12 / 0.1) = 50 degrees, so the slope limit decides.
		Settings climbing = c_settings;
		climbing.maxClimb = 0.12f;
		climbing.maxSlopeDegrees = 30.0f;
		constexpr float degrees = std::numbers::pi_v<float> / 180.0f;
		const NavMesh below = MakeRampScene(climbing, 1.0f - 0.2f / std::tan(25.0f * degrees));
		CheckMesh(below, "ramp below the slope limit");
		Check(FindCheckedPath(below, start, end, "up the ramp below the slope limit").has_value(),
			"a ramp of 25 degrees, below the limit of 30, leads to the platform");
		const NavMesh above = MakeRampScene(climbing, 1.0f - 0.2f / std::tan(35.0f * degrees));
		CheckMesh(above, "ramp above the slope limit");
		Check(!above.FindPath(start, end).has_value(), "a ramp of 35 degrees, above the limit of 30, does not lead to the platform");
	}

	// A rod across the floor whose sides slope 45 degrees, steeper than the limit, so that only the climb takes the agent over it.
	NavMesh MakeRodScene(float halfWidth, float bottom)
	{
		const Math::Quaternion turn = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> / 4.0f);
		const float halfHeight = halfWidth * std::numbers::sqrt2_v<float>;
		const Box boxes[] = {
			MakeBox("Floor", c_floorLow, c_floorHigh),
			{ { 0.0f, bottom + halfHeight, 0.0f }, turn, { halfWidth, halfWidth, 1.0f }, "Rod" },
		};
		return NavMesh(c_settings, boxes, {}, {});
	}

	void TestLowObstacles()
	{
		constexpr Vector3 start = { -1.0f, 0.0f, 0.0f };
		constexpr Vector3 end = { 1.0f, 0.0f, 0.0f };

		// 3.4 cm high on the floor, under the climb of 5.5 cm.
		const NavMesh lying = MakeRodScene(0.012f, 0.0f);
		CheckMesh(lying, "rod on the floor");
		const std::optional<Path> over = FindCheckedPath(lying, start, end, "over the rod on the floor");
		Check(over.has_value() && over->size() == 2, "the agent steps straight over a rod on the floor lower than the climb");

		// 1.4 cm high from 2.5 cm above the floor: its top is within the climb, and the floor under it has no room.
		const NavMesh hanging = MakeRodScene(0.005f, 0.025f);
		CheckMesh(hanging, "rod above the floor");
		const std::optional<Path> overHanging = FindCheckedPath(hanging, start, end, "over the rod above the floor");
		Check(overHanging.has_value() && overHanging->size() == 2, "the agent steps straight over a rod whose top is lower than the climb");

		// 8.5 cm high.
		const NavMesh high = MakeRodScene(0.03f, 0.0f);
		CheckMesh(high, "high rod");
		Check(!high.FindPath(start, end).has_value(), "a rod higher than the climb blocks the floor");
	}

	// Three steps of the rise up along x, 20 cm deep, onto a platform; the floor around them is lower than the platform.
	NavMesh MakeStairs(float rise)
	{
		std::vector<Box> boxes = { MakeBox("Floor", c_floorLow, c_floorHigh) };
		constexpr int stepCount = 3;
		constexpr float depth = 0.2f;
		for (int step = 1; step <= stepCount; step++)
		{
			boxes.push_back(MakeBox("Step", { depth * step, -0.05f, -0.4f }, { depth * (step + 1), rise * step, 0.4f }));
		}
		boxes.push_back(MakeBox("Landing", { depth * (stepCount + 1), -0.05f, -1.0f }, { 1.8f, rise * (stepCount + 1), 1.0f }));
		return NavMesh(c_settings, boxes, {}, {});
	}

	void TestStairs()
	{
		constexpr Vector3 start = { -1.0f, 0.0f, 0.0f };

		const NavMesh low = MakeStairs(0.04f);
		CheckMesh(low, "low stairs");
		const std::optional<Path> path = FindCheckedPath(low, start, { 1.4f, 0.16f, 0.0f }, "up the low stairs");
		Check(path.has_value(), "steps of 4 cm, under the climb of 5.5 cm, lead up");
		for (int step = 1; step <= 3; step++)
		{
			const float x = 0.2f * step + 0.1f;
			const std::optional<Vector3> point = low.FindNearestPoint({ x, 0.04f * step, 0.0f }, { 0.01f, 0.03f, 0.01f });
			Check(point.has_value(), std::format("the middle of step {} is on the mesh", step));
			if (point)
			{
				CheckNear(std::format("height of step {}", step), point->y, 0.04 * step, c_heightTolerance);
			}
		}

		const NavMesh high = MakeStairs(0.07f);
		CheckMesh(high, "high stairs");
		Check(!high.FindPath(start, { 1.4f, 0.28f, 0.0f }).has_value(), "steps of 7 cm, over the climb, do not lead up");
		Check(high.FindNearestPoint({ 1.4f, 0.28f, 0.0f }, { 0.01f, 0.03f, 0.01f }).has_value(), "the landing is walkable");
	}

	// A corridor 60 cm wide under a slab whose bottom is at the clearance above the floor.
	NavMesh MakeCeilingScene(float clearance)
	{
		const Box boxes[] = {
			MakeBox("Corridor", { -1.5f, -0.1f, -0.3f }, { 1.5f, 0.0f, 0.3f }),
			MakeBox("Ceiling", { -0.5f, clearance, -0.5f }, { 0.5f, clearance + 0.05f, 0.5f }),
		};
		return NavMesh(c_settings, boxes, {}, {});
	}

	void TestLowCeiling()
	{
		constexpr Vector3 start = { -1.2f, 0.0f, 0.0f };
		constexpr Vector3 end = { 1.2f, 0.0f, 0.0f };
		const NavMesh high = MakeCeilingScene(0.4f);
		CheckMesh(high, "high ceiling");
		const std::optional<Path> path = FindCheckedPath(high, start, end, "under the high ceiling");
		Check(path.has_value() && path->size() == 2, "the agent of 30 cm passes straight under 40 cm");

		const NavMesh low = MakeCeilingScene(0.25f);
		CheckMesh(low, "low ceiling");
		Check(!low.FindPath(start, end).has_value(), "the agent of 30 cm does not pass under 25 cm");
		Check(!low.FindNearestPoint({ 0.0f, 0.0f, 0.0f }, { 0.1f, 0.1f, 0.1f }).has_value(), "the floor under the low ceiling is off the mesh");
	}

	void TestSeparateFloors()
	{
		const Box boxes[] = {
			MakeBox("Left", c_floorLow, { -0.5f, 0.0f, 1.0f }),
			MakeBox("Right", { 0.5f, -0.1f, -1.0f }, c_floorHigh),
		};
		const NavMesh mesh(c_settings, boxes, {}, {});
		CheckMesh(mesh, "separate floors");
		Check(!mesh.FindPath({ -1.5f, 0.0f, 0.0f }, { 1.5f, 0.0f, 0.0f }).has_value(), "there is no path between separate floors");
		Check(FindCheckedPath(mesh, { -1.5f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.5f }, "on the left floor").has_value(), "the left floor is walkable");
		Check(FindCheckedPath(mesh, { 1.5f, 0.0f, 0.0f }, { 1.0f, 0.0f, -0.5f }, "on the right floor").has_value(), "the right floor is walkable");
	}

	// A floor turned 30 degrees around y with a sphere on it, between the start and the end.
	void TestTurnedFloorAndSphere()
	{
		const Math::Quaternion turn = Math::QuaternionFromAxisAngle(c_up, std::numbers::pi_v<float> / 6.0f);
		const Box floor = { { 0.0f, -0.05f, 0.0f }, turn, { 1.5f, 0.05f, 1.0f }, "Turned floor" };
		constexpr float sphereRadius = 0.25f;
		const Sphere sphere = { { 0.0f, sphereRadius, 0.0f }, sphereRadius, "Ball" };
		const NavMesh mesh(c_settings, { &floor, 1 }, { &sphere, 1 }, {});
		CheckMesh(mesh, "turned floor with a sphere");

		const Vector3 start = Math::Rotate({ -1.0f, 0.0f, 0.05f }, turn);
		const Vector3 end = Math::Rotate({ 1.0f, 0.0f, 0.05f }, turn);
		const std::optional<Path> path = FindCheckedPath(mesh, start, end, "around the sphere");
		Check(path.has_value(), "there is a path around the sphere on the turned floor");
		if (path)
		{
			Check(path->size() >= 3, std::format("the path around the sphere turns: {} points", path->size()));
			const float clearance = MinDistanceAlong(*path, [&](const Vector3& point) { return DistanceXZ(point, sphere.center) - sphereRadius; });
			CheckAtLeast("clearance of the path from the sphere", clearance, c_radius - c_edgeTolerance);
			CheckAtMost("clearance of the path from the sphere", clearance, c_radius + 2.0 * c_edgeTolerance);
		}
		Check(mesh.FindNearestPoint(Math::Rotate({ 1.2f, 0.0f, 0.7f }, turn), { 0.01f, 0.05f, 0.01f }).has_value(),
			"inside a corner of the turned floor is on the mesh");
		Check(!mesh.FindNearestPoint(Math::Rotate({ 1.45f, 0.0f, 0.0f }, turn), { 0.01f, 0.05f, 0.01f }).has_value(),
			"within the radius of the edge of the turned floor is off the mesh");
		Check(!mesh.FindNearestPoint(Math::Rotate({ 1.0f, 0.0f, 1.2f }, turn), { 0.01f, 0.05f, 0.01f }).has_value(),
			"beside the turned floor is off the mesh");
	}

	// An obstacle at the front of the floor splits the mesh into polygons; a path at the back crosses several of them straight.
	// The surface of a ridge along z over x from -2 to 2 and z from -1 to 1, as triangles facing up on a grid of 25 cm. It rises from
	// x = -2 to a crest 40 cm high at x = 0, 11 degrees, and falls to the ground within the run that follows x = 0: the same way, at
	// 22 degrees within 1 m, gentle enough for the climb between columns of c_settings, or at 58 degrees within 25 cm.
	constexpr float c_crest = 0.4f;
	constexpr float c_gentleRun = 2.0f;
	constexpr float c_slopedRun = 1.0f;
	constexpr float c_steepRun = 0.25f;

	float RidgeHeight(float x, float fallRun)
	{
		const float run = x > 0.0f ? fallRun : c_gentleRun;
		return std::max(0.0f, c_crest * (1.0f - std::abs(x) / run));
	}

	std::vector<Triangle> MakeRidge(float fallRun)
	{
		constexpr float step = 0.25f;
		constexpr int columns = 16;
		constexpr int rows = 8;
		std::vector<Triangle> triangles;
		for (int row = 0; row < rows; row++)
		{
			for (int column = 0; column < columns; column++)
			{
				const float x0 = -2.0f + step * static_cast<float>(column);
				const float x1 = x0 + step;
				const float z0 = -1.0f + step * static_cast<float>(row);
				const float z1 = z0 + step;
				const Vector3 p00 = { x0, RidgeHeight(x0, fallRun), z0 };
				const Vector3 p10 = { x1, RidgeHeight(x1, fallRun), z0 };
				const Vector3 p01 = { x0, RidgeHeight(x0, fallRun), z1 };
				const Vector3 p11 = { x1, RidgeHeight(x1, fallRun), z1 };
				triangles.push_back({ { p00, p01, p10 }, "Ridge" });
				triangles.push_back({ { p10, p01, p11 }, "Ridge" });
			}
		}
		return triangles;
	}

	bool SameMesh(const NavMesh& a, const NavMesh& b)
	{
		bool same = a.GetPolygonCount() == b.GetPolygonCount();
		for (size_t polygon = 0; same && polygon < a.GetPolygonCount(); polygon++)
		{
			const std::span<const Vector3> va = a.GetPolygonVertices(polygon);
			const std::span<const Vector3> vb = b.GetPolygonVertices(polygon);
			const std::span<const int32_t> na = a.GetPolygonNeighbors(polygon);
			const std::span<const int32_t> nb = b.GetPolygonNeighbors(polygon);
			same = va.size() == vb.size() && std::memcmp(va.data(), vb.data(), va.size_bytes()) == 0 &&
				std::memcmp(na.data(), nb.data(), na.size_bytes()) == 0;
		}
		return same;
	}

	void TestTriangles()
	{
		constexpr Vector3 west = { -1.6f, 0.08f, 0.0f };
		constexpr Vector3 east = { 1.6f, 0.08f, 0.0f };
		const std::vector<Triangle> gentle = MakeRidge(c_gentleRun);
		const NavMesh mesh(c_settings, {}, {}, gentle);
		CheckMesh(mesh, "gentle ridge");
		for (const float x : { -1.5f, -1.0f, -0.5f, 0.5f, 1.0f, 1.5f })
		{
			const float surface = RidgeHeight(x, c_gentleRun);
			const std::optional<Vector3> point = mesh.FindNearestPoint({ x, surface, 0.0f }, { 0.01f, 0.1f, 0.01f });
			Check(point.has_value(), std::format("the ridge at x = {} is on the mesh", x));
			if (point)
			{
				// As on the ramps, the highest point of a column is half a column up the slope from its middle.
				CheckNear(std::format("height of the ridge at x = {}", x), point->y, surface, c_heightTolerance + 0.5 * c_cell * 0.2);
			}
		}
		Check(FindCheckedPath(mesh, west, east, "over the gentle ridge").has_value(),
			"a path crosses the ridge of 11 degrees, which spans the whole width of the triangles");

		std::vector<Triangle> reversed(gentle.rbegin(), gentle.rend());
		Check(SameMesh(mesh, NavMesh(c_settings, {}, {}, reversed)), "the same triangles in another order make the same polygons to the bit");

		// Only the slope of the triangles, not the climb between columns, keeps the face of 22 degrees off a mesh for slopes up to 15.
		const std::vector<Triangle> sloped = MakeRidge(c_slopedRun);
		Check(FindCheckedPath(NavMesh(c_settings, {}, {}, sloped), west, east, "over the ridge of 22 degrees").has_value(),
			"a path crosses a face of 22 degrees where the slope limit is 40");
		Settings flatter = c_settings;
		flatter.maxSlopeDegrees = 15.0f;
		const NavMesh flatterMesh(flatter, {}, {}, sloped);
		CheckMesh(flatterMesh, "ridge of 22 degrees for slopes up to 15");
		Check(!flatterMesh.FindPath(west, east).has_value(), "a face of 22 degrees blocks the way where the slope limit is 15");

		const NavMesh steep(c_settings, {}, {}, MakeRidge(c_steepRun));
		CheckMesh(steep, "steep ridge");
		Check(!steep.FindPath(west, east).has_value(), "a face of 58 degrees blocks the way over the ridge");
		Check(FindCheckedPath(steep, west, { -0.3f, RidgeHeight(-0.3f, c_steepRun), 0.0f }, "up the gentle side of the steep ridge").has_value(),
			"the gentle side of the steep ridge leads up to near the crest");
		Check(!steep.FindNearestPoint({ 0.125f, 0.2f, 0.0f }, { 0.03f, 0.05f, 0.03f }).has_value(), "the steep face is off the mesh");
		Check(FindCheckedPath(steep, east, { 1.6f, 0.0f, 0.8f }, "on the floor below the steep face").has_value(),
			"the flat ground below the steep face is walkable");

		std::vector<Triangle> down = gentle;
		for (Triangle& triangle : down)
		{
			std::swap(triangle.corners[1], triangle.corners[2]);
		}
		Check(NavMesh(c_settings, {}, {}, down).GetPolygonCount() == 0, "the same triangles facing down are not walkable");

		// Two upright triangles across the floor, without area seen from above, inside the column from x = 0 to 0.05.
		const Box floor = MakeBox("Floor", c_floorLow, c_floorHigh);
		const Vector3 wall[] = { { 0.02f, -0.05f, -1.1f }, { 0.02f, -0.05f, 1.1f }, { 0.02f, 0.5f, -1.1f }, { 0.02f, 0.5f, 1.1f } };
		const Triangle upright[] = { { { wall[0], wall[1], wall[2] }, "Wall" }, { { wall[2], wall[1], wall[3] }, "Wall" } };
		const NavMesh walled(c_settings, { &floor, 1 }, {}, upright);
		CheckMesh(walled, "floor with an upright wall of triangles");
		Check(!walled.FindPath({ -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }).has_value(), "upright triangles fill the columns they run through");
		Check(FindCheckedPath(walled, { -1.0f, 0.0f, 0.0f }, { -0.5f, 0.0f, 0.5f }, "beside the wall of triangles").has_value(),
			"the floor beside the wall is walkable");

		Triangle broken = gentle.front();
		broken.name = "Broken triangle";
		for (const float value : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
		{
			broken.corners[2].y = value;
			CheckThrows<std::invalid_argument>([&] { NavMesh broke(c_settings, {}, {}, { &broken, 1 }); },
				"\"Broken triangle\" of the nav mesh has the corner", std::format("a triangle with the corner height {}", value));
		}
	}

	void TestStraightAcrossPolygons()
	{
		const Box boxes[] = {
			MakeBox("Floor", c_floorLow, c_floorHigh),
			MakeBox("Obstacle", { -0.2f, 0.0f, 0.4f }, { 0.2f, 0.5f, 0.8f }),
		};
		const NavMesh mesh(c_settings, boxes, {}, {});
		CheckMesh(mesh, "obstacle at the front");
		constexpr Vector3 start = { -1.6f, 0.0f, -0.3f };
		constexpr Vector3 end = { 1.6f, 0.0f, 0.5f };
		const std::optional<size_t> startPolygon = FindPolygonContaining(mesh, start);
		const std::optional<size_t> endPolygon = FindPolygonContaining(mesh, end);
		Check(startPolygon.has_value() && endPolygon.has_value() && *startPolygon != *endPolygon,
			"the start and the end of the straight path are in different polygons");
		const std::optional<Path> path = FindCheckedPath(mesh, start, end, "past the obstacle");
		Check(path.has_value() && path->size() == 2, std::format("the path past the obstacle is straight: {} points",
			path ? path->size() : 0));
	}

	// The lower floor stays walkable under a bridge with room for the agent, and the query height picks the level.
	void TestBridge()
	{
		const Box boxes[] = {
			MakeBox("Floor", c_floorLow, c_floorHigh),
			MakeBox("Bridge", { -0.5f, 0.5f, -1.0f }, { 0.5f, 0.55f, 1.0f }),
		};
		const NavMesh mesh(c_settings, boxes, {}, {});
		CheckMesh(mesh, "bridge");
		const std::optional<Vector3> below = mesh.FindNearestPoint({ 0.0f, 0.05f, 0.0f }, { 0.1f, 0.2f, 0.1f });
		const std::optional<Vector3> above = mesh.FindNearestPoint({ 0.0f, 0.5f, 0.0f }, { 0.1f, 0.2f, 0.1f });
		Check(below.has_value() && above.has_value(), "the floor and the bridge are on the mesh at the same place");
		if (below && above)
		{
			CheckNear("height of the floor under the bridge", below->y, 0.0, c_heightTolerance);
			CheckNear("height of the bridge", above->y, 0.55, c_heightTolerance);
		}
		const std::optional<Path> path = FindCheckedPath(mesh, { -1.5f, 0.0f, 0.0f }, { 1.5f, 0.0f, 0.0f }, "under the bridge");
		Check(path.has_value() && path->size() == 2, "the path under the bridge is straight");
		if (path)
		{
			for (const Vector3& point : *path)
			{
				CheckNear("height of the path under the bridge", point.y, 0.0, c_heightTolerance);
			}
		}
	}

	// The path turns only beside the corners, at the distance the mesh keeps from them, and keeps that distance all along.
	void CheckTurnsAround(const Path& path, std::span<const Vector3> corners, float distance, const std::string& what)
	{
		const auto nearest = [&](const Vector3& point)
		{
			float smallest = FLT_MAX;
			for (const Vector3& corner : corners)
			{
				smallest = std::min(smallest, DistanceXZ(point, corner));
			}
			return smallest;
		};
		for (size_t i = 1; i + 1 < path.size(); i++)
		{
			CheckNear(std::format("{}: distance of corner {} from the floor corner", what, i), nearest(path[i]), distance, c_edgeTolerance);
		}
		CheckAtLeast(what + ": clearance from the floor corners", MinDistanceAlong(path, nearest), distance - c_edgeTolerance);
	}

	// Paths that turn at the inner corners of an L and a Z of floors. Erosion rounds such a corner to about the inset around it,
	// so the path turns at one or more vertices there. The edges toward a corner share its vertex, which the funnel meets again
	// after it restarts from the corner; a path from or to a vertex starts or ends at a point equal to an edge end.
	void TestFunnelCorners()
	{
		// The mesh keeps the agent radius and the ledge cell from the edges of the floors.
		constexpr float inset = c_radius + c_cell;
		const Box l[] = {
			MakeBox("Arm along x", { -1.5f, -0.1f, -0.3f }, { 0.3f, 0.0f, 0.3f }),
			MakeBox("Arm along z", { -0.3f, -0.1f, -0.3f }, { 0.3f, 0.0f, 1.5f }),
		};
		const Vector3 lCorner[] = { { -0.3f, 0.0f, 0.3f } };
		const NavMesh lMesh(c_settings, l, {}, {});
		CheckMesh(lMesh, "L");
		constexpr Vector3 lStart = { -1.2f, 0.0f, 0.0f };
		constexpr Vector3 lEnd = { 0.0f, 0.0f, 1.2f };
		const std::optional<Path> lPath = FindCheckedPath(lMesh, lStart, lEnd, "around the L");
		Check(lPath.has_value() && lPath->size() >= 3, std::format("the path around the L turns: {} points", lPath ? lPath->size() : 0));
		if (lPath)
		{
			CheckTurnsAround(*lPath, lCorner, inset, "around the L");
		}

		const Box z[] = {
			MakeBox("Lower arm", { -1.5f, -0.1f, -1.0f }, { 0.3f, 0.0f, -0.4f }),
			MakeBox("Middle", { -0.3f, -0.1f, -1.0f }, { 0.3f, 0.0f, 1.0f }),
			MakeBox("Upper arm", { -0.3f, -0.1f, 0.4f }, { 1.5f, 0.0f, 1.0f }),
		};
		const Vector3 zCorners[] = { { -0.3f, 0.0f, -0.4f }, { 0.3f, 0.0f, 0.4f } };
		const NavMesh zMesh(c_settings, z, {}, {});
		CheckMesh(zMesh, "Z");
		const std::optional<Path> zPath = FindCheckedPath(zMesh, { -1.2f, 0.0f, -0.7f }, { 1.2f, 0.0f, 0.7f }, "through the Z");
		Check(zPath.has_value() && zPath->size() >= 4, std::format("the path through the Z turns at both corners: {} points",
			zPath ? zPath->size() : 0));
		if (zPath)
		{
			CheckTurnsAround(*zPath, zCorners, inset, "through the Z");
			const auto turnsAt = [&](const Vector3& corner)
			{
				return std::ranges::any_of(*zPath, [&](const Vector3& point) { return std::abs(DistanceXZ(point, corner) - inset) <= c_edgeTolerance; });
			};
			Check(turnsAt(zCorners[0]) && turnsAt(zCorners[1]), "the path through the Z turns at both corners");
		}

		// The corners of a path are vertices of the mesh.
		if (lPath && lPath->size() >= 3)
		{
			const Vector3 vertex = (*lPath)[1];
			const std::optional<Path> fromVertex = FindCheckedPath(lMesh, vertex, lStart, "from a vertex at the corner");
			Check(fromVertex.has_value() && fromVertex->size() == 2 && SameXZ(fromVertex->front(), vertex),
				"the path from a vertex at the corner back to the start is straight and starts at the vertex");
			const std::optional<Path> toVertex = FindCheckedPath(lMesh, lEnd, vertex, "to a vertex at the corner");
			Check(toVertex.has_value() && SameXZ(toVertex->back(), vertex), "the path to a vertex at the corner ends at the vertex");
			if (toVertex)
			{
				CheckTurnsAround(*toVertex, lCorner, inset, "to a vertex at the corner");
			}
		}
	}

	// A linear congruential generator (Knuth's MMIX constants), so that the obstacle fields are the same on every run.
	struct Random
	{
		uint64_t state;

		uint32_t Next()
		{
			constexpr uint64_t c_multiplier = 6364136223846793005ull;
			constexpr uint64_t c_increment = 1442695040888963407ull;
			constexpr int c_dropBits = 33;
			state = state * c_multiplier + c_increment;
			return static_cast<uint32_t>(state >> c_dropBits);
		}

		float Uniform(float low, float high)
		{
			constexpr uint32_t c_steps = 1000000;
			return low + (high - low) * static_cast<float>(Next() % c_steps) / static_cast<float>(c_steps);
		}
	};

	// Paths between the middles of random polygons, checked like every path and for their straight lines between the turns to lie
	// on the mesh. Each sample every centimeter finds the mesh within a climb of the height found at the sample before, as a line
	// between turns can cross a rise and fall, or else within the agent height of the line, as polygon edges can lie up to a column
	// beside the cells of their region, where heights come from the nearest cells and can jump. The heights found go from the turn
	// before to the height of the next. Returns how many paths it found.
	int CheckRandomPaths(const NavMesh& mesh, const Settings& settings, Random& random, int pathCount, const std::string& scene)
	{
		constexpr float c_sample = 0.01f;
		constexpr float c_search = 0.001f;
		const float follow = settings.maxClimb + static_cast<float>(c_heightTolerance);
		int found = 0;
		for (int i = 0; i < pathCount && mesh.GetPolygonCount() > 0; i++)
		{
			Vector3 ends[2] = {};
			for (Vector3& end : ends)
			{
				const std::span<const Vector3> vertices = mesh.GetPolygonVertices(random.Next() % mesh.GetPolygonCount());
				for (const Vector3& vertex : vertices)
				{
					end = end + vertex * (1.0f / static_cast<float>(vertices.size()));
				}
			}
			const std::string what = std::format("{}, path {}", scene, i);
			const std::optional<Path> path = FindCheckedPath(mesh, ends[0], ends[1], what);
			if (!path)
			{
				continue;
			}
			found++;
			int offMesh = 0;
			for (size_t j = 1; j < path->size(); j++)
			{
				const Vector3& a = (*path)[j - 1];
				const Vector3& b = (*path)[j];
				const int steps = std::max(1, static_cast<int>(DistanceXZ(a, b) / c_sample));
				const Vector3 nearLine = { c_search, settings.agentHeight + std::abs(b.y - a.y), c_search };
				float height = a.y;
				for (int step = 1; step < steps; step++)
				{
					const Vector3 point = Math::Lerp(a, b, static_cast<float>(step) / static_cast<float>(steps));
					std::optional<Vector3> nearest = mesh.FindNearestPoint({ point.x, height, point.z }, { c_search, follow, c_search });
					nearest = nearest ? nearest : mesh.FindNearestPoint(point, nearLine);
					offMesh += nearest ? 0 : 1;
					height = nearest ? nearest->y : height;
				}
				offMesh += std::abs(height - b.y) <= follow ? 0 : 1;
			}
			Check(offMesh == 0, std::format("{}: {} points between its turns are off the mesh", what, offMesh));
		}
		return found;
	}

	// Fields of boxes turned about y at pseudo-random places, for agents 1 to 3 columns wide.
	void TestObstacleField()
	{
		constexpr int fieldCount = 3;
		constexpr int boxCount = 10;
		constexpr int pathCount = 40;
		int found = 0;
		for (int field = 1; field <= fieldCount; field++)
		{
			Random random = { static_cast<uint64_t>(field) };
			Settings settings = c_settings;
			settings.agentRadius = c_cell * static_cast<float>(field);
			std::vector<Box> boxes = { MakeBox("Floor", { -2.0f, -0.1f, -2.0f }, { 2.0f, 0.0f, 2.0f }) };
			for (int i = 0; i < boxCount; i++)
			{
				const float angle = random.Uniform(0.0f, std::numbers::pi_v<float>);
				const Vector3 center = { random.Uniform(-1.8f, 1.8f), 0.25f, random.Uniform(-1.8f, 1.8f) };
				const Vector3 halfExtents = { random.Uniform(0.03f, 0.3f), 0.25f, random.Uniform(0.03f, 0.3f) };
				boxes.push_back({ center, Math::QuaternionFromAxisAngle(c_up, angle), halfExtents, "Box" });
			}
			const NavMesh mesh(settings, boxes, {}, {});
			const std::string scene = std::format("obstacle field {}", field);
			CheckMesh(mesh, scene);
			found += CheckRandomPaths(mesh, settings, random, pathCount, scene);
		}
		// Some polygons are the tops of boxes, which no path reaches.
		CheckAtLeast("paths found in the obstacle fields", found, fieldCount * pathCount / 2);
	}

	struct Scene
	{
		Settings settings;
		std::vector<Box> boxes;
		std::vector<Sphere> spheres;
	};

	// A 4 m floor with pseudo-random boxes turned about y, ramps, decks higher than the agent with ramps up to them, spheres sunk
	// into the floor and stairs with a block on a step, for agents 1 to 3 columns wide and climbs of which three reach
	// 4 x maxClimb >= agentHeight plus a cell, one also 2 x maxClimb.
	Scene MakeRandomScene(Random& random)
	{
		constexpr float pi = std::numbers::pi_v<float>;
		constexpr float degrees = pi / 180.0f;
		constexpr float climbs[] = { 0.055f, 0.08f, 0.12f, 0.2f };
		constexpr int kindCount = 5;
		constexpr float sink = 0.05f;
		Scene scene = { c_settings, { MakeBox("Floor", { -2.0f, -0.1f, -2.0f }, { 2.0f, 0.0f, 2.0f }) }, {} };
		scene.settings.agentRadius = c_cell * static_cast<float>(1 + random.Next() % 3);
		scene.settings.maxClimb = climbs[random.Next() % std::size(climbs)];
		scene.settings.maxSlopeDegrees = random.Uniform(30.0f, 45.0f);
		const int itemCount = 6 + static_cast<int>(random.Next() % 6);
		for (int item = 0; item < itemCount; item++)
		{
			const float yaw = random.Uniform(0.0f, pi);
			const Math::Quaternion turn = Math::QuaternionFromAxisAngle(c_up, yaw);
			const Vector3 along = Math::Rotate({ 1.0f, 0.0f, 0.0f }, turn);
			const Vector3 at = { random.Uniform(-1.6f, 1.6f), 0.0f, random.Uniform(-1.6f, 1.6f) };
			switch (random.Next() % kindCount)
			{
			case 0:
			{
				const Vector3 halfExtents = { random.Uniform(0.03f, 0.3f), random.Uniform(0.05f, 0.4f), random.Uniform(0.03f, 0.3f) };
				scene.boxes.push_back({ { at.x, halfExtents.y - sink, at.z }, turn, halfExtents, "Box" });
				break;
			}
			case 1:
			{
				// A slab tilted up along `along`, its low end in the floor.
				const float angle = random.Uniform(5.0f, 35.0f) * degrees;
				const float halfLength = random.Uniform(0.2f, 0.5f);
				const Math::Quaternion tilt = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, angle);
				const Vector3 center = at + Vector3{ 0.0f, halfLength * std::sin(angle) - sink, 0.0f };
				scene.boxes.push_back({ center, Math::Normalize(tilt * turn), { halfLength, 0.02f, random.Uniform(0.15f, 0.4f) }, "Ramp" });
				break;
			}
			case 2:
			{
				// A deck with a ramp from the floor up to its edge on the side of -`along`.
				const float top = random.Uniform(0.35f, 0.6f);
				constexpr float halfThickness = 0.02f;
				const Vector3 halfExtents = { random.Uniform(0.15f, 0.4f), halfThickness, random.Uniform(0.15f, 0.4f) };
				scene.boxes.push_back({ { at.x, top - halfThickness, at.z }, turn, halfExtents, "Deck" });
				const float angle = random.Uniform(15.0f, 25.0f) * degrees;
				const float halfLength = 0.5f * top / std::sin(angle);
				const Vector3 edge = at - along * halfExtents.x;
				const Vector3 center = edge - along * (halfLength * std::cos(angle)) +
					Vector3{ 0.0f, top - halfLength * std::sin(angle) - halfThickness / std::cos(angle), 0.0f };
				const Math::Quaternion tilt = Math::QuaternionFromAxisAngle({ 0.0f, 0.0f, 1.0f }, angle);
				scene.boxes.push_back({ center, Math::Normalize(tilt * turn), { halfLength, halfThickness, random.Uniform(0.15f, 0.3f) }, "Deck ramp" });
				break;
			}
			case 3:
			{
				const float radius = random.Uniform(0.05f, 0.3f);
				scene.spheres.push_back({ { at.x, random.Uniform(-0.5f * radius, radius), at.z }, radius, "Ball" });
				break;
			}
			default:
			{
				const int stepCount = 3 + static_cast<int>(random.Next() % 3);
				const float rise = random.Uniform(0.03f, 0.12f);
				const float depth = random.Uniform(0.15f, 0.25f);
				const float halfWidth = random.Uniform(0.15f, 0.35f);
				for (int step = 0; step < stepCount; step++)
				{
					const float top = rise * static_cast<float>(step + 1);
					const Vector3 center = at + along * (depth * (static_cast<float>(step) + 0.5f)) + Vector3{ 0.0f, 0.5f * (top - sink), 0.0f };
					scene.boxes.push_back({ center, turn, { 0.5f * depth, 0.5f * (top + sink), halfWidth }, "Step" });
				}
				const int blocked = static_cast<int>(random.Next() % static_cast<uint32_t>(stepCount));
				const float blockTop = rise * static_cast<float>(blocked + 1);
				constexpr float halfBlock = 0.04f;
				const Vector3 block = at + along * (depth * (static_cast<float>(blocked) + 0.5f)) + Vector3{ 0.0f, blockTop + halfBlock, 0.0f };
				scene.boxes.push_back({ block, turn, { halfBlock, halfBlock, halfBlock }, "Block" });
				break;
			}
			}
		}
		return scene;
	}

	// Random scenes build without an exception into meshes that pass CheckMesh, with paths on the mesh.
	void TestRandomScenes()
	{
		constexpr int sceneCount = 12;
		constexpr int pathCount = 15;
		int found = 0;
		for (int index = 0; index < sceneCount; index++)
		{
			Random random = { static_cast<uint64_t>(index) };
			const Scene scene = MakeRandomScene(random);
			const std::string name = std::format("random scene {}", index);
			try
			{
				const NavMesh mesh(scene.settings, scene.boxes, scene.spheres, {});
				CheckMesh(mesh, name);
				found += CheckRandomPaths(mesh, scene.settings, random, pathCount, name);
			}
			catch (const std::exception& exception)
			{
				Check(false, std::format("{} throws: {}", name, exception.what()));
			}
		}
		CheckAtLeast("paths found in the random scenes", found, sceneCount * pathCount / 2);
	}

	void TestOffMesh()
	{
		const Box floor = MakeBox("Floor", c_floorLow, c_floorHigh);
		const NavMesh mesh(c_settings, { &floor, 1 }, {}, {});
		constexpr Vector3 onFloor = { 0.0f, 0.0f, 0.0f };
		Check(!mesh.FindPath({ 0.0f, 1.0f, 0.0f }, onFloor).has_value(), "a start a meter above the floor is off the mesh");
		Check(!mesh.FindPath(onFloor, { 3.0f, 0.0f, 0.0f }).has_value(), "an end beside the floor is off the mesh");
		Check(!mesh.FindPath(onFloor, { 1.95f, 0.0f, 0.0f }).has_value(), "an end within the radius of the edge is off the mesh");
		const std::optional<Path> near = FindCheckedPath(mesh, onFloor, { 1.0f, 0.2f, 0.0f }, "to a point above the floor");
		Check(near.has_value(), "an end 20 cm above the floor, within the agent height, is on the mesh");
		if (near)
		{
			CheckNear("height of the end moved onto the mesh", near->back().y, 0.0, c_heightTolerance);
		}
		Check(mesh.FindPath(onFloor, onFloor).has_value(), "a path from a point to itself is found");

		const NavMesh empty(c_settings, {}, {}, {});
		Check(empty.GetPolygonCount() == 0, "no shapes make no polygons");
		Check(!empty.FindPath(onFloor, onFloor).has_value(), "an empty mesh has no path");
		Check(!empty.FindNearestPoint(onFloor, { 1.0f, 1.0f, 1.0f }).has_value(), "an empty mesh has no nearest point");
	}

	void TestExclusions()
	{
		constexpr float radius = 0.4f;
		constexpr Vector3 start = { -1.5f, 0.0f, 0.05f };
		constexpr Vector3 end = { 1.5f, 0.0f, 0.05f };
		const Box floor = MakeBox("Floor", c_floorLow, c_floorHigh);
		const auto build = [&](const Exclusion& exclusion) { return NavMesh(c_settings, { &floor, 1 }, {}, {}, { &exclusion, 1 }); };

		const Exclusion circle = { { 0.0f, 0.0f, 0.0f }, radius, "Circle" };
		const NavMesh mesh = build(circle);
		CheckMesh(mesh, "exclusion");
		const std::optional<Path> path = FindCheckedPath(mesh, start, end, "around the exclusion");
		Check(path.has_value() && path->size() >= 3, "the path turns around the exclusion");
		if (path)
		{
			// Contours are simplified by up to a cell. The agent radius does not count.
			constexpr double rounding = 1e-4;
			const float clearance = MinDistanceAlong(*path, [&](const Vector3& point) { return DistanceXZ(point, circle.center); });
			CheckAtLeast("distance of the path from the middle of the exclusion", clearance, radius - c_cell - rounding);
			CheckAtMost("distance of the path from the middle of the exclusion", clearance, radius + c_radius);
		}
		Check(!mesh.FindNearestPoint(circle.center, { 0.2f, 0.1f, 0.2f }).has_value(), "the middle of the exclusion is off the mesh");
		Check(!mesh.FindNearestPoint({ 0.3f, 0.0f, 0.0f }, { 0.01f, 0.1f, 0.01f }).has_value(), "so is the exclusion near its edge");

		Check(SameMesh(mesh, build({ { 0.0f, 50.0f, 0.0f }, radius, "High" })), "the height of an exclusion does not matter");
		const Box bridge[] = { floor, MakeBox("Bridge", { -0.5f, 0.5f, -1.0f }, { 0.5f, 0.55f, 1.0f }) };
		const NavMesh bridged(c_settings, bridge, {}, {}, { &circle, 1 });
		CheckMesh(bridged, "exclusion at a bridge");
		Check(!bridged.FindNearestPoint({ 0.0f, 0.0f, 0.0f }, { 0.2f, 0.1f, 0.2f }).has_value() &&
			!bridged.FindNearestPoint({ 0.0f, 0.55f, 0.0f }, { 0.2f, 0.1f, 0.2f }).has_value(), "an exclusion takes the ground on and under a bridge");

		const NavMesh plain(c_settings, { &floor, 1 }, {}, {});
		Check(SameMesh(plain, build({ { 10.0f, 0.0f, 0.0f }, 1.0f, "Beside" })), "an exclusion beside the floor changes nothing");
		const NavMesh split = build({ { 0.0f, 0.0f, 0.0f }, 1.2f, "Wide" });
		CheckMesh(split, "wide exclusion");
		Check(split.GetPolygonCount() > 0 && !split.FindPath(start, end).has_value(), "an exclusion across the floor leaves no path");
		Check(build({ { 0.0f, 0.0f, 0.0f }, std::numeric_limits<float>::max(), "Everything" }).GetPolygonCount() == 0,
			"an exclusion of the whole floor leaves no mesh");

		constexpr float nan = std::numeric_limits<float>::quiet_NaN();
		constexpr float infinity = std::numeric_limits<float>::infinity();
		for (const float bad : { 0.0f, -0.5f, nan, infinity })
		{
			CheckThrows<std::invalid_argument>([&] { build({ { 0.0f, 0.0f, 0.0f }, bad, "Broken" }); },
				"The exclusion \"Broken\" of the nav mesh has the radius", std::format("an exclusion radius of {}", bad));
		}
		for (const float bad : { nan, infinity })
		{
			CheckThrows<std::invalid_argument>([&] { build({ { 0.0f, 0.0f, bad }, 1.0f, "Broken" }); },
				"The exclusion \"Broken\" of the nav mesh has the center", std::format("an exclusion center of {}", bad));
		}
	}

	// Prints how long a mesh of the size of a game level takes, without a limit to fail.
	void TestBuildTime()
	{
		constexpr Settings settings = { 0.1f, 0.01f, 0.25f, 1.8f, 0.2f, 30.0f };
		constexpr int boxCount = 40;
		constexpr int runs = 5;
		Random random = { 1 };
		std::vector<Box> boxes = { MakeBox("Floor", { -20.0f, -0.1f, -22.5f }, { 20.0f, 0.0f, 22.5f }) };
		for (int i = 0; i < boxCount; i++)
		{
			const Vector3 center = { random.Uniform(-19.0f, 19.0f), 1.0f, random.Uniform(-21.0f, 21.0f) };
			const Vector3 halfExtents = { random.Uniform(0.3f, 1.5f), 1.0f, random.Uniform(0.3f, 1.5f) };
			boxes.push_back({ center, Math::QuaternionFromAxisAngle(c_up, random.Uniform(0.0f, std::numbers::pi_v<float>)), halfExtents, "Box" });
		}
		const Exclusion exclusions[] = {
			{ { -10.0f, 0.0f, -12.0f }, 6.0f, "Fire 1" },
			{ { 10.0f, 0.0f, 0.0f }, 6.0f, "Fire 2" },
			{ { -8.0f, 0.0f, 13.0f }, 6.0f, "Fire 3" },
		};
		std::vector<double> milliseconds;
		for (int run = 0; run < runs; run++)
		{
			const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
			const NavMesh mesh(settings, boxes, {}, {}, exclusions);
			milliseconds.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
			Check(mesh.GetPolygonCount() > 0, "the level of 40 m by 45 m has a mesh");
		}
		std::ranges::sort(milliseconds);
		std::printf("A nav mesh of 40 m by 45 m with %d boxes and 3 exclusions builds in %.1f ms (median of %d)\n", boxCount,
			milliseconds[milliseconds.size() / 2], runs);
	}

	void TestInvalidInput()
	{
		const Box floor = MakeBox("Floor", c_floorLow, c_floorHigh);
		const auto build = [&](const Settings& settings) { NavMesh mesh(settings, { &floor, 1 }, {}, {}); };
		constexpr float nan = std::numeric_limits<float>::quiet_NaN();
		constexpr float infinity = std::numeric_limits<float>::infinity();
		for (const float bad : { 0.0f, -1.0f, nan, infinity })
		{
			Settings settings = c_settings;
			settings.cellSize = bad;
			CheckThrows<std::invalid_argument>([&] { build(settings); }, "cellSize", std::format("cellSize {}", bad));
			settings = c_settings;
			settings.cellHeight = bad;
			CheckThrows<std::invalid_argument>([&] { build(settings); }, "cellHeight", std::format("cellHeight {}", bad));
			settings = c_settings;
			settings.agentRadius = bad;
			CheckThrows<std::invalid_argument>([&] { build(settings); }, "agentRadius", std::format("agentRadius {}", bad));
			settings = c_settings;
			settings.agentHeight = bad;
			CheckThrows<std::invalid_argument>([&] { build(settings); }, "agentHeight", std::format("agentHeight {}", bad));
		}
		for (const float bad : { -0.01f, c_settings.agentHeight, nan })
		{
			Settings settings = c_settings;
			settings.maxClimb = bad;
			CheckThrows<std::invalid_argument>([&] { build(settings); }, "maxClimb", std::format("maxClimb {}", bad));
		}
		for (const float bad : { -1.0f, 90.0f, nan })
		{
			Settings settings = c_settings;
			settings.maxSlopeDegrees = bad;
			CheckThrows<std::invalid_argument>([&] { build(settings); }, "maxSlopeDegrees", std::format("maxSlopeDegrees {}", bad));
		}
		Settings zeroClimbFlat = c_settings;
		zeroClimbFlat.maxClimb = 0.0f;
		zeroClimbFlat.maxSlopeDegrees = 0.0f;
		Check(NavMesh(zeroClimbFlat, { &floor, 1 }, {}, {}).GetPolygonCount() == 1, "no climb and no slope still walk on a flat floor");

		const auto buildBox = [&](const Box& box) { NavMesh mesh(c_settings, { &box, 1 }, {}, {}); };
		Box box = floor;
		box.name = "Broken box";
		box.center.y = nan;
		CheckThrows<std::invalid_argument>([&] { buildBox(box); }, "\"Broken box\" of the nav mesh has the center", "a box center of NaN");
		box = floor;
		box.name = "Broken box";
		box.center.x = infinity;
		CheckThrows<std::invalid_argument>([&] { buildBox(box); }, "\"Broken box\" of the nav mesh has the center", "an infinite box center");
		box = floor;
		box.name = "Broken box";
		box.rotation = { 0.0f, 0.0f, 0.0f, 2.0f };
		CheckThrows<std::invalid_argument>([&] { buildBox(box); }, "not of length 1", "a box rotation of length 2");
		box.rotation = { nan, 0.0f, 0.0f, 1.0f };
		CheckThrows<std::invalid_argument>([&] { buildBox(box); }, "not of length 1", "a box rotation of NaN");
		for (const float bad : { 0.0f, -0.5f, nan, infinity })
		{
			box = floor;
			box.name = "Broken box";
			box.halfExtents.z = bad;
			CheckThrows<std::invalid_argument>([&] { buildBox(box); }, "\"Broken box\" of the nav mesh has the half extents",
				std::format("a box half extent of {}", bad));
		}
		for (const float bad : { 0.0f, -0.5f, nan, infinity })
		{
			const Sphere sphere = { { 0.0f, 0.0f, 0.0f }, bad, "Broken sphere" };
			CheckThrows<std::invalid_argument>([&] { NavMesh mesh(c_settings, {}, { &sphere, 1 }, {}); }, "\"Broken sphere\" of the nav mesh has the radius",
				std::format("a sphere radius of {}", bad));
		}
		const Sphere farSphere = { { nan, 0.0f, 0.0f }, 1.0f, "Broken sphere" };
		CheckThrows<std::invalid_argument>([&] { NavMesh mesh(c_settings, {}, { &farSphere, 1 }, {}); }, "\"Broken sphere\" of the nav mesh has the center",
			"a sphere center of NaN");

		const NavMesh mesh(c_settings, { &floor, 1 }, {}, {});
		constexpr Vector3 origin = { 0.0f, 0.0f, 0.0f };
		CheckThrows<std::invalid_argument>([&] { (void)mesh.FindPath({ nan, 0.0f, 0.0f }, origin); }, "not finite", "a path from NaN");
		CheckThrows<std::invalid_argument>([&] { (void)mesh.FindPath(origin, { 0.0f, infinity, 0.0f }); }, "not finite", "a path to infinity");
		CheckThrows<std::invalid_argument>([&] { (void)mesh.FindNearestPoint({ 0.0f, 0.0f, nan }, { 1.0f, 1.0f, 1.0f }); }, "not finite",
			"the nearest point to NaN");
		CheckThrows<std::invalid_argument>([&] { (void)mesh.FindNearestPoint(origin, { 1.0f, -1.0f, 1.0f }); }, "half extents",
			"a negative half extent");
		CheckThrows<std::invalid_argument>([&] { (void)mesh.FindNearestPoint(origin, { 1.0f, 1.0f, nan }); }, "half extents", "a half extent of NaN");
	}

	void TestLimits()
	{
		const auto buildBox = [](const Box& box) { NavMesh mesh(c_settings, { &box, 1 }, {}, {}); };
		const float axisLength = static_cast<float>(Navigation::c_maxGridAxisCells + 1) * c_cell;
		CheckThrows<std::runtime_error>([&] { buildBox(MakeBox("Long", { 0.0f, 0.0f, 0.0f }, { axisLength, 0.1f, 1.0f })); }, "columns along x",
			"a floor longer than the limit along x");
		CheckThrows<std::runtime_error>([&] { buildBox(MakeBox("Deep", { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.1f, axisLength })); }, "columns along z",
			"a floor longer than the limit along z");
		const float side = static_cast<float>(std::sqrt(static_cast<double>(Navigation::c_maxGridColumns)) + 1.0) * c_cell;
		CheckThrows<std::runtime_error>([&] { buildBox(MakeBox("Wide", { 0.0f, 0.0f, 0.0f }, { side, 0.1f, side })); }, "columns, more than",
			"a floor with more columns than the limit");
		const float tall = static_cast<float>(Navigation::c_maxGridHeightCells + 1) * c_cellHeight;
		CheckThrows<std::runtime_error>([&] { buildBox(MakeBox("Tall", { 0.0f, 0.0f, 0.0f }, { 1.0f, tall, 1.0f })); }, "cells along y",
			"a box taller than the limit");
		CheckThrows<std::runtime_error>([&] { buildBox({ { 3e38f, 0.0f, 0.0f }, c_identity, { 3e38f, 0.5f, 0.5f }, "Huge" }); }, "range of float",
			"a box beyond the range of float");
		Settings tallAgent = c_settings;
		tallAgent.agentHeight = static_cast<float>(Navigation::c_maxGridHeightCells + 1) * c_cellHeight;
		CheckThrows<std::runtime_error>([&] { NavMesh mesh(tallAgent, {}, {}, {}); }, "agent height", "an agent taller than the grid limit");
		Settings wideAgent = c_settings;
		wideAgent.agentRadius = static_cast<float>(Navigation::c_maxGridAxisCells + 1) * c_cell;
		CheckThrows<std::runtime_error>([&] { NavMesh mesh(wideAgent, {}, {}, {}); }, "agent radius", "an agent wider than the grid limit");

		// Slabs 1 cell thick with gaps of 3 cells over 100 by 100 columns: each slab adds a span to every column, even if rounding
		// grows each slab by a cell at both ends.
		constexpr int columns = 100;
		const int slabs = static_cast<int>(Navigation::c_maxSpans / (columns * columns)) + 1;
		std::vector<Box> stack;
		for (int slab = 0; slab < slabs; slab++)
		{
			const float bottom = static_cast<float>(4 * slab) * c_cellHeight;
			stack.push_back(MakeBox("Slab", { 0.0f, bottom, 0.0f }, { columns * c_cell, bottom + c_cellHeight, columns * c_cell }));
		}
		CheckThrows<std::runtime_error>([&] { NavMesh mesh(c_settings, stack, {}, {}); }, std::format("limit of {} spans", Navigation::c_maxSpans),
			"more spans than the limit");
		stack.pop_back();
		stack.resize(stack.size() / 2);
		Check(NavMesh(c_settings, stack, {}, {}).GetPolygonCount() > 0, "half as many slabs stay within the limit");
	}

	// The demo floor with a platform reached by a ramp at the left, another reached by stairs at the right, a box and a sphere.
	std::vector<Box> MakeDemoBoxes()
	{
		std::vector<Box> boxes = {
			MakeBox("Floor", { -2.0f, -0.61f, -1.2f }, { 2.0f, -0.51f, 0.8f }),
			MakeBox("Left platform", { -1.6f, -0.51f, -1.2f }, { -0.4f, -0.36f, -0.7f }),
			MakeBox("Right platform", { 0.6f, -0.51f, -1.2f }, { 1.6f, -0.36f, -0.7f }),
			MakeBox("Crate", { -0.15f, -0.51f, 0.1f }, { 0.15f, -0.21f, 0.4f }),
		};
		for (int step = 1; step <= 2; step++)
		{
			const float front = -0.7f + 0.12f * static_cast<float>(3 - step);
			boxes.push_back(MakeBox("Step", { 0.9f, -0.51f, front - 0.12f }, { 1.3f, -0.51f + 0.05f * static_cast<float>(step), front }));
		}
		// Turned a quarter around y, so that it rises toward -z onto the left platform.
		Box ramp = MakeRamp("Ramp", 0.0f, 0.56f, 0.15f, 0.2f);
		const Math::Quaternion toZ = Math::QuaternionFromAxisAngle(c_up, std::numbers::pi_v<float> / 2.0f);
		ramp.center = Math::Rotate(ramp.center, toZ) + Vector3{ -1.0f, -0.51f, -0.14f };
		ramp.rotation = Math::Normalize(ramp.rotation * toZ);
		boxes.push_back(ramp);
		return boxes;
	}

	void TestDeterminism()
	{
		constexpr Settings demoSettings = { 0.025f, 0.01f, 0.1f, 0.3f, 0.06f, 35.0f };
		const std::vector<Box> boxes = MakeDemoBoxes();
		const Sphere sphere = { { 0.5f, -0.36f, 0.3f }, 0.15f, "Ball" };
		const NavMesh first(demoSettings, boxes, { &sphere, 1 }, {});
		const NavMesh second(demoSettings, boxes, { &sphere, 1 }, {});
		CheckMesh(first, "demo");
		Check(first.GetPolygonCount() == second.GetPolygonCount(), "the same shapes make the same number of polygons");
		bool same = first.GetPolygonCount() == second.GetPolygonCount();
		for (size_t polygon = 0; same && polygon < first.GetPolygonCount(); polygon++)
		{
			const std::span<const Vector3> a = first.GetPolygonVertices(polygon);
			const std::span<const Vector3> b = second.GetPolygonVertices(polygon);
			const std::span<const int32_t> na = first.GetPolygonNeighbors(polygon);
			const std::span<const int32_t> nb = second.GetPolygonNeighbors(polygon);
			same = a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size_bytes()) == 0 &&
				std::memcmp(na.data(), nb.data(), na.size_bytes()) == 0;
		}
		Check(same, "the same shapes make the same polygons to the bit");

		// Down the ramp, around the crate, up the stairs.
		constexpr Vector3 leftPlatform = { -1.3f, -0.36f, -0.95f };
		constexpr Vector3 rightPlatform = { 1.3f, -0.36f, -0.95f };
		constexpr Vector3 front = { 0.0f, -0.51f, 0.55f };
		for (const auto& [start, end] : { std::pair{ leftPlatform, rightPlatform }, std::pair{ front, leftPlatform }, std::pair{ rightPlatform, front } })
		{
			const std::optional<Path> a = FindCheckedPath(first, start, end, "demo path");
			const std::optional<Path> b = second.FindPath(start, end);
			Check(a.has_value(), std::format("the demo has a path from ({}, {}) to ({}, {})", start.x, start.z, end.x, end.z));
			Check(a.has_value() == b.has_value() && (!a || (a->size() == b->size() && std::memcmp(a->data(), b->data(), a->size() * sizeof(Vector3)) == 0)),
				"the same query on the same shapes gives the same path to the bit");
		}
	}
}

int main()
{
	try
	{
		TestFlatFloor();
		TestBoxObstacle();
		TestSlopes();
		TestStairs();
		TestLowObstacles();
		TestLowCeiling();
		TestSeparateFloors();
		TestTurnedFloorAndSphere();
		TestTriangles();
		TestStraightAcrossPolygons();
		TestBridge();
		TestFunnelCorners();
		TestObstacleField();
		TestRandomScenes();
		TestOffMesh();
		TestExclusions();
		TestBuildTime();
		TestInvalidInput();
		TestLimits();
		TestDeterminism();
	}
	catch (const std::exception& exception)
	{
		std::printf("FAILED with an exception: %s\n", exception.what());
		return 1;
	}

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
