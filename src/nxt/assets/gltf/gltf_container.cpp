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
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nxt::assets::gltf {

StageResult checkContainer(GltfContainer container, std::span<const std::byte> bytes, const GltfLimits& limits) {
    if (bytes.size() > limits.maxFileBytes) {
        return fail(GltfError::FileTooLarge, "glTF file exceeds the size limit");
    }

    if (container != GltfContainer::Glb) {
        return {};
    }

    if (bytes.size() < 12) {
        return fail(GltfError::MalformedContainer, "GLB header is truncated");
    }

    const std::byte* data = bytes.data();
    if (readLe32(data) != kGlbMagic) {
        return fail(GltfError::MalformedContainer, "GLB magic is not glTF");
    }

    if (readLe32(data + 4) != kGlbVersion) {
        return fail(GltfError::MalformedContainer, "GLB version is not 2");
    }

    if (static_cast<std::uint64_t>(readLe32(data + 8)) != bytes.size()) {
        return fail(GltfError::MalformedContainer, "GLB length does not match file size");
    }

    std::size_t offset = 12;
    if ((bytes.size() - offset) < 8) {
        return fail(GltfError::MalformedContainer, "GLB JSON chunk header is missing");
    }

    const std::uint32_t jsonLength = readLe32(data + offset);
    const std::uint32_t jsonType = readLe32(data + offset + 4);
    if (jsonType != kGlbJsonChunk) {
        return fail(GltfError::MalformedContainer, "GLB first chunk is not JSON");
    }

    offset += 8;
    if ((static_cast<std::uint64_t>(offset) + jsonLength) > bytes.size()) {
        return fail(GltfError::MalformedContainer, "GLB JSON chunk exceeds file size");
    }
    offset += jsonLength;

    if (offset == bytes.size()) {
        return {};
    }

    if ((bytes.size() - offset) < 8) {
        return fail(GltfError::MalformedContainer, "GLB BIN chunk header is missing");
    }

    const std::uint32_t binLength = readLe32(data + offset);
    const std::uint32_t binType = readLe32(data + offset + 4);
    if (binType != kGlbBinChunk) {
        return fail(GltfError::MalformedContainer, "GLB second chunk is not BIN");
    }
    if ((binLength % 4) != 0) {
        return fail(GltfError::MalformedContainer, "GLB BIN chunk length is invalid");
    }

    offset += 8;
    if ((static_cast<std::uint64_t>(offset) + binLength) != bytes.size()) {
        return fail(GltfError::MalformedContainer, "GLB has trailing or extra chunks");
    }

    return {};
}

GltfError parseCgltf(GltfContainer container, std::span<const std::byte> bytes, cgltf_data** out, std::string& detail) {
    cgltf_options options{};
    options.type = (container == GltfContainer::Glb) ? cgltf_file_type_glb : cgltf_file_type_gltf;

    cgltf_data* data = nullptr;
    const cgltf_result result = cgltf_parse(&options, bytes.data(), bytes.size(), &data);

    switch (result) {
        case cgltf_result_success:
            *out = data;
            return GltfError::None;
        case cgltf_result_data_too_short:
            detail = "glTF data is too short";
            return (container == GltfContainer::Glb) ? GltfError::MalformedContainer : GltfError::MalformedJson;
        case cgltf_result_unknown_format:
            detail = "glTF container format is unknown";
            return (container == GltfContainer::Glb) ? GltfError::MalformedContainer : GltfError::UnsupportedFormat;
        case cgltf_result_invalid_json:
            detail = "JSON syntax is invalid";
            return GltfError::MalformedJson;
        case cgltf_result_invalid_gltf:
            detail = "glTF structure is invalid";
            return GltfError::MissingRequiredField;
        case cgltf_result_legacy_gltf:
            detail = "glTF 1.x is not supported";
            return GltfError::UnsupportedVersion;
        case cgltf_result_file_not_found:
            detail = "glTF file was not found";
            return GltfError::FileNotFound;
        case cgltf_result_io_error:
            detail = "glTF file could not be read";
            return GltfError::FileUnreadable;
        case cgltf_result_out_of_memory:
            detail = "glTF parser ran out of memory";
            return GltfError::FileUnreadable;
        case cgltf_result_invalid_options:
        case cgltf_result_max_enum:
            detail = "glTF parser options are invalid";
            return GltfError::FileUnreadable;
    }

    detail = "glTF parser returned an unknown error";
    return GltfError::FileUnreadable;
}

bool isVersion2(std::string_view version) noexcept {
    if (version.empty() || (version.front() != '2')) {
        return false;
    }
    return (version.size() == 1) || (version[1] == '.');
}

bool finiteArray(const float* values, std::size_t count) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(values[i])) {
            return false;
        }
    }
    return true;
}

float determinant3(const float* matrix) noexcept {
    return matrix[0] * (matrix[5] * matrix[10] - matrix[6] * matrix[9]) -
           matrix[4] * (matrix[1] * matrix[10] - matrix[2] * matrix[9]) +
           matrix[8] * (matrix[1] * matrix[6] - matrix[2] * matrix[5]);
}

bool validParentChain(const cgltf_node* node, std::size_t nodeCount) noexcept {
    std::size_t depth = 0;
    for (const cgltf_node* current = node; current != nullptr; current = current->parent) {
        ++depth;
        if (depth > nodeCount) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// 5. 필수 필드와 asset.version
// ---------------------------------------------------------------------------

StageResult checkDocumentSchema(const cgltf_data& data) {
    const std::string_view version = viewOf(data.asset.version);
    if (version.empty()) {
        return fail(GltfError::MissingRequiredField, "asset.version is required");
    }
    if (!isVersion2(version)) {
        return fail(GltfError::UnsupportedVersion, "asset.version is not 2.x: " + std::string{version});
    }

    if (data.asset.min_version != nullptr) {
        const std::string_view minVersion = viewOf(data.asset.min_version);
        if (!minVersion.empty() && !isVersion2(minVersion)) {
            return fail(GltfError::UnsupportedVersion, "asset.minVersion is not 2.x: " + std::string{minVersion});
        }
    }

    return {};
}

// ---------------------------------------------------------------------------
// 6. 확장과 장면 기능
// ---------------------------------------------------------------------------

StageResult checkSupportedFeatures(const cgltf_data& data) {
    if (data.extensions_required_count > 0) {
        const std::string_view name = viewOf(data.extensions_required[0]);
        return fail(GltfError::UnsupportedExtension, "required extension is not supported: " + std::string{name});
    }

    if ((data.skins_count > 0) || (data.animations_count > 0)) {
        return fail(GltfError::UnsupportedSceneFeature, "skins and animations are not supported");
    }

    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];
        if (mesh.weights_count > 0) {
            return fail(GltfError::UnsupportedSceneFeature, "morph target weights are not supported");
        }

        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            if (primitive.targets_count > 0) {
                return fail(GltfError::UnsupportedSceneFeature, "morph targets are not supported");
            }
            if (primitive.has_draco_mesh_compression) {
                return fail(GltfError::UnsupportedExtension, "draco compression is not supported");
            }
        }
    }

    for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
        if (data.buffer_views[i].has_meshopt_compression) {
            return fail(GltfError::UnsupportedExtension, "meshopt compression is not supported");
        }
    }

    for (std::size_t i = 0; i < data.nodes_count; ++i) {
        const cgltf_node& node = data.nodes[i];
        if ((node.skin != nullptr) || (node.weights_count > 0) || node.has_mesh_gpu_instancing) {
            return fail(GltfError::UnsupportedSceneFeature, "skin, morph, or GPU instancing is not supported");
        }
    }

    return {};
}

// ---------------------------------------------------------------------------
// 7. 선언 예산
// ---------------------------------------------------------------------------

StageResult checkDeclaredBudgets(const cgltf_data& data, const GltfLimits& limits) {
    if (data.nodes_count > limits.maxNodes) {
        return fail(GltfError::SizeLimitExceeded, "node count exceeds the limit");
    }

    std::uint64_t vertexTotal = 0;
    std::uint64_t indexTotal = 0;

    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];
        if (mesh.primitives_count > limits.maxPrimitivesPerMesh) {
            return fail(GltfError::TooManyPrimitives, "primitive count exceeds the limit");
        }

        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
            if (position != nullptr) {
                if (!checkedAdd(vertexTotal, position->count, vertexTotal) || (vertexTotal > limits.maxVertices)) {
                    return fail(GltfError::SizeLimitExceeded, "vertex count exceeds the limit");
                }
            }

            if (primitive.indices != nullptr) {
                if (!checkedAdd(indexTotal, primitive.indices->count, indexTotal) || (indexTotal > limits.maxIndices)) {
                    return fail(GltfError::SizeLimitExceeded, "index count exceeds the limit");
                }
            }
        }
    }

    std::uint64_t externalReferences = 0;
    for (std::size_t i = 0; i < data.buffers_count; ++i) {
        const std::string_view uri = viewOf(data.buffers[i].uri);
        if (!uri.empty() && !isDataUri(uri)) {
            ++externalReferences;
        }
    }
    for (std::size_t i = 0; i < data.images_count; ++i) {
        const std::string_view uri = viewOf(data.images[i].uri);
        if (!uri.empty() && !isDataUri(uri)) {
            ++externalReferences;
        }
    }
    if (externalReferences > limits.maxExternalReferences) {
        return fail(GltfError::SizeLimitExceeded, "external reference count exceeds the limit");
    }

    return {};
}

} // namespace nxt::assets::gltf
