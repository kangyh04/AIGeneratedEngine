#include "SpatialModule.h"

#include "..\Meshes\MeshFile.h"
#include "..\Physics\CharacterController.h"
#include "..\Physics\Collider.h"
#include "..\Scene\AssetPath.h"
#include "..\Scene\Level.h"
#include "..\Scene\MeshInstances.h"
#include "..\Scene\MeshRenderer.h"
#include "..\Scene\SkinnedMeshRenderer.h"
#include "..\Scene\World.h"
#include "..\Sprites\Sprite.h"
#include "..\Sprites\SpriteSheet.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

namespace Spatial
{
	namespace
	{
		// Bounds reach further by this part of their distance from the origin, so that the rounding of the sums here and of the
		// transforms on the GPU leaves no vertex outside them.
		constexpr float c_roundingMargin = 1e-5f;

		// The cube of a MeshRenderer without a mesh file.
		constexpr Bounds c_unitCube = { { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } };

		constexpr int c_translationRow = 3;

		Math::Vector3 Row(const Math::Matrix4x4& matrix, int row)
		{
			return { matrix.m[row][0], matrix.m[row][1], matrix.m[row][2] };
		}

		bool IsFinite(const Math::Vector3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		// The box that reaches from the center by `reach` along each axis, and by the rounding margin further.
		Bounds Around(const Math::Vector3& center, const Math::Vector3& reach)
		{
			const Math::Vector3 grown = {
				reach.x + (std::abs(center.x) + reach.x) * c_roundingMargin,
				reach.y + (std::abs(center.y) + reach.y) * c_roundingMargin,
				reach.z + (std::abs(center.z) + reach.z) * c_roundingMargin };
			return { center - grown, center + grown };
		}

		// The box along the world axes around a box of a space that the matrix takes into the world: the half extents through the
		// absolute values of the matrix.
		Bounds Transform(const Bounds& box, const Math::Matrix4x4& matrix)
		{
			const Math::Vector3 center = (box.min + box.max) * 0.5f;
			const Math::Vector3 half = (box.max - box.min) * 0.5f;
			const auto reach = [&](int column)
			{
				return std::abs(half.x * matrix.m[0][column]) + std::abs(half.y * matrix.m[1][column]) + std::abs(half.z * matrix.m[2][column]);
			};
			return Around(Math::TransformPoint(center, matrix), { reach(0), reach(1), reach(2) });
		}

		bool Same(const Bounds& a, const Bounds& b)
		{
			return a.min.x == b.min.x && a.min.y == b.min.y && a.min.z == b.min.z && a.max.x == b.max.x && a.max.y == b.max.y &&
				a.max.z == b.max.z;
		}

		void Grow(std::optional<Bounds>& bounds, const Bounds& more)
		{
			bounds = bounds ? Union(*bounds, more) : more;
		}

		// The squared distance from the point to the box, 0 inside it.
		double DistanceSquared(const Math::Vector3& point, const Bounds& box)
		{
			const auto axis = [](float coordinate, float low, float high)
			{
				const double outside = std::max({ static_cast<double>(low) - coordinate, 0.0, static_cast<double>(coordinate) - high });
				return outside * outside;
			};
			return axis(point.x, box.min.x, box.max.x) + axis(point.y, box.min.y, box.max.y) + axis(point.z, box.min.z, box.max.z);
		}

		[[noreturn]] void ThrowNotFinite(std::string_view what, const Math::Vector3& point)
		{
			throw std::invalid_argument(std::format("The {} ({}, {}, {}) is not finite.", what, point.x, point.y, point.z));
		}

		struct LoadedMesh
		{
			Bounds bounds;	// Of all vertices, in the space of the mesh.
			Meshes::Skeleton skeleton;
			// Of the vertices that each joint moves with a weight above 0, in the space of the mesh; nothing for a joint that moves none.
			std::vector<std::optional<Bounds>> jointBounds;
		};

		class SpatialIndex final : public SpatialModule
		{
		public:
			SpatialIndex(Scene::World& world, std::filesystem::path assetRoot) :
				m_world(world),
				m_assetRoot(std::move(assetRoot))
			{
			}

			void EndUpdate() override
			{
				Refresh();
			}

			void FindInSphere(const Math::Vector3& center, float radius, std::vector<Scene::GameObject*>& gameObjects) override
			{
				if (!IsFinite(center))
				{
					ThrowNotFinite("center of the sphere", center);
				}
				if (!(radius >= 0.0f && radius <= FLT_MAX))
				{
					throw std::invalid_argument(std::format("The sphere has the radius {} instead of a finite 0 or more.", radius));
				}
				RefreshAfterDeletes();
				const Math::Vector3 reach = { radius, radius, radius };
				m_octree.FindOverlapping({ center - reach, center + reach }, m_ids);
				const double radiusSquared = static_cast<double>(radius) * radius;
				gameObjects.clear();
				for (const uint32_t id : m_ids)
				{
					if (DistanceSquared(center, m_bounds[id]) <= radiusSquared)
					{
						gameObjects.push_back(m_gameObjects[id]);
					}
				}
			}

			void FindInBox(const Bounds& box, std::vector<Scene::GameObject*>& gameObjects) override
			{
				if (!IsFinite(box.min) || !IsFinite(box.max))
				{
					throw std::invalid_argument(std::format("The box from ({}, {}, {}) to ({}, {}, {}) is not finite.", box.min.x, box.min.y,
						box.min.z, box.max.x, box.max.y, box.max.z));
				}
				if (!(box.min.x <= box.max.x && box.min.y <= box.max.y && box.min.z <= box.max.z))
				{
					throw std::invalid_argument(std::format("The box from ({}, {}, {}) to ({}, {}, {}) has its min above its max on an axis.",
						box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z));
				}
				RefreshAfterDeletes();
				m_octree.FindOverlapping(box, m_ids);
				gameObjects.clear();
				for (const uint32_t id : m_ids)
				{
					gameObjects.push_back(m_gameObjects[id]);
				}
			}

			Scene::GameObject* FindNearest(const Math::Vector3& point, float maxDistance,
				const std::function<bool(const Scene::GameObject&)>& filter) override
			{
				if (!IsFinite(point))
				{
					ThrowNotFinite("point", point);
				}
				if (!(maxDistance >= 0.0f))
				{
					throw std::invalid_argument(std::format("The nearest game object has the maximum distance {} instead of 0 or more.",
						maxDistance));
				}
				if (!filter)
				{
					throw std::invalid_argument("The nearest game object has an empty filter.");
				}
				RefreshAfterDeletes();
				const Math::Vector3 reach = { maxDistance, maxDistance, maxDistance };
				m_octree.FindOverlapping({ point - reach, point + reach }, m_ids);
				const double maxDistanceSquared = static_cast<double>(maxDistance) * maxDistance;
				Scene::GameObject* nearest = nullptr;
				double nearestSquared = 0.0;
				for (const uint32_t id : m_ids)
				{
					const double distanceSquared = DistanceSquared(point, m_bounds[id]);
					// Strictly nearer, so that of game objects equally near the first in order stays.
					if (distanceSquared <= maxDistanceSquared && (nearest == nullptr || distanceSquared < nearestSquared) && filter(*m_gameObjects[id]))
					{
						nearest = m_gameObjects[id];
						nearestSquared = distanceSquared;
					}
				}
				return nearest;
			}

			std::span<Scene::GameObject* const> GetGameObjects() override
			{
				RefreshAfterDeletes();
				return m_gameObjects;
			}

			std::span<const Bounds> GetBounds() override
			{
				RefreshAfterDeletes();
				return m_bounds;
			}

			std::span<const Bounds> GetInstanceBounds(uint32_t index) override
			{
				RefreshAfterDeletes();
				return std::span(m_instanceBounds).subspan(m_firstInstanceBounds[index], m_firstInstanceBounds[index + 1] - m_firstInstanceBounds[index]);
			}

			void FindInFrustum(const Frustum& frustum, std::vector<uint32_t>& indices) override
			{
				RefreshAfterDeletes();
				m_octree.FindInFrustum(frustum, indices);
			}

		private:
			void RefreshAfterDeletes()
			{
				if (m_refreshedAtDeleteCount != m_world.GetDeleteCount())
				{
					Refresh();
				}
			}

			// The index keeps an item for each active game object at its place in the order of the world, so that the ids that the
			// octree finds sort in that order. When game objects come, go or change places, the items move to the bounds of the game
			// objects that now have their places.
			void Refresh()
			{
				m_refreshedAtDeleteCount.reset();
				PreloadLevels();
				m_instanceBounds.clear();
				m_firstInstanceBounds.assign(1, 0);
				uint32_t count = 0;
				for (const std::unique_ptr<Scene::Level>& level : m_world.GetLevels())
				{
					for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
					{
						if (!gameObject->IsActiveInHierarchy())
						{
							continue;
						}
						const Bounds bounds = ComputeBounds(*gameObject);
						m_firstInstanceBounds.push_back(static_cast<uint32_t>(m_instanceBounds.size()));
						const uint32_t index = count++;
						if (index < m_gameObjects.size())
						{
							m_gameObjects[index] = gameObject.get();
							Bounds& kept = m_bounds[index];
							if (!Same(kept, bounds))
							{
								m_octree.Move(m_handles[index], bounds);
								kept = bounds;
							}
						}
						else
						{
							m_gameObjects.push_back(gameObject.get());
							m_handles.push_back(m_octree.Add(index, bounds));
							m_bounds.push_back(bounds);
						}
					}
				}
				for (size_t index = count; index < m_handles.size(); index++)
				{
					m_octree.Remove(m_handles[index]);
				}
				m_gameObjects.resize(count);
				m_handles.resize(count);
				m_bounds.resize(count);
				m_refreshedAtDeleteCount = m_world.GetDeleteCount();
			}

			// Loads the meshes of the levels that no refresh has seen, also of what is not active or enabled, so that showing it later
			// reads no mesh file.
			void PreloadLevels()
			{
				uint64_t newest = m_preloadedLevel;
				for (const std::unique_ptr<Scene::Level>& level : m_world.GetLevels())
				{
					if (level->GetNumber() <= m_preloadedLevel)
					{
						continue;
					}
					newest = std::max(newest, level->GetNumber());
					for (const std::unique_ptr<Scene::GameObject>& gameObject : level->GetGameObjects())
					{
						for (const std::unique_ptr<Scene::Component>& component : gameObject->GetComponents())
						{
							const Scene::Component* const base = component.get();
							if (const auto* const renderer = dynamic_cast<const Scene::MeshRenderer*>(base); renderer != nullptr && !renderer->mesh.empty())
							{
								GetMesh(renderer->mesh);
							}
							else if (const auto* const skinned = dynamic_cast<const Scene::SkinnedMeshRenderer*>(base); skinned != nullptr && !skinned->mesh.empty())
							{
								GetMesh(skinned->mesh);
							}
						}
					}
				}
				// Only after all loaded, so that the next refresh tries again after one that threw.
				m_preloadedLevel = newest;
			}

			// shortcut: computes the bounds of every active game object in every frame, also of those that did not move; mark the
			// transforms and components that change if worlds of many game objects make EndUpdate slow.
			Bounds ComputeBounds(const Scene::GameObject& gameObject)
			{
				const Math::Matrix4x4 world = gameObject.transform.GetWorldMatrix();
				// Where the MeshRenderer and the colliders are: at the game object, or at each object of its MeshInstances.
				const Scene::MeshInstances* const instances = gameObject.GetComponent<Scene::MeshInstances>();
				m_places.clear();
				if (instances != nullptr)
				{
					const uint32_t count = instances->GetCount();
					for (uint32_t object = 0; object < count; object++)
					{
						m_places.push_back(instances->GetLocalMatrix(object) * world);
					}
				}
				else
				{
					m_places.push_back(world);
				}
				const Scene::MeshRenderer* const firstRenderer = gameObject.GetComponent<Scene::MeshRenderer>();
				std::optional<Bounds> bounds;
				const auto growAtPlaces = [&](const Bounds& local, bool instanceBounds)
				{
					for (const Math::Matrix4x4& place : m_places)
					{
						const Bounds placed = Transform(local, place);
						Grow(bounds, placed);
						if (instanceBounds)
						{
							m_instanceBounds.push_back(placed);
						}
					}
				};

				for (const std::unique_ptr<Scene::Component>& component : gameObject.GetComponents())
				{
					const Scene::Component* const base = component.get();
					if (!base->enabled)
					{
						continue;
					}
					if (const auto* const renderer = dynamic_cast<const Scene::MeshRenderer*>(base))
					{
						growAtPlaces(renderer->mesh.empty() ? c_unitCube : GetMesh(renderer->mesh).bounds, instances != nullptr && renderer == firstRenderer);
					}
					else if (const auto* const skinned = dynamic_cast<const Scene::SkinnedMeshRenderer*>(base))
					{
						if (!skinned->mesh.empty())
						{
							Grow(bounds, SkinnedBounds(*skinned, world));
						}
					}
					else if (const auto* const sprite = dynamic_cast<const Sprites::SpriteRenderer*>(base))
					{
						if (!sprite->sheet.empty())
						{
							Grow(bounds, SpriteBounds(*sprite, world));
						}
					}
					else if (const auto* const box = dynamic_cast<const Physics::BoxCollider*>(base))
					{
						const Math::Vector3 half = box->size * 0.5f;
						growAtPlaces({ half * -1.0f, half }, false);
					}
					else if (const auto* const sphere = dynamic_cast<const Physics::SphereCollider*>(base))
					{
						for (const Math::Matrix4x4& place : m_places)
						{
							// Physics scales the radius by the largest scale factor.
							const float scale = std::max({ Math::Length(Row(place, 0)), Math::Length(Row(place, 1)), Math::Length(Row(place, 2)) });
							const float reach = std::abs(sphere->radius) * scale;
							Grow(bounds, Around(Row(place, c_translationRow), { reach, reach, reach }));
						}
					}
					else if (const auto* const controller = dynamic_cast<const Physics::CharacterController*>(base))
					{
						// Upright and unscaled whatever the transform.
						const float radius = std::abs(controller->radius);
						const float halfHeight = std::max(0.5f * std::abs(controller->height), radius);
						Grow(bounds, Around(Row(world, c_translationRow), { radius, halfHeight, radius }));
					}
					else if (const auto* const meshCollider = dynamic_cast<const Physics::MeshCollider*>(base))
					{
						const Physics::CollisionMesh* const mesh = meshCollider->GetCollisionMesh();
						if (mesh != nullptr && !mesh->triangles.nodes.empty())
						{
							growAtPlaces(mesh->triangles.nodes.front().bounds, false);
						}
					}
				}
				if (!bounds)
				{
					const Math::Vector3 position = Row(world, c_translationRow);
					return { position, position };
				}
				return *bounds;
			}

			// The box of each joint moved by its joint matrix in the pose that the graphics module draws: a skinned vertex is a
			// weighted mean of where the joint matrices of its joints put it, so it lies in the union of those boxes.
			Bounds SkinnedBounds(const Scene::SkinnedMeshRenderer& renderer, const Math::Matrix4x4& world)
			{
				const LoadedMesh& mesh = GetMesh(renderer.mesh);
				const std::vector<Meshes::Joint>& joints = mesh.skeleton.joints;
				if (joints.empty())
				{
					throw std::runtime_error(std::format("The mesh {} of a SkinnedMeshRenderer has no skeleton.", renderer.mesh));
				}
				std::span<const Meshes::JointPose> poses = renderer.poses;
				if (renderer.poseMesh != renderer.mesh || poses.size() != joints.size())
				{
					m_bindPoses.clear();
					std::ranges::transform(joints, std::back_inserter(m_bindPoses), &Meshes::Joint::bind);
					poses = m_bindPoses;
				}
				m_jointMatrices.resize(joints.size());
				Meshes::ComputeJointMatrices(mesh.skeleton, poses, m_jointMatrices);
				std::optional<Bounds> bounds;
				for (size_t joint = 0; joint < joints.size(); joint++)
				{
					if (mesh.jointBounds[joint])
					{
						Grow(bounds, Transform(*mesh.jointBounds[joint], m_jointMatrices[joint] * world));
					}
				}
				// Each vertex has a joint with a weight above 0, as its weights add up to 1.
				return *bounds;
			}

			Bounds SpriteBounds(const Sprites::SpriteRenderer& sprite, const Math::Matrix4x4& world)
			{
				const Scene::GameObject& gameObject = sprite.GetGameObject();
				if (!(sprite.pixelsPerUnit > 0.0f && sprite.pixelsPerUnit <= FLT_MAX))
				{
					throw std::runtime_error(std::format("The SpriteRenderer of the game object \"{}\" has the pixelsPerUnit {}, which is not "
						"finite and more than 0.", gameObject.name, sprite.pixelsPerUnit));
				}
				const Sprites::SpriteFrame* const frame = GetSheet(sprite.sheet).FindFrame(sprite.frame);
				if (frame == nullptr)
				{
					throw std::runtime_error(std::format("The sprite sheet {} has no frame \"{}\".", sprite.sheet, sprite.frame));
				}
				// The frame around its pivot, y up, as the graphics module places it.
				const float width = static_cast<float>(frame->width) / sprite.pixelsPerUnit;
				const float height = static_cast<float>(frame->height) / sprite.pixelsPerUnit;
				const float left = -frame->pivot.x * width;
				const float right = (1.0f - frame->pivot.x) * width;
				const float bottom = (frame->pivot.y - 1.0f) * height;
				const float top = frame->pivot.y * height;
				if (!sprite.billboard)
				{
					return Transform({ { std::min(left, right), std::min(bottom, top), 0.0f }, { std::max(left, right), std::max(bottom, top), 0.0f } }, world);
				}
				// A billboard turns its frame, scaled along the axes of its game object, around its position: any turn keeps the
				// corners within this distance.
				const float reachX = std::max(std::abs(left), std::abs(right)) * Math::Length(Row(world, 0));
				const float reachY = std::max(std::abs(bottom), std::abs(top)) * Math::Length(Row(world, 1));
				const float reach = std::sqrt(reachX * reachX + reachY * reachY);
				return Around(Row(world, c_translationRow), { reach, reach, reach });
			}

			const LoadedMesh& GetMesh(const std::string& path)
			{
				if (const auto found = m_meshes.find(path); found != m_meshes.end())
				{
					return found->second;
				}
				Meshes::MeshData data = Meshes::LoadMeshFile(Scene::AssetFilePath(m_assetRoot, path));
				// A mesh file has at least one vertex.
				Bounds bounds = { data.vertices.front().position, data.vertices.front().position };
				for (const Meshes::MeshVertex& vertex : data.vertices)
				{
					bounds = Union(bounds, vertex.position);
				}
				std::vector<std::optional<Bounds>> jointBounds(data.skeleton.joints.size());
				for (size_t vertex = 0; vertex < data.skin.size(); vertex++)
				{
					const Meshes::SkinVertex& skin = data.skin[vertex];
					for (uint32_t slot = 0; slot < Meshes::c_jointsPerVertex; slot++)
					{
						if (skin.weights[slot] > 0.0f)
						{
							const uint32_t joint = (skin.joints >> (slot * Meshes::c_jointIndexBits)) & Meshes::c_jointIndexMask;
							const Math::Vector3& position = data.vertices[vertex].position;
							Grow(jointBounds[joint], { position, position });
						}
					}
				}
				return m_meshes.emplace(path, LoadedMesh{ bounds, std::move(data.skeleton), std::move(jointBounds) }).first->second;
			}

			const Sprites::SpriteSheet& GetSheet(const std::string& path)
			{
				if (const auto found = m_sheets.find(path); found != m_sheets.end())
				{
					return found->second;
				}
				return m_sheets.emplace(path, Sprites::SpriteSheet::LoadFile(Scene::AssetFilePath(m_assetRoot, path))).first->second;
			}

			Scene::World& m_world;
			std::filesystem::path m_assetRoot;
			Octree m_octree;

			// For each place, the game object, its item in the octree and its bounds.
			std::vector<Scene::GameObject*> m_gameObjects;
			std::vector<int32_t> m_handles;
			std::vector<Bounds> m_bounds;
			// GetInstanceBounds of the game object at each index: from m_firstInstanceBounds[index] to the next.
			std::vector<Bounds> m_instanceBounds;
			std::vector<uint32_t> m_firstInstanceBounds;
			// The delete count of the world at the last refresh, or nothing before the first and after one that threw.
			std::optional<uint64_t> m_refreshedAtDeleteCount;
			// The largest Scene::Level::GetNumber of the levels that PreloadLevels loaded.
			uint64_t m_preloadedLevel = 0;

			// By asset path.
			std::map<std::string, LoadedMesh, std::less<>> m_meshes;
			std::map<std::string, Sprites::SpriteSheet, std::less<>> m_sheets;

			// Kept so that their memory is reused.
			std::vector<uint32_t> m_ids;
			std::vector<Math::Matrix4x4> m_places;	// Of ComputeBounds.
			std::vector<Meshes::JointPose> m_bindPoses;
			std::vector<Math::Matrix4x4> m_jointMatrices;
		};
	}

	std::unique_ptr<SpatialModule> CreateSpatialModule(Scene::World& world, std::filesystem::path assetRoot)
	{
		return std::make_unique<SpatialIndex>(world, std::move(assetRoot));
	}
}
