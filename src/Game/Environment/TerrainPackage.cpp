#include "TerrainPackage.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <Windows.h>
using namespace DawnEngine;

namespace {
	constexpr char kWaterMagic[4] = { 'W', 'A', 'T', 'R' };
	constexpr uint32_t kWaterVersion = 1;

	class MemoryReader {
	public:
		MemoryReader(const uint8_t* data, size_t size)
			: data_(data), size_(size), offset_(0) {}

		size_t Remaining() const { return (offset_ <= size_) ? (size_ - offset_) : 0; }

		template <typename T>
		bool ReadPod(T& out) {
			if (Remaining() < sizeof(T)) {
				return false;
			}
			std::memcpy(&out, data_ + offset_, sizeof(T));
			offset_ += sizeof(T);
			return true;
		}

		bool ReadBytes(void* dst, size_t bytes) {
			if (bytes == 0) {
				return true;
			}
			if (Remaining() < bytes) {
				return false;
			}
			std::memcpy(dst, data_ + offset_, bytes);
			offset_ += bytes;
			return true;
		}

		bool ReadString(std::string& out) {
			uint32_t len = 0;
			if (!ReadPod(len)) {
				return false;
			}
			if (Remaining() < static_cast<size_t>(len)) {
				return false;
			}
			out.resize(len);
			if (len > 0) {
				std::memcpy(out.data(), data_ + offset_, len);
				offset_ += len;
			}
			return true;
		}

		bool PeekBytes(void* dst, size_t bytes) const {
			if (Remaining() < bytes) {
				return false;
			}
			std::memcpy(dst, data_ + offset_, bytes);
			return true;
		}

	private:
		const uint8_t* data_ = nullptr;
		size_t size_ = 0;
		size_t offset_ = 0;
	};

	void WriteString(std::ofstream& ofs, const std::string& str) {
		const uint32_t len = static_cast<uint32_t>(str.size());
		ofs.write(reinterpret_cast<const char*>(&len), sizeof(len));
		if (len > 0) {
			ofs.write(str.data(), len);
		}
	}

	bool ReadStreamString(std::ifstream& ifs, std::string& out, uint32_t maxReasonableLen = 4096) {
		uint32_t len = 0;
		if (!ifs.read(reinterpret_cast<char*>(&len), sizeof(len))) {
			return false;
		}
		if (len > maxReasonableLen) {
			return false;
		}
		out.resize(len);
		if (len > 0) {
			if (!ifs.read(out.data(), len)) {
				return false;
			}
		}
		return true;
	}
}

bool TerrainPackage::Load(const std::string& packagePath, TerrainPackageData& outData) {
	outData = TerrainPackageData{};

	std::ifstream ifs(packagePath, std::ios::binary | std::ios::ate);
	if (!ifs.is_open()) {
		return false;
	}

	const std::ifstream::pos_type endPos = ifs.tellg();
	if (endPos < static_cast<std::ifstream::pos_type>(sizeof(TerrainPackageHeader))) {
		return false;
	}

	const size_t fileSize = static_cast<size_t>(endPos);
	std::vector<uint8_t> buffer(fileSize);
	ifs.seekg(0, std::ios::beg);
	if (!ifs.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(fileSize))) {
		return false;
	}
	ifs.close();

	MemoryReader reader(buffer.data(), buffer.size());
	if (!reader.ReadPod(outData.header)) {
		return false;
	}
	if (std::memcmp(outData.header.magic, "TRNP", 4) != 0 || outData.header.version != kSupportedVersion) {
		return false;
	}

	// 破損ヘッダによる過大アロケーション防止
	if (outData.header.chunkCount > 100000u) {
		return false;
	}

	outData.chunks.reserve(outData.header.chunkCount);
	uint32_t observedMaxLod = 1;

	for (uint32_t i = 0; i < outData.header.chunkCount; ++i) {
		TerrainPackageChunkData chunk;
		if (!reader.ReadPod(chunk.header)) {
			return false;
		}
		if (!reader.ReadString(chunk.fileName) || !reader.ReadString(chunk.fullPath)) {
			return false;
		}
		if (chunk.header.lodCount > 64u) {
			return false;
		}

		chunk.lods.reserve(chunk.header.lodCount);
		for (uint32_t lodIdx = 0; lodIdx < chunk.header.lodCount; ++lodIdx) {
			TerrainPackageLodData lod;
			if (!reader.ReadPod(lod.header)) {
				return false;
			}

			Model::ModelData& data = lod.modelData;
			if (lod.header.vertexCount > 0) {
				const size_t bytes = sizeof(Model::VertexData) * static_cast<size_t>(lod.header.vertexCount);
				if (reader.Remaining() < bytes) {
					return false;
				}
				data.vertices.resize(lod.header.vertexCount);
				if (!reader.ReadBytes(data.vertices.data(), bytes)) {
					return false;
				}
			}

			if (lod.header.indexCount > 0) {
				const size_t bytes = sizeof(uint32_t) * static_cast<size_t>(lod.header.indexCount);
				if (reader.Remaining() < bytes) {
					return false;
				}
				data.indices.resize(lod.header.indexCount);
				if (!reader.ReadBytes(data.indices.data(), bytes)) {
					return false;
				}
			}

			if (lod.header.materialCount > 4096u) {
				return false;
			}
			data.materials.resize(lod.header.materialCount);
			for (uint32_t m = 0; m < lod.header.materialCount; ++m) {
				auto& mat = data.materials[m];
				if (!reader.ReadString(mat.textureFilePath)) {
					return false;
				}
				if (!reader.ReadPod(mat.baseColor) ||
					!reader.ReadPod(mat.shininess) ||
					!reader.ReadPod(mat.environmentCoefficient) ||
					!reader.ReadPod(mat.specularIntensity) ||
					!reader.ReadPod(mat.emissiveColor) ||
					!reader.ReadPod(mat.emissiveIntensity)) {
					return false;
				}
			}

			if (!reader.ReadString(data.rootNode.name)) {
				return false;
			}

			uint32_t childCount = 0;
			if (!reader.ReadPod(childCount) || childCount > 4096u) {
				return false;
			}
			data.rootNode.children.resize(childCount);
			for (uint32_t c = 0; c < childCount; ++c) {
				auto& child = data.rootNode.children[c];
				if (!reader.ReadString(child.name)) {
					return false;
				}
				uint32_t meshCount = 0;
				if (!reader.ReadPod(meshCount) || meshCount > 4096u) {
					return false;
				}
				if (meshCount > 0) {
					const size_t bytes = sizeof(Model::MeshInfo) * static_cast<size_t>(meshCount);
					if (reader.Remaining() < bytes) {
						return false;
					}
					child.meshes.resize(meshCount);
					if (!reader.ReadBytes(child.meshes.data(), bytes)) {
						return false;
					}
				}
			}

			chunk.lods.push_back(std::move(lod));
		}

		std::sort(chunk.lods.begin(), chunk.lods.end(), [](const TerrainPackageLodData& a, const TerrainPackageLodData& b) {
			return a.header.lodLevel < b.header.lodLevel;
		});
		observedMaxLod = (std::max)(observedMaxLod, static_cast<uint32_t>(chunk.lods.size()));
		outData.chunks.push_back(std::move(chunk));
	}

	if (outData.header.maxLODCount < observedMaxLod) {
		outData.header.maxLODCount = observedMaxLod;
	}

	// 末尾の任意水系セクション ("WATR") の読み込み
	if (reader.Remaining() >= 8) {
		char wMagic[4] = {};
		if (reader.PeekBytes(wMagic, 4) && std::memcmp(wMagic, kWaterMagic, 4) == 0) {
			reader.ReadBytes(wMagic, 4);
			uint32_t wVersion = 0;
			if (reader.ReadPod(wVersion) && wVersion == kWaterVersion) {
				uint8_t hasLevel = 0;
				float waterLvl = 0.0f;
				std::string oceanFile;
				std::string riverFile;
				uint32_t riverCount = 0;
				if (reader.ReadPod(hasLevel) &&
					reader.ReadPod(waterLvl) &&
					reader.ReadString(oceanFile) &&
					reader.ReadString(riverFile) &&
					reader.ReadPod(riverCount) &&
					riverCount <= 4096u) {
					outData.water.hasWaterSection = true;
					outData.water.hasWaterLevel = (hasLevel != 0);
					outData.water.waterLevel = waterLvl;
					outData.water.oceanMeshFile = std::move(oceanFile);
					outData.water.riverMeshFile = std::move(riverFile);
					outData.water.rivers.reserve(riverCount);

					bool waterOk = true;
					for (uint32_t r = 0; r < riverCount; ++r) {
						TerrainWaterRiverSpline spline;
						uint32_t ptCount = 0;
						if (!reader.ReadPod(spline.width) || !reader.ReadPod(ptCount) || ptCount > 100000u) {
							waterOk = false;
							break;
						}
						if (ptCount > 0) {
							const size_t bytes = sizeof(TerrainWaterRiverPoint) * static_cast<size_t>(ptCount);
							if (reader.Remaining() < bytes) {
								waterOk = false;
								break;
							}
							spline.points.resize(ptCount);
							reader.ReadBytes(spline.points.data(), bytes);
						}
						outData.water.rivers.push_back(std::move(spline));
					}
					if (!waterOk) {
						outData.water = TerrainPackageWaterData{};
					}
				}
			}
		}
	}

	return true;
}

bool TerrainPackage::ReadSummary(
	const std::string& packagePath,
	TerrainPackageHeader& outHeader,
	std::vector<TerrainPackageChunkSummary>& outChunks) {
	outHeader = TerrainPackageHeader{};
	outChunks.clear();

	std::ifstream ifs(packagePath, std::ios::binary);
	if (!ifs.is_open()) {
		return false;
	}

	if (!ifs.read(reinterpret_cast<char*>(&outHeader), sizeof(outHeader))) {
		return false;
	}
	if (std::memcmp(outHeader.magic, "TRNP", 4) != 0 || outHeader.version != kSupportedVersion) {
		return false;
	}
	if (outHeader.chunkCount > 100000u) {
		return false;
	}

	outChunks.reserve(outHeader.chunkCount);
	for (uint32_t i = 0; i < outHeader.chunkCount; ++i) {
		TerrainPackageChunkSummary summary;
		if (!ifs.read(reinterpret_cast<char*>(&summary.header), sizeof(summary.header))) {
			return false;
		}
		if (!ReadStreamString(ifs, summary.fileName) || !ReadStreamString(ifs, summary.fullPath)) {
			return false;
		}
		if (summary.header.lodCount > 64u) {
			return false;
		}

		summary.lodHeaders.reserve(summary.header.lodCount);
		for (uint32_t lodIdx = 0; lodIdx < summary.header.lodCount; ++lodIdx) {
			LodMetaHeader lHeader;
			if (!ifs.read(reinterpret_cast<char*>(&lHeader), sizeof(lHeader))) {
				return false;
			}
			summary.lodHeaders.push_back(lHeader);

			const std::streamoff geomBytes =
				static_cast<std::streamoff>(sizeof(Model::VertexData)) * static_cast<std::streamoff>(lHeader.vertexCount) +
				static_cast<std::streamoff>(sizeof(uint32_t)) * static_cast<std::streamoff>(lHeader.indexCount);
			ifs.seekg(geomBytes, std::ios::cur);
			if (!ifs.good()) {
				return false;
			}

			for (uint32_t m = 0; m < lHeader.materialCount; ++m) {
				uint32_t texLen = 0;
				if (!ifs.read(reinterpret_cast<char*>(&texLen), sizeof(texLen)) || texLen > 4096u) {
					return false;
				}
				const std::streamoff matPodBytes =
					static_cast<std::streamoff>(texLen) +
					static_cast<std::streamoff>(sizeof(Vector4) + sizeof(float) * 3 + sizeof(Vector3) + sizeof(float));
				ifs.seekg(matPodBytes, std::ios::cur);
				if (!ifs.good()) {
					return false;
				}
			}

			uint32_t rootNameLen = 0;
			if (!ifs.read(reinterpret_cast<char*>(&rootNameLen), sizeof(rootNameLen)) || rootNameLen > 4096u) {
				return false;
			}
			ifs.seekg(static_cast<std::streamoff>(rootNameLen), std::ios::cur);

			uint32_t childCount = 0;
			if (!ifs.read(reinterpret_cast<char*>(&childCount), sizeof(childCount)) || childCount > 4096u) {
				return false;
			}
			for (uint32_t c = 0; c < childCount; ++c) {
				uint32_t childNameLen = 0;
				if (!ifs.read(reinterpret_cast<char*>(&childNameLen), sizeof(childNameLen)) || childNameLen > 4096u) {
					return false;
				}
				ifs.seekg(static_cast<std::streamoff>(childNameLen), std::ios::cur);

				uint32_t meshCount = 0;
				if (!ifs.read(reinterpret_cast<char*>(&meshCount), sizeof(meshCount)) || meshCount > 4096u) {
					return false;
				}
				ifs.seekg(static_cast<std::streamoff>(sizeof(Model::MeshInfo)) * static_cast<std::streamoff>(meshCount), std::ios::cur);
				if (!ifs.good()) {
					return false;
				}
			}
		}
		outChunks.push_back(std::move(summary));
	}

	return true;
}

bool TerrainPackage::Save(const std::string& packagePath, const TerrainPackageData& data) {
	std::error_code ec;
	const std::filesystem::path targetPath(packagePath);
	if (targetPath.has_parent_path()) {
		std::filesystem::create_directories(targetPath.parent_path(), ec);
	}

	const std::string tempPath = packagePath + ".tmp";
	{
		std::ofstream ofs(tempPath, std::ios::binary | std::ios::trunc);
		if (!ofs.is_open()) {
			return false;
		}

		TerrainPackageHeader pHeader = data.header;
		std::memcpy(pHeader.magic, "TRNP", 4);
		pHeader.version = kSupportedVersion;
		pHeader.chunkCount = static_cast<uint32_t>(data.chunks.size());

		uint32_t maxLodCount = 1;
		float minWX = (std::numeric_limits<float>::max)();
		float maxWX = std::numeric_limits<float>::lowest();
		float minWZ = (std::numeric_limits<float>::max)();
		float maxWZ = std::numeric_limits<float>::lowest();
		float inferredChunkSize = 0.0f;

		for (const auto& chunk : data.chunks) {
			maxLodCount = (std::max)(maxLodCount, static_cast<uint32_t>(chunk.lods.size()));
			minWX = (std::min)(minWX, chunk.header.minX);
			maxWX = (std::max)(maxWX, chunk.header.maxX);
			minWZ = (std::min)(minWZ, chunk.header.minZ);
			maxWZ = (std::max)(maxWZ, chunk.header.maxZ);
			if (inferredChunkSize <= 0.0f) {
				inferredChunkSize = (std::max)(chunk.header.maxX - chunk.header.minX, chunk.header.maxZ - chunk.header.minZ);
			}
		}

		pHeader.maxLODCount = maxLodCount;
		if (!data.chunks.empty() && maxWX > minWX && maxWZ > minWZ) {
			pHeader.worldSizeX = maxWX - minWX;
			pHeader.worldSizeZ = maxWZ - minWZ;
			if (inferredChunkSize > 0.0f) {
				pHeader.chunkSize = inferredChunkSize;
			}
		}

		ofs.write(reinterpret_cast<const char*>(&pHeader), sizeof(pHeader));

		for (const auto& chunk : data.chunks) {
			ChunkMetaHeader cHeader = chunk.header;
			cHeader.lodCount = static_cast<uint32_t>(chunk.lods.size());
			ofs.write(reinterpret_cast<const char*>(&cHeader), sizeof(cHeader));

			WriteString(ofs, chunk.fileName);
			WriteString(ofs, chunk.fullPath);

			for (const auto& lod : chunk.lods) {
				const Model::ModelData& mData = lod.modelData;
				LodMetaHeader lHeader = lod.header;
				lHeader.vertexCount = static_cast<uint32_t>(mData.vertices.size());
				lHeader.indexCount = static_cast<uint32_t>(mData.indices.size());
				lHeader.materialCount = static_cast<uint32_t>(mData.materials.size());
				ofs.write(reinterpret_cast<const char*>(&lHeader), sizeof(lHeader));

				if (lHeader.vertexCount > 0) {
					ofs.write(reinterpret_cast<const char*>(mData.vertices.data()), sizeof(Model::VertexData) * lHeader.vertexCount);
				}
				if (lHeader.indexCount > 0) {
					ofs.write(reinterpret_cast<const char*>(mData.indices.data()), sizeof(uint32_t) * lHeader.indexCount);
				}

				for (const auto& mat : mData.materials) {
					WriteString(ofs, mat.textureFilePath);
					ofs.write(reinterpret_cast<const char*>(&mat.baseColor), sizeof(mat.baseColor));
					ofs.write(reinterpret_cast<const char*>(&mat.shininess), sizeof(mat.shininess));
					ofs.write(reinterpret_cast<const char*>(&mat.environmentCoefficient), sizeof(mat.environmentCoefficient));
					ofs.write(reinterpret_cast<const char*>(&mat.specularIntensity), sizeof(mat.specularIntensity));
					ofs.write(reinterpret_cast<const char*>(&mat.emissiveColor), sizeof(mat.emissiveColor));
					ofs.write(reinterpret_cast<const char*>(&mat.emissiveIntensity), sizeof(mat.emissiveIntensity));
				}

				WriteString(ofs, mData.rootNode.name);

				if (mData.rootNode.children.empty() && !mData.rootNode.meshes.empty()) {
					// TRNP v1 は rootNode.children 配下のメッシュを格納するためフォールバックノードを書き出す
					const uint32_t childCount = 1;
					ofs.write(reinterpret_cast<const char*>(&childCount), sizeof(childCount));
					WriteString(ofs, "mesh");
					const uint32_t meshCount = static_cast<uint32_t>(mData.rootNode.meshes.size());
					ofs.write(reinterpret_cast<const char*>(&meshCount), sizeof(meshCount));
					ofs.write(reinterpret_cast<const char*>(mData.rootNode.meshes.data()), sizeof(Model::MeshInfo) * meshCount);
				} else {
					const uint32_t childCount = static_cast<uint32_t>(mData.rootNode.children.size());
					ofs.write(reinterpret_cast<const char*>(&childCount), sizeof(childCount));
					for (const auto& child : mData.rootNode.children) {
						WriteString(ofs, child.name);
						const uint32_t meshCount = static_cast<uint32_t>(child.meshes.size());
						ofs.write(reinterpret_cast<const char*>(&meshCount), sizeof(meshCount));
						if (meshCount > 0) {
							ofs.write(reinterpret_cast<const char*>(child.meshes.data()), sizeof(Model::MeshInfo) * meshCount);
						}
					}
				}
			}
		}

		// 任意水系メタデータセクション ("WATR")
		if (data.water.hasWaterSection) {
			ofs.write(kWaterMagic, 4);
			const uint32_t wVer = kWaterVersion;
			ofs.write(reinterpret_cast<const char*>(&wVer), sizeof(wVer));
			const uint8_t hasLvl = data.water.hasWaterLevel ? 1u : 0u;
			ofs.write(reinterpret_cast<const char*>(&hasLvl), sizeof(hasLvl));
			ofs.write(reinterpret_cast<const char*>(&data.water.waterLevel), sizeof(data.water.waterLevel));
			WriteString(ofs, data.water.oceanMeshFile);
			WriteString(ofs, data.water.riverMeshFile);

			const uint32_t riverCount = static_cast<uint32_t>(data.water.rivers.size());
			ofs.write(reinterpret_cast<const char*>(&riverCount), sizeof(riverCount));
			for (const auto& river : data.water.rivers) {
				ofs.write(reinterpret_cast<const char*>(&river.width), sizeof(river.width));
				const uint32_t ptCount = static_cast<uint32_t>(river.points.size());
				ofs.write(reinterpret_cast<const char*>(&ptCount), sizeof(ptCount));
				if (ptCount > 0) {
					ofs.write(reinterpret_cast<const char*>(river.points.data()), sizeof(TerrainWaterRiverPoint) * ptCount);
				}
			}
		}

		ofs.flush();
		if (!ofs.good()) {
			ofs.close();
			std::filesystem::remove(tempPath, ec);
			return false;
		}
	}

	if (!MoveFileExA(tempPath.c_str(), packagePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		std::filesystem::remove(tempPath, ec);
		return false;
	}

	return true;
}
