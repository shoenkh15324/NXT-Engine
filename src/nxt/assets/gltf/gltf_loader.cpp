#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/gltf/gltf_loader_internal.hpp>
#include <nxt/assets/image/image_decoder.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nxt::assets::gltf {

// ---------------------------------------------------------------------------
// 13. 정점 0 검사와 CPU 메시 생성
// ---------------------------------------------------------------------------

GltfLoadResult buildCpuMesh(const cgltf_node& meshNode, const GltfLimits& limits, const std::array<float, 16>& world) {
    const cgltf_mesh& mesh = *meshNode.mesh;

    std::uint64_t totalVertices = 0;
    bool anyIndexed = false;

    for (std::size_t i = 0; i < mesh.primitives_count; ++i) {
        const cgltf_primitive& primitive = mesh.primitives[i];
        const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
        if (position == nullptr) {
            continue;
        }

        if (!checkedAdd(totalVertices, position->count, totalVertices) || (totalVertices > limits.maxVertices)) {
            return failure(GltfError::SizeLimitExceeded, "vertex count exceeds the limit");
        }

        if (primitive.indices != nullptr) {
            anyIndexed = true;
        }
    }

    if (totalVertices == 0) {
        return failure(GltfError::EmptyMesh, "mesh has no vertices");
    }

    CpuMesh cpuMesh;
    cpuMesh.vertices.reserve(static_cast<std::size_t>(totalVertices));

    if (anyIndexed) {
        std::uint64_t totalIndices = 0;
        for (std::size_t i = 0; i < mesh.primitives_count; ++i) {
            const cgltf_primitive& primitive = mesh.primitives[i];
            const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
            const std::uint64_t count =
                (primitive.indices != nullptr) ? primitive.indices->count : (position != nullptr ? position->count : 0);
            if (!checkedAdd(totalIndices, count, totalIndices)) {
                return failure(GltfError::SizeLimitExceeded, "index count overflows");
            }
        }
        cpuMesh.indices.reserve(static_cast<std::size_t>(totalIndices));
    }

    const float infinity = std::numeric_limits<float>::infinity();
    cpuMesh.bounds.min = {infinity, infinity, infinity};
    cpuMesh.bounds.max = {-infinity, -infinity, -infinity};

    bool loggedFlatNormal = false;

    for (std::size_t i = 0; i < mesh.primitives_count; ++i) {
        const cgltf_primitive& primitive = mesh.primitives[i];

        const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
        const cgltf_accessor* texCoord = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
        const cgltf_accessor* normal = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);

        if (position == nullptr) {
            continue;
        }

        const std::uint32_t base = static_cast<std::uint32_t>(cpuMesh.vertices.size());

        for (std::size_t k = 0; k < position->count; ++k) {
            float p[3]{};
            if (!cgltf_accessor_read_float(position, k, p, 3)) {
                return failure(GltfError::AccessorOutOfRange, "POSITION could not be read");
            }

            CpuVertex vertex;
            vertex.position = {p[0], p[1], p[2]};

            if (texCoord != nullptr) {
                float uv[2]{};
                if (!cgltf_accessor_read_float(texCoord, k, uv, 2)) {
                    return failure(GltfError::AccessorOutOfRange, "TEXCOORD_0 could not be read");
                }
                vertex.texCoord = {uv[0], uv[1]};
            }

            if (normal != nullptr) {
                float n[3]{};
                if (!cgltf_accessor_read_float(normal, k, n, 3)) {
                    return failure(GltfError::AccessorOutOfRange, "NORMAL could not be read");
                }
                const float lengthSquared = (n[0] * n[0]) + (n[1] * n[1]) + (n[2] * n[2]);
                if (lengthSquared > 0.0f) {
                    const float invLength = 1.0f / std::sqrt(lengthSquared);
                    vertex.normal = {n[0] * invLength, n[1] * invLength, n[2] * invLength};
                }
            }

            cpuMesh.vertices.push_back(vertex);

            for (std::size_t axis = 0; axis < 3; ++axis) {
                cpuMesh.bounds.min[axis] = std::min(cpuMesh.bounds.min[axis], vertex.position[axis]);
                cpuMesh.bounds.max[axis] = std::max(cpuMesh.bounds.max[axis], vertex.position[axis]);
            }
        }

        if (anyIndexed) {
            if (primitive.indices != nullptr) {
                for (std::size_t k = 0; k < primitive.indices->count; ++k) {
                    const cgltf_size index = cgltf_accessor_read_index(primitive.indices, k);
                    cpuMesh.indices.push_back(base + static_cast<std::uint32_t>(index));
                }
            } else {
                for (std::size_t k = 0; k < position->count; ++k) {
                    cpuMesh.indices.push_back(base + static_cast<std::uint32_t>(k));
                }
            }
        }

        if (normal == nullptr) {
            // NORMAL이 없으면 삼각형마다 flat normal을 만들어 세 정점에 같은 값을 넣는다.
            // 인덱스 유무는 primitive 단위로 판단한다. anyIndexed는 메시 전체 기준이라
            // 인덱스가 없는 primitive와 섞인 메시에서 다른 primitive의 인덱스를 읽게 된다.
            const std::size_t faceVertexCount =
                (primitive.indices != nullptr) ? primitive.indices->count : position->count;
            for (std::size_t f = 0; f + 2 < faceVertexCount; f += 3) {
                const auto primitiveVertex = [&](std::size_t offset) -> std::uint32_t {
                    if (primitive.indices == nullptr) {
                        return base + static_cast<std::uint32_t>(f + offset);
                    }
                    return base +
                           static_cast<std::uint32_t>(cgltf_accessor_read_index(primitive.indices, f + offset));
                };

                const std::uint32_t i0 = primitiveVertex(0);
                const std::uint32_t i1 = primitiveVertex(1);
                const std::uint32_t i2 = primitiveVertex(2);
                const std::array<float, 3>& a = cpuMesh.vertices[i0].position;
                const std::array<float, 3>& b = cpuMesh.vertices[i1].position;
                const std::array<float, 3>& c = cpuMesh.vertices[i2].position;

                const float ux = b[0] - a[0];
                const float uy = b[1] - a[1];
                const float uz = b[2] - a[2];
                const float vx = c[0] - a[0];
                const float vy = c[1] - a[1];
                const float vz = c[2] - a[2];

                const float cx = (uy * vz) - (uz * vy);
                const float cy = (uz * vx) - (ux * vz);
                const float cz = (ux * vy) - (uy * vx);

                const float lengthSquared = (cx * cx) + (cy * cy) + (cz * cz);
                std::array<float, 3> faceNormal{0.0f, 0.0f, 1.0f};
                if (lengthSquared > 0.0f) {
                    const float invLength = 1.0f / std::sqrt(lengthSquared);
                    faceNormal = {cx * invLength, cy * invLength, cz * invLength};
                }

                cpuMesh.vertices[i0].normal = faceNormal;
                cpuMesh.vertices[i1].normal = faceNormal;
                cpuMesh.vertices[i2].normal = faceNormal;
            }

            if (!loggedFlatNormal) {
                NXT_LOG_WARN(Assets, Loaders, "glTF primitive has no NORMAL; generated flat normals");
                loggedFlatNormal = true;
            }
        }
    }

    if (cpuMesh.vertices.empty()) {
        return failure(GltfError::EmptyMesh, "mesh has no vertices");
    }

    std::copy(world.begin(), world.end(), cpuMesh.transform.begin());

    GltfLoadResult result;
    result.mesh = std::move(cpuMesh);
    return result;
}

namespace {

struct CgltfDeleter {
    void operator()(cgltf_data* data) const noexcept {
        if (data != nullptr) {
            cgltf_free(data);
        }
    }
};

GltfError mapReadError(platform::filesystem::FileReadError error, std::string& detail) {
    switch (error) {
        case platform::filesystem::FileReadError::None:
            return GltfError::None;
        case platform::filesystem::FileReadError::NotFound:
            detail = "file was not found";
            return GltfError::FileNotFound;
        case platform::filesystem::FileReadError::Unreadable:
            detail = "file could not be read";
            return GltfError::FileUnreadable;
        case platform::filesystem::FileReadError::TooLarge:
            detail = "file exceeds the size limit";
            return GltfError::FileTooLarge;
    }

    detail = "file read failed";
    return GltfError::FileUnreadable;
}

} // namespace

GltfLoadResult parseGltf(GltfContainer container, std::span<const std::byte> bytes, const GltfBufferReader& readBuffer,
                         const GltfLimits& limits) {
    if (StageResult containerResult = checkContainer(container, bytes, limits); !containerResult.ok()) {
        return failure(containerResult.error, std::move(containerResult.detail));
    }

    cgltf_data* rawData = nullptr;
    std::string parseDetail;
    const GltfError parseError = parseCgltf(container, bytes, &rawData, parseDetail);
    if (parseError != GltfError::None) {
        return failure(parseError, std::move(parseDetail));
    }

    std::unique_ptr<cgltf_data, CgltfDeleter> data{rawData};

    if (StageResult schema = checkDocumentSchema(*data); !schema.ok()) {
        return failure(schema.error, std::move(schema.detail));
    }
    if (StageResult features = checkSupportedFeatures(*data); !features.ok()) {
        return failure(features.error, std::move(features.detail));
    }
    if (StageResult budgets = checkDeclaredBudgets(*data, limits); !budgets.ok()) {
        return failure(budgets.error, std::move(budgets.detail));
    }

    AccessorSet vertexAccessors;
    AccessorSet indexAccessors;
    if (StageResult primitives = validatePrimitives(*data, vertexAccessors, indexAccessors); !primitives.ok()) {
        return failure(primitives.error, std::move(primitives.detail));
    }
    if (StageResult textures = validateBaseColorTextures(*data); !textures.ok()) {
        return failure(textures.error, std::move(textures.detail));
    }

    BufferStorage storage;
    std::uint64_t totalBytes = bytes.size();
    if (StageResult buffers = loadBuffers(*data, readBuffer, limits, storage, totalBytes); !buffers.ok()) {
        return failure(buffers.error, std::move(buffers.detail));
    }
    if (StageResult views = validateBufferViews(*data); !views.ok()) {
        return failure(views.error, std::move(views.detail));
    }
    if (StageResult accessors = validateAccessors(*data, vertexAccessors, indexAccessors); !accessors.ok()) {
        return failure(accessors.error, std::move(accessors.detail));
    }
    if (StageResult indices = validateIndexValues(*data); !indices.ok()) {
        return failure(indices.error, std::move(indices.detail));
    }
    if (StageResult transforms = validateNodeTransforms(*data); !transforms.ok()) {
        return failure(transforms.error, std::move(transforms.detail));
    }

    const cgltf_node* meshNode = nullptr;
    if (StageResult resolve = resolveMeshNode(*data, meshNode); !resolve.ok()) {
        return failure(resolve.error, std::move(resolve.detail));
    }

    std::array<float, 16> world{};
    if (StageResult transform = computeWorldTransform(*meshNode, world); !transform.ok()) {
        return failure(transform.error, std::move(transform.detail));
    }

    std::optional<GltfImageRef> image;
    resolveBaseColorImage(*data, *meshNode, image);

    GltfLoadResult result = buildCpuMesh(*meshNode, limits, world);
    result.image = std::move(image);
    return result;
}

GltfLoadResult parseGltf(GltfContainer container, std::span<const std::byte> bytes, const GltfLimits& limits) {
    const GltfBufferReader reader = [](std::string_view, std::uint64_t, std::vector<std::byte>&) -> GltfError {
        return GltfError::FileNotFound;
    };

    return parseGltf(container, bytes, reader, limits);
}

GltfLoadResult loadGltfFile(const std::filesystem::path& contentRoot, std::string_view relativePath,
                            const GltfLimits& limits) {
    const std::string extension = lowerAscii(std::filesystem::path{std::string{relativePath}}.extension().string());

    GltfContainer container = GltfContainer::Gltf;
    if (extension == ".gltf") {
        container = GltfContainer::Gltf;
    } else if (extension == ".glb") {
        container = GltfContainer::Glb;
    } else {
        return failure(GltfError::UnsupportedFormat, "only .gltf and .glb files are supported");
    }

    const std::optional<std::filesystem::path> resolved =
        platform::filesystem::resolveContainedPath(contentRoot, relativePath);
    if (!resolved.has_value()) {
        return failure(GltfError::FileNotFound, "path is outside the content root or is not safe");
    }

    core::time::Timer mainReadTimer;
    platform::filesystem::FileReadResult file = platform::filesystem::readFile(*resolved, limits.maxFileBytes);
    const std::uint64_t mainReadNs = mainReadTimer.elapsedNs();

    if (!file.ok()) {
        std::string detail;
        const GltfError fileError = mapReadError(file.error, detail);
        GltfLoadResult result = failure(fileError, std::move(detail));
        result.readNs = mainReadNs;
        return result;
    }

    const std::filesystem::path directory = resolved->parent_path();

    std::uint64_t bufferReadNs = 0;

    const GltfBufferReader reader = [&directory, &limits, &bufferReadNs](std::string_view relativeUri, std::uint64_t,
                                                                         std::vector<std::byte>& out) -> GltfError {
        const std::optional<std::filesystem::path> bufferPath =
            platform::filesystem::resolveContainedPath(directory, relativeUri);
        if (!bufferPath.has_value()) {
            return GltfError::FileNotFound;
        }

        core::time::Timer bufferReadTimer;
        platform::filesystem::FileReadResult buffer = platform::filesystem::readFile(*bufferPath, limits.maxFileBytes);
        bufferReadNs += bufferReadTimer.elapsedNs();

        if (!buffer.ok()) {
            switch (buffer.error) {
                case platform::filesystem::FileReadError::None:
                    return GltfError::None;
                case platform::filesystem::FileReadError::NotFound:
                    return GltfError::FileNotFound;
                case platform::filesystem::FileReadError::Unreadable:
                    return GltfError::FileUnreadable;
                case platform::filesystem::FileReadError::TooLarge:
                    return GltfError::FileTooLarge;
            }
            return GltfError::FileUnreadable;
        }

        out = std::move(buffer.bytes);
        return GltfError::None;
    };

    core::time::Timer parseTimer;
    GltfLoadResult result =
        parseGltf(container, std::span<const std::byte>{file.bytes.data(), file.bytes.size()}, reader, limits);
    const std::uint64_t parseTotalNs = parseTimer.elapsedNs();

    // parseTimer는 외부 버퍼 읽기도 포함하므로 그것만 빼고, 메인 파일 읽기는
    // parseTimer 밖에서 쟀으므로 빼지 않는다.
    result.readNs = mainReadNs + bufferReadNs;
    result.parseNs = (parseTotalNs > bufferReadNs) ? (parseTotalNs - bufferReadNs) : 0;
    return result;
}

} // namespace nxt::assets::gltf
