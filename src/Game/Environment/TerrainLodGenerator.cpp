#include "TerrainLodGenerator.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <thread>
using namespace DawnEngine;

namespace {
	void ClusterSortedCoords(std::vector<float>& coords, float tolerance) {
		if (coords.empty()) {
			return;
		}
		std::sort(coords.begin(), coords.end());
		std::vector<float> uniqueCoords;
		uniqueCoords.reserve(coords.size());

		float groupSum = coords[0];
		float groupAnchor = coords[0];
		int groupCount = 1;
		for (size_t i = 1; i < coords.size(); ++i) {
			if (coords[i] - groupAnchor <= tolerance) {
				groupSum += coords[i];
				++groupCount;
			} else {
				uniqueCoords.push_back(groupSum / static_cast<float>(groupCount));
				groupAnchor = coords[i];
				groupSum = coords[i];
				groupCount = 1;
			}
		}
		uniqueCoords.push_back(groupSum / static_cast<float>(groupCount));
		coords = std::move(uniqueCoords);
	}

	int FindNearestCoordIndex(const std::vector<float>& sortedCoords, float value) {
		if (sortedCoords.empty()) {
			return -1;
		}
		auto it = std::lower_bound(sortedCoords.begin(), sortedCoords.end(), value);
		if (it == sortedCoords.begin()) {
			return 0;
		}
		if (it == sortedCoords.end()) {
			return static_cast<int>(sortedCoords.size()) - 1;
		}
		const float hiVal = *it;
		const float loVal = *(it - 1);
		return (std::abs(value - loVal) <= std::abs(hiVal - value))
			? static_cast<int>((it - 1) - sortedCoords.begin())
			: static_cast<int>(it - sortedCoords.begin());
	}

	std::vector<uint32_t> BuildSampleIndices(uint32_t count, uint32_t stride) {
		std::vector<uint32_t> samples;
		if (count < 2) {
			return samples;
		}
		const uint32_t safeStride = (std::max)(1u, stride);
		for (uint32_t i = 0; i < count; i += safeStride) {
			samples.push_back(i);
		}
		if (samples.back() != count - 1) {
			samples.push_back(count - 1);
		}
		return samples;
	}

	void AppendGridAndSkirtIndices(
		std::vector<Model::VertexData>& vertices,
		std::vector<uint32_t>& indices,
		uint32_t nx,
		uint32_t nz,
		float skirtDepth) {
		if (nx < 2 || nz < 2) {
			return;
		}

		// 1. 地形本体グリッド三角形 (DirectX 左手系 CW 巻き順)
		indices.reserve(static_cast<size_t>(nx - 1) * static_cast<size_t>(nz - 1) * 6 +
			(skirtDepth > 0.0f ? static_cast<size_t>(nx + nz) * 12 : 0));

		for (uint32_t iz = 0; iz + 1 < nz; ++iz) {
			for (uint32_t ix = 0; ix + 1 < nx; ++ix) {
				const uint32_t v00 = iz * nx + ix;
				const uint32_t v10 = iz * nx + (ix + 1);
				const uint32_t v01 = (iz + 1) * nx + ix;
				const uint32_t v11 = (iz + 1) * nx + (ix + 1);

				indices.push_back(v00);
				indices.push_back(v01);
				indices.push_back(v11);

				indices.push_back(v00);
				indices.push_back(v11);
				indices.push_back(v10);
			}
		}

		if (skirtDepth <= 0.0f) {
			return;
		}

		// 2. チャンク境界クラック防止用のエッジスカート (4辺)
		auto addSkirtStrip = [&](const std::vector<uint32_t>& borderVerts, bool flipWinding) {
			if (borderVerts.size() < 2) {
				return;
			}
			const uint32_t skirtStart = static_cast<uint32_t>(vertices.size());
			vertices.reserve(vertices.size() + borderVerts.size());
			for (uint32_t srcIdx : borderVerts) {
				Model::VertexData sv = vertices[srcIdx];
				sv.position.y -= skirtDepth;
				vertices.push_back(sv);
			}

			for (size_t i = 0; i + 1 < borderVerts.size(); ++i) {
				const uint32_t vA = borderVerts[i];
				const uint32_t vB = borderVerts[i + 1];
				const uint32_t sA = skirtStart + static_cast<uint32_t>(i);
				const uint32_t sB = skirtStart + static_cast<uint32_t>(i + 1);

				if (!flipWinding) {
					indices.push_back(vA);
					indices.push_back(vB);
					indices.push_back(sB);

					indices.push_back(vA);
					indices.push_back(sB);
					indices.push_back(sA);
				} else {
					indices.push_back(vA);
					indices.push_back(sB);
					indices.push_back(vB);

					indices.push_back(vA);
					indices.push_back(sA);
					indices.push_back(sB);
				}
			}
		};

		// -Z 辺 (iz == 0, ix ascending): 外向き法線 -Z -> flipWinding = false
		std::vector<uint32_t> edge;
		edge.reserve((std::max)(nx, nz));
		for (uint32_t ix = 0; ix < nx; ++ix) {
			edge.push_back(ix);
		}
		addSkirtStrip(edge, false);

		// +Z 辺 (iz == nz - 1, ix ascending): 外向き法線 +Z -> flipWinding = true
		edge.clear();
		for (uint32_t ix = 0; ix < nx; ++ix) {
			edge.push_back((nz - 1) * nx + ix);
		}
		addSkirtStrip(edge, true);

		// -X 辺 (ix == 0, iz ascending): 外向き法線 -X -> flipWinding = true
		edge.clear();
		for (uint32_t iz = 0; iz < nz; ++iz) {
			edge.push_back(iz * nx);
		}
		addSkirtStrip(edge, true);

		// +X 辺 (ix == nx - 1, iz ascending): 外向き法線 +X -> flipWinding = false
		edge.clear();
		for (uint32_t iz = 0; iz < nz; ++iz) {
			edge.push_back(iz * nx + (nx - 1));
		}
		addSkirtStrip(edge, false);
	}

	void FinalizeLodMetadata(
		const Model::ModelData& lod0,
		uint32_t lodLevel,
		Model::ModelData& outLod) {
		if (!lod0.materials.empty()) {
			outLod.materials = lod0.materials;
		} else {
			outLod.materials.push_back(Model::MaterialData{});
		}

		outLod.rootNode = Model::Node{};
		outLod.rootNode.name = lod0.rootNode.name.empty() ? "RootNode" : lod0.rootNode.name;

		Model::Node childNode;
		childNode.name = "LOD" + std::to_string(lodLevel);
		Model::MeshInfo meshInfo{};
		meshInfo.indexOffset = 0;
		meshInfo.indexCount = static_cast<uint32_t>(outLod.indices.size());
		meshInfo.materialIndex = 0;
		childNode.meshes.push_back(meshInfo);

		outLod.rootNode.children.push_back(std::move(childNode));
	}

	bool TryBuildRegularGridLod(
		const Model::ModelData& lod0,
		float minX,
		float maxX,
		float minZ,
		float maxZ,
		const TerrainLodLevelSpec& spec,
		Model::ModelData& outLod) {
		const size_t vertCount = lod0.vertices.size();
		if (vertCount < 4) {
			return false;
		}

		std::vector<float> uniqueX;
		std::vector<float> uniqueZ;
		uniqueX.reserve(vertCount);
		uniqueZ.reserve(vertCount);

		float vMinX = (std::numeric_limits<float>::max)();
		float vMaxX = std::numeric_limits<float>::lowest();
		float vMinZ = (std::numeric_limits<float>::max)();
		float vMaxZ = std::numeric_limits<float>::lowest();

		for (const auto& v : lod0.vertices) {
			uniqueX.push_back(v.position.x);
			uniqueZ.push_back(v.position.z);
			vMinX = (std::min)(vMinX, v.position.x);
			vMaxX = (std::max)(vMaxX, v.position.x);
			vMinZ = (std::min)(vMinZ, v.position.z);
			vMaxZ = (std::max)(vMaxZ, v.position.z);
		}

		const float spanX = (std::max)(maxX - minX, vMaxX - vMinX);
		const float spanZ = (std::max)(maxZ - minZ, vMaxZ - vMinZ);
		const float tolX = (std::max)(0.05f, spanX * 0.001f);
		const float tolZ = (std::max)(0.05f, spanZ * 0.001f);

		ClusterSortedCoords(uniqueX, tolX);
		ClusterSortedCoords(uniqueZ, tolZ);

		const uint32_t nx = static_cast<uint32_t>(uniqueX.size());
		const uint32_t nz = static_cast<uint32_t>(uniqueZ.size());
		if (nx < 2 || nz < 2 || static_cast<size_t>(nx) * static_cast<size_t>(nz) != vertCount) {
			return false;
		}

		std::vector<uint32_t> grid(vertCount, UINT32_MAX);
		for (uint32_t vi = 0; vi < static_cast<uint32_t>(vertCount); ++vi) {
			const auto& pos = lod0.vertices[vi].position;
			const int ix = FindNearestCoordIndex(uniqueX, pos.x);
			const int iz = FindNearestCoordIndex(uniqueZ, pos.z);
			if (ix < 0 || iz < 0) {
				return false;
			}
			const size_t slot = static_cast<size_t>(iz) * static_cast<size_t>(nx) + static_cast<size_t>(ix);
			if (grid[slot] != UINT32_MAX) {
				return false;
			}
			grid[slot] = vi;
		}

		const std::vector<uint32_t> sampleX = BuildSampleIndices(nx, spec.gridStride);
		const std::vector<uint32_t> sampleZ = BuildSampleIndices(nz, spec.gridStride);
		if (sampleX.size() < 2 || sampleZ.size() < 2) {
			return false;
		}

		const uint32_t outNx = static_cast<uint32_t>(sampleX.size());
		const uint32_t outNz = static_cast<uint32_t>(sampleZ.size());

		outLod = Model::ModelData{};
		outLod.vertices.reserve(static_cast<size_t>(outNx) * static_cast<size_t>(outNz) +
			(spec.skirtDepth > 0.0f ? static_cast<size_t>(outNx + outNz) * 2 : 0));

		for (uint32_t iz : sampleZ) {
			for (uint32_t ix : sampleX) {
				const uint32_t srcIdx = grid[static_cast<size_t>(iz) * static_cast<size_t>(nx) + static_cast<size_t>(ix)];
				outLod.vertices.push_back(lod0.vertices[srcIdx]);
			}
		}

		AppendGridAndSkirtIndices(outLod.vertices, outLod.indices, outNx, outNz, spec.skirtDepth);
		FinalizeLodMetadata(lod0, spec.lodLevel, outLod);
		return true;
	}

	bool BuildResampledHeightGridLod(
		const Model::ModelData& lod0,
		float minX,
		float maxX,
		float minZ,
		float maxZ,
		const TerrainLodLevelSpec& spec,
		Model::ModelData& outLod) {
		if (lod0.vertices.empty()) {
			return false;
		}

		float actualMinX = (std::numeric_limits<float>::max)();
		float actualMaxX = std::numeric_limits<float>::lowest();
		float actualMinZ = (std::numeric_limits<float>::max)();
		float actualMaxZ = std::numeric_limits<float>::lowest();
		float minU = (std::numeric_limits<float>::max)();
		float maxU = std::numeric_limits<float>::lowest();
		float minV = (std::numeric_limits<float>::max)();
		float maxV = std::numeric_limits<float>::lowest();

		for (const auto& v : lod0.vertices) {
			actualMinX = (std::min)(actualMinX, v.position.x);
			actualMaxX = (std::max)(actualMaxX, v.position.x);
			actualMinZ = (std::min)(actualMinZ, v.position.z);
			actualMaxZ = (std::max)(actualMaxZ, v.position.z);
			minU = (std::min)(minU, v.texcoord.x);
			maxU = (std::max)(maxU, v.texcoord.x);
			minV = (std::min)(minV, v.texcoord.y);
			maxV = (std::max)(maxV, v.texcoord.y);
		}

		if (maxX > minX + 0.001f && maxZ > minZ + 0.001f) {
			actualMinX = minX;
			actualMaxX = maxX;
			actualMinZ = minZ;
			actualMaxZ = maxZ;
		}

		const float spanX = actualMaxX - actualMinX;
		const float spanZ = actualMaxZ - actualMinZ;
		if (spanX <= 0.001f || spanZ <= 0.001f) {
			return false;
		}

		const uint32_t res = (std::max)(4u, 52u / (std::max)(1u, spec.gridStride));
		const size_t totalSamples = static_cast<size_t>(res) * static_cast<size_t>(res);
		constexpr float kUnsetSentinel = -1.0e8f;
		std::vector<float> heightGrid(totalSamples, kUnsetSentinel);

		float sumY = 0.0f;
		for (const auto& v : lod0.vertices) {
			sumY += v.position.y;
			const float nx = std::clamp((v.position.x - actualMinX) / spanX, 0.0f, 1.0f);
			const float nz = std::clamp((v.position.z - actualMinZ) / spanZ, 0.0f, 1.0f);
			const uint32_t ix = static_cast<uint32_t>(std::round(nx * static_cast<float>(res - 1)));
			const uint32_t iz = static_cast<uint32_t>(std::round(nz * static_cast<float>(res - 1)));
			const size_t idx = static_cast<size_t>(iz) * res + ix;
			if (v.position.y > heightGrid[idx]) {
				heightGrid[idx] = v.position.y;
			}
		}

		const float meanY = sumY / static_cast<float>(lod0.vertices.size());
		for (int pass = 0; pass < 3; ++pass) {
			std::vector<float> next = heightGrid;
			for (uint32_t iz = 0; iz < res; ++iz) {
				for (uint32_t ix = 0; ix < res; ++ix) {
					const size_t idx = static_cast<size_t>(iz) * res + ix;
					if (heightGrid[idx] > kUnsetSentinel * 0.5f) {
						continue;
					}
					float nSum = 0.0f;
					int nCnt = 0;
					for (int dz = -1; dz <= 1; ++dz) {
						for (int dx = -1; dx <= 1; ++dx) {
							const int cx = static_cast<int>(ix) + dx;
							const int cz = static_cast<int>(iz) + dz;
							if (cx < 0 || cx >= static_cast<int>(res) || cz < 0 || cz >= static_cast<int>(res)) {
								continue;
							}
							const float val = heightGrid[static_cast<size_t>(cz) * res + static_cast<size_t>(cx)];
							if (val > kUnsetSentinel * 0.5f) {
								nSum += val;
								++nCnt;
							}
						}
					}
					if (nCnt > 0) {
						next[idx] = nSum / static_cast<float>(nCnt);
					}
				}
			}
			heightGrid = std::move(next);
		}
		for (float& h : heightGrid) {
			if (h <= kUnsetSentinel * 0.5f) {
				h = meanY;
			}
		}

		const float stepX = spanX / static_cast<float>(res - 1);
		const float stepZ = spanZ / static_cast<float>(res - 1);

		outLod = Model::ModelData{};
		outLod.vertices.reserve(totalSamples + (spec.skirtDepth > 0.0f ? static_cast<size_t>(res) * 4 : 0));

		for (uint32_t iz = 0; iz < res; ++iz) {
			const float tz = static_cast<float>(iz) / static_cast<float>(res - 1);
			const float pz = actualMinZ + spanZ * tz;
			const float tv = minV + (maxV - minV) * tz;

			for (uint32_t ix = 0; ix < res; ++ix) {
				const float tx = static_cast<float>(ix) / static_cast<float>(res - 1);
				const float px = actualMinX + spanX * tx;
				const float tu = minU + (maxU - minU) * tx;
				const float py = heightGrid[static_cast<size_t>(iz) * res + ix];

				const uint32_t ixL = (ix > 0) ? (ix - 1) : 0;
				const uint32_t ixR = (ix + 1 < res) ? (ix + 1) : (res - 1);
				const uint32_t izD = (iz > 0) ? (iz - 1) : 0;
				const uint32_t izU = (iz + 1 < res) ? (iz + 1) : (res - 1);

				const float hL = heightGrid[static_cast<size_t>(iz) * res + ixL];
				const float hR = heightGrid[static_cast<size_t>(iz) * res + ixR];
				const float hD = heightGrid[static_cast<size_t>(izD) * res + ix];
				const float hU = heightGrid[static_cast<size_t>(izU) * res + ix];

				const float dxSpan = static_cast<float>(ixR - ixL) * stepX;
				const float dzSpan = static_cast<float>(izU - izD) * stepZ;

				Vector3 normal = {
					(dxSpan > 0.001f) ? -(hR - hL) / dxSpan : 0.0f,
					1.0f,
					(dzSpan > 0.001f) ? -(hU - hD) / dzSpan : 0.0f
				};
				const float nLen = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
				if (nLen > 0.0001f) {
					normal.x /= nLen;
					normal.y /= nLen;
					normal.z /= nLen;
				}

				Model::VertexData v{};
				v.position = { px, py, pz, 1.0f };
				v.texcoord = { tu, tv };
				v.normal = normal;
				v.weight = { 1.0f, 0.0f, 0.0f, 0.0f };
				outLod.vertices.push_back(v);
			}
		}

		AppendGridAndSkirtIndices(outLod.vertices, outLod.indices, res, res, spec.skirtDepth);
		FinalizeLodMetadata(lod0, spec.lodLevel, outLod);
		return true;
	}
}

std::vector<TerrainLodLevelSpec> TerrainLodGenerator::GetDefaultLodSpecs() {
	return {
		{ 0, 1,    0.0f,  0.0f },
		{ 1, 2, 2500.0f, 20.0f },
		{ 2, 4, 5000.0f, 45.0f },
		{ 3, 8, 8000.0f, 80.0f }
	};
}

bool TerrainLodGenerator::GenerateLodFromLod0(
	const Model::ModelData& lod0,
	float minX,
	float maxX,
	float minZ,
	float maxZ,
	const TerrainLodLevelSpec& spec,
	Model::ModelData& outLod) {
	if (lod0.vertices.empty() || lod0.indices.empty()) {
		return false;
	}

	if (spec.gridStride <= 1) {
		outLod = lod0;
		return true;
	}

	if (TryBuildRegularGridLod(lod0, minX, maxX, minZ, maxZ, spec, outLod)) {
		return true;
	}

	return BuildResampledHeightGridLod(lod0, minX, maxX, minZ, maxZ, spec, outLod);
}

bool TerrainLodGenerator::GenerateMissingLodsParallel(
	TerrainPackageData& packageData,
	const std::vector<TerrainLodLevelSpec>& specs,
	uint32_t* outGeneratedChunks) {
	if (outGeneratedChunks) {
		*outGeneratedChunks = 0;
	}
	if (packageData.chunks.empty() || specs.empty()) {
		return false;
	}

	std::vector<size_t> targetChunkIndices;
	targetChunkIndices.reserve(packageData.chunks.size());

	for (size_t i = 0; i < packageData.chunks.size(); ++i) {
		const auto& chunk = packageData.chunks[i];
		if (chunk.lods.empty()) {
			continue;
		}
		bool hasMissing = false;
		for (const auto& spec : specs) {
			const bool found = std::any_of(chunk.lods.begin(), chunk.lods.end(), [&](const TerrainPackageLodData& lod) {
				return lod.header.lodLevel == spec.lodLevel;
			});
			if (!found) {
				hasMissing = true;
				break;
			}
		}
		if (hasMissing) {
			targetChunkIndices.push_back(i);
		}
	}

	if (targetChunkIndices.empty()) {
		return false;
	}

	const uint32_t hwThreads = std::thread::hardware_concurrency();
	const uint32_t workerCount = (std::min)(
		static_cast<uint32_t>(targetChunkIndices.size()),
		std::clamp(hwThreads == 0 ? 4u : hwThreads, 1u, 16u));

	std::atomic<size_t> nextWork{ 0 };
	std::atomic<uint32_t> generatedCount{ 0 };

	auto workerFn = [&]() {
		while (true) {
			const size_t workIdx = nextWork.fetch_add(1, std::memory_order_relaxed);
			if (workIdx >= targetChunkIndices.size()) {
				break;
			}

			TerrainPackageChunkData& chunk = packageData.chunks[targetChunkIndices[workIdx]];
			// LOD0 を基準として扱う（昇順ソート済み想定だが念のため検索）
			auto lod0It = std::min_element(chunk.lods.begin(), chunk.lods.end(),
				[](const TerrainPackageLodData& a, const TerrainPackageLodData& b) {
					return a.header.lodLevel < b.header.lodLevel;
				});
			if (lod0It == chunk.lods.end() || lod0It->modelData.vertices.empty()) {
				continue;
			}

			// LOD0 のコピーを保持（vector 再確保によるイテレータ無効化を防ぐ）
			const Model::ModelData lod0Data = lod0It->modelData;
			bool addedAny = false;

			for (const auto& spec : specs) {
				auto existingIt = std::find_if(chunk.lods.begin(), chunk.lods.end(), [&](const TerrainPackageLodData& lod) {
					return lod.header.lodLevel == spec.lodLevel;
				});
				if (existingIt != chunk.lods.end()) {
					if (existingIt->header.switchDistance <= 0.0f && spec.switchDistance > 0.0f) {
						existingIt->header.switchDistance = spec.switchDistance;
					}
					continue;
				}

				TerrainPackageLodData newLod;
				if (GenerateLodFromLod0(
					lod0Data,
					chunk.header.minX,
					chunk.header.maxX,
					chunk.header.minZ,
					chunk.header.maxZ,
					spec,
					newLod.modelData)) {
					newLod.header.lodLevel = spec.lodLevel;
					newLod.header.switchDistance = spec.switchDistance;
					newLod.header.vertexCount = static_cast<uint32_t>(newLod.modelData.vertices.size());
					newLod.header.indexCount = static_cast<uint32_t>(newLod.modelData.indices.size());
					newLod.header.materialCount = static_cast<uint32_t>(newLod.modelData.materials.size());
					chunk.lods.push_back(std::move(newLod));
					addedAny = true;
				}
			}

			if (addedAny) {
				std::sort(chunk.lods.begin(), chunk.lods.end(),
					[](const TerrainPackageLodData& a, const TerrainPackageLodData& b) {
						return a.header.lodLevel < b.header.lodLevel;
					});
				chunk.header.lodCount = static_cast<uint32_t>(chunk.lods.size());
				generatedCount.fetch_add(1, std::memory_order_relaxed);
			}
		}
	};

	std::vector<std::thread> workers;
	workers.reserve(workerCount);
	for (uint32_t w = 0; w < workerCount; ++w) {
		workers.emplace_back(workerFn);
	}
	for (auto& t : workers) {
		t.join();
	}

	uint32_t maxLodCount = 1;
	for (const auto& chunk : packageData.chunks) {
		maxLodCount = (std::max)(maxLodCount, static_cast<uint32_t>(chunk.lods.size()));
	}
	packageData.header.maxLODCount = maxLodCount;

	if (outGeneratedChunks) {
		*outGeneratedChunks = generatedCount.load(std::memory_order_relaxed);
	}
	return generatedCount.load(std::memory_order_relaxed) > 0;
}
