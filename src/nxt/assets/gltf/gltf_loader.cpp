#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/image/image_decoder.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nxt::assets::gltf {

namespace {

constexpr std::uint32_t kGlbMagic = 0x46546C67u;
constexpr std::uint32_t kGlbVersion = 2u;
constexpr std::uint32_t kGlbJsonChunk = 0x4E4F534Au;
constexpr std::uint32_t kGlbBinChunk = 0x004E4942u;

/// @brief 검사 단계 하나의 결과이다. 첫 오류만 보고한다.
struct StageResult {
    GltfError error = GltfError::None;
    std::string detail;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == GltfError::None;
    }
};

StageResult fail(GltfError error, std::string detail) {
    return StageResult{error, std::move(detail)};
}

GltfLoadResult failure(GltfError error, std::string detail) {
    GltfLoadResult result;
    result.error = error;
    result.detail = std::move(detail);
    return result;
}

bool checkedAdd(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if (a > std::numeric_limits<std::uint64_t>::max() - b) {
        return false;
    }
    out = a + b;
    return true;
}

bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if ((a != 0) && (b > std::numeric_limits<std::uint64_t>::max() / a)) {
        return false;
    }
    out = a * b;
    return true;
}

std::uint32_t readLe32(const std::byte* bytes) noexcept {
    return static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[0])) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[1])) << 8) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[2])) << 16) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[3])) << 24);
}

std::string_view viewOf(const char* text) noexcept {
    return text != nullptr ? std::string_view{text} : std::string_view{};
}

std::string lowerAscii(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char c : text) {
        if ((c >= 'A') && (c <= 'Z')) {
            result.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            result.push_back(c);
        }
    }
    return result;
}

bool isDataUri(std::string_view uri) noexcept {
    return uri.starts_with("data:");
}

bool hasUriSchema(std::string_view uri) noexcept {
    const std::size_t colon = uri.find(':');
    if ((colon == std::string_view::npos) || (colon == 0)) {
        return false;
    }

    for (std::size_t i = 0; i < colon; ++i) {
        const char c = uri[i];
        const bool alpha = ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z'));
        if (i == 0) {
            if (!alpha) {
                return false;
            }
            continue;
        }

        if (!alpha && !((c >= '0') && (c <= '9')) && (c != '+') && (c != '-') && (c != '.')) {
            return false;
        }
    }

    return true;
}

int hexValue(char c) noexcept {
    if ((c >= '0') && (c <= '9')) {
        return c - '0';
    }
    if ((c >= 'a') && (c <= 'f')) {
        return c - 'a' + 10;
    }
    if ((c >= 'A') && (c <= 'F')) {
        return c - 'A' + 10;
    }
    return -1;
}

std::optional<std::string> percentDecode(std::string_view text) {
    std::string result;
    result.reserve(text.size());

    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            if (text[i] == '\0') {
                return std::nullopt;
            }
            result.push_back(text[i]);
            continue;
        }

        if ((i + 2) >= text.size()) {
            return std::nullopt;
        }

        const int high = hexValue(text[i + 1]);
        const int low = hexValue(text[i + 2]);
        if ((high < 0) || (low < 0)) {
            return std::nullopt;
        }

        const char decoded = static_cast<char>((high << 4) | low);
        if (decoded == '\0') {
            return std::nullopt;
        }

        result.push_back(decoded);
        i += 2;
    }

    return result;
}

int base64Value(char c) noexcept {
    if ((c >= 'A') && (c <= 'Z')) {
        return c - 'A';
    }
    if ((c >= 'a') && (c <= 'z')) {
        return c - 'a' + 26;
    }
    if ((c >= '0') && (c <= '9')) {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

bool decodeBase64(std::string_view text, std::vector<std::byte>& out) {
    out.clear();

    if (text.empty()) {
        return true;
    }

    if ((text.size() % 4) != 0) {
        return false;
    }

    std::size_t padding = 0;
    if (text.back() == '=') {
        ++padding;
    }
    if ((text.size() >= 2) && (text[text.size() - 2] == '=')) {
        ++padding;
    }
    if (padding > 2) {
        return false;
    }

    out.reserve((text.size() / 4) * 3 - padding);

    std::uint32_t buffer = 0;
    int bits = 0;

    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '=') {
            if (i < (text.size() - padding)) {
                return false;
            }
            continue;
        }

        const int value = base64Value(c);
        if (value < 0) {
            return false;
        }

        buffer = (buffer << 6) | static_cast<std::uint32_t>(value);
        bits += 6;

        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::byte>((buffer >> bits) & 0xFFu));
        }
    }

    return true;
}

GltfError decodeDataUri(std::string_view uri, std::vector<std::byte>& out, std::string* mediaType,
                        std::string& detail) {
    const std::size_t comma = uri.find(',');
    if (comma == std::string_view::npos) {
        detail = "data URI has no comma";
        return GltfError::MalformedContainer;
    }

    const std::string_view metadata = uri.substr(5, comma - 5);
    if (!metadata.ends_with(";base64")) {
        detail = "data URI is not base64";
        return GltfError::UnsupportedUriScheme;
    }

    if (mediaType != nullptr) {
        *mediaType = std::string{metadata.substr(0, metadata.size() - 7)};
    }

    if (!decodeBase64(uri.substr(comma + 1), out)) {
        detail = "data URI base64 is invalid";
        return GltfError::MalformedContainer;
    }

    return GltfError::None;
}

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

// ---------------------------------------------------------------------------
// 8. primitive, 속성, accessor type/component, 재질
// ---------------------------------------------------------------------------

bool materialHasUnsupportedFeature(const cgltf_material& material, std::string& detail) {
    if (material.double_sided) {
        detail = "doubleSided material is not supported";
        return true;
    }
    if (material.alpha_mode != cgltf_alpha_mode_opaque) {
        detail = "non-opaque alpha mode is not supported";
        return true;
    }

    if (material.has_pbr_metallic_roughness) {
        const auto& pbr = material.pbr_metallic_roughness;
        if (pbr.metallic_roughness_texture.texture != nullptr) {
            detail = "metallic-roughness texture is not supported";
            return true;
        }

        const cgltf_texture_view& baseColor = pbr.base_color_texture;
        if (baseColor.texture != nullptr) {
            if (baseColor.texcoord != 0) {
                detail = "base color texture must use TEXCOORD_0";
                return true;
            }
            if (baseColor.has_transform) {
                detail = "texture transform is not supported";
                return true;
            }
            if (baseColor.texture->has_basisu || baseColor.texture->has_webp) {
                detail = "compressed base color texture is not supported";
                return true;
            }
            if (baseColor.texture->image == nullptr) {
                detail = "base color texture has no image";
                return true;
            }

            const cgltf_image& image = *baseColor.texture->image;
            if ((image.uri == nullptr) && (image.buffer_view == nullptr)) {
                detail = "base color image has neither uri nor bufferView";
                return true;
            }
        }
    }

    if (material.has_pbr_specular_glossiness || material.has_clearcoat || material.has_transmission ||
        material.has_volume || material.has_ior || material.has_specular || material.has_sheen ||
        material.has_emissive_strength || material.has_iridescence || material.has_diffuse_transmission ||
        material.has_anisotropy || material.has_dispersion) {
        detail = "material extension is not supported";
        return true;
    }

    if ((material.normal_texture.texture != nullptr) || (material.occlusion_texture.texture != nullptr) ||
        (material.emissive_texture.texture != nullptr)) {
        detail = "texture reference is not supported";
        return true;
    }

    if (material.extensions_count > 0) {
        detail = "material extension is not supported";
        return true;
    }

    return false;
}

using AccessorSet = std::unordered_set<const cgltf_accessor*>;

StageResult validatePrimitives(const cgltf_data& data, AccessorSet& vertexAccessors, AccessorSet& indexAccessors) {
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];
        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];

            if (primitive.type != cgltf_primitive_type_triangles) {
                return fail(GltfError::UnsupportedPrimitiveMode, "primitive mode is not TRIANGLES");
            }

            const cgltf_accessor* position = nullptr;
            const cgltf_accessor* texCoord = nullptr;

            for (std::size_t k = 0; k < primitive.attributes_count; ++k) {
                const cgltf_attribute& attribute = primitive.attributes[k];

                if ((attribute.type == cgltf_attribute_type_position) && (attribute.index == 0)) {
                    if (position != nullptr) {
                        return fail(GltfError::UnsupportedAttribute, "duplicate POSITION attribute");
                    }
                    position = attribute.data;
                    vertexAccessors.insert(position);
                } else if ((attribute.type == cgltf_attribute_type_texcoord) && (attribute.index == 0)) {
                    if (texCoord != nullptr) {
                        return fail(GltfError::UnsupportedAttribute, "duplicate TEXCOORD_0 attribute");
                    }
                    texCoord = attribute.data;
                    vertexAccessors.insert(texCoord);
                } else {
                    return fail(GltfError::UnsupportedAttribute, "only POSITION and TEXCOORD_0 are supported");
                }
            }

            if (position == nullptr) {
                return fail(GltfError::MissingRequiredField, "POSITION attribute is required");
            }

            if (position->type != cgltf_type_vec3) {
                return fail(GltfError::UnsupportedAccessorType, "POSITION must be VEC3");
            }
            if (position->component_type != cgltf_component_type_r_32f) {
                return fail(GltfError::UnsupportedComponentType, "POSITION must be float32");
            }
            if (position->is_sparse) {
                return fail(GltfError::UnsupportedAccessorType, "sparse POSITION is not supported");
            }

            if (texCoord != nullptr) {
                if (texCoord->type != cgltf_type_vec2) {
                    return fail(GltfError::UnsupportedAccessorType, "TEXCOORD_0 must be VEC2");
                }
                if (texCoord->component_type != cgltf_component_type_r_32f) {
                    return fail(GltfError::UnsupportedComponentType, "TEXCOORD_0 must be float32");
                }
                if (texCoord->is_sparse) {
                    return fail(GltfError::UnsupportedAccessorType, "sparse TEXCOORD_0 is not supported");
                }
            }

            if (primitive.indices != nullptr) {
                if (primitive.indices->type != cgltf_type_scalar) {
                    return fail(GltfError::UnsupportedAccessorType, "indices must be SCALAR");
                }
                if ((primitive.indices->component_type != cgltf_component_type_r_16u) &&
                    (primitive.indices->component_type != cgltf_component_type_r_32u)) {
                    return fail(GltfError::UnsupportedComponentType, "indices must be unsigned short or unsigned int");
                }
                if (primitive.indices->is_sparse) {
                    return fail(GltfError::UnsupportedAccessorType, "sparse indices are not supported");
                }
                indexAccessors.insert(primitive.indices);
            }

            if (primitive.material != nullptr) {
                std::string materialDetail;
                if (materialHasUnsupportedFeature(*primitive.material, materialDetail)) {
                    return fail(GltfError::UnsupportedMaterialFeature, std::move(materialDetail));
                }
            }
        }
    }

    return {};
}

/**
 * @brief 메시의 모든 primitive가 같은 baseColorTexture를 쓰는지 검사한다.
 *
 * 한 메시는 한 번의 draw이므로 primitive마다 다른 텍스처를 쓸 수 없다.
 * 텍스처가 있는 primitive는 TEXCOORD_0도 가져야 한다.
 */
StageResult validateBaseColorTextures(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];

        const cgltf_texture* sharedTexture = nullptr;
        cgltf_int sharedTexCoord = 0;
        bool anyTextured = false;

        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            const cgltf_material* material = primitive.material;
            if ((material == nullptr) || !material->has_pbr_metallic_roughness) {
                continue;
            }

            const cgltf_texture_view& view = material->pbr_metallic_roughness.base_color_texture;
            if (view.texture == nullptr) {
                continue;
            }

            if (!anyTextured) {
                anyTextured = true;
                sharedTexture = view.texture;
                sharedTexCoord = view.texcoord;
            } else if ((view.texture != sharedTexture) || (view.texcoord != sharedTexCoord)) {
                return fail(GltfError::UnsupportedMaterialFeature, "all primitives must share one base color texture");
            }
        }

        if (!anyTextured) {
            continue;
        }

        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            const cgltf_material* material = primitive.material;
            const bool hasTexture = (material != nullptr) && material->has_pbr_metallic_roughness &&
                                    (material->pbr_metallic_roughness.base_color_texture.texture == sharedTexture);
            if (!hasTexture) {
                return fail(GltfError::UnsupportedMaterialFeature, "mesh mixes textured and untextured primitives");
            }

            if (cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0) == nullptr) {
                return fail(GltfError::MissingRequiredField, "TEXCOORD_0 is required for a base color texture");
            }
        }
    }

    return {};
}

// ---------------------------------------------------------------------------
// 9. 외부 버퍼 참조 해석
// ---------------------------------------------------------------------------

struct BufferStorage {
    std::vector<std::vector<std::byte>> buffers;
};

StageResult loadBuffers(cgltf_data& data, const GltfBufferReader& readBuffer, const GltfLimits& limits,
                        BufferStorage& storage, std::uint64_t& totalBytes) {
    storage.buffers.reserve(data.buffers_count);

    for (std::size_t i = 0; i < data.buffers_count; ++i) {
        cgltf_buffer& buffer = data.buffers[i];

        if (buffer.uri == nullptr) {
            if ((i == 0) && (data.bin != nullptr) && (data.bin_size > 0)) {
                if (data.bin_size < buffer.size) {
                    return fail(GltfError::AccessorOutOfRange, "GLB BIN chunk is smaller than buffer byteLength");
                }
                buffer.data = const_cast<void*>(data.bin);
                buffer.data_free_method = cgltf_data_free_method_none;
            }
            continue;
        }

        const std::string_view uri = viewOf(buffer.uri);

        if (isDataUri(uri)) {
            std::vector<std::byte> decoded;
            std::string detail;
            const GltfError uriError = decodeDataUri(uri, decoded, nullptr, detail);
            if (uriError != GltfError::None) {
                return fail(uriError, std::move(detail));
            }
            if (decoded.size() < buffer.size) {
                return fail(GltfError::AccessorOutOfRange, "data URI is smaller than buffer byteLength");
            }

            storage.buffers.push_back(std::move(decoded));
            buffer.data = storage.buffers.back().data();
            buffer.data_free_method = cgltf_data_free_method_none;
            continue;
        }

        const std::optional<std::string> decodedUri = percentDecode(uri);
        if (!decodedUri.has_value()) {
            return fail(GltfError::FileNotFound, "buffer URI is not decodable");
        }
        if (hasUriSchema(*decodedUri)) {
            return fail(GltfError::UnsupportedUriScheme, "only data URIs and relative paths are supported");
        }

        if (!readBuffer) {
            return fail(GltfError::FileNotFound, "external buffer reader is not available");
        }

        std::vector<std::byte> loaded;
        const GltfError readError = readBuffer(*decodedUri, buffer.size, loaded);
        if (readError != GltfError::None) {
            return fail(readError, "external buffer could not be read: " + *decodedUri);
        }
        if (loaded.size() < buffer.size) {
            return fail(GltfError::AccessorOutOfRange, "external buffer is smaller than buffer byteLength");
        }

        if (!checkedAdd(totalBytes, loaded.size(), totalBytes) || (totalBytes > limits.maxFileBytes)) {
            return fail(GltfError::FileTooLarge, "glTF plus external buffers exceed the size limit");
        }

        storage.buffers.push_back(std::move(loaded));
        buffer.data = storage.buffers.back().data();
        buffer.data_free_method = cgltf_data_free_method_none;
    }

    return {};
}

// ---------------------------------------------------------------------------
// 10. bufferView 범위, accessor 범위, stride, 인덱스 값
// ---------------------------------------------------------------------------

StageResult validateBufferViews(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
        const cgltf_buffer_view& view = data.buffer_views[i];

        if (view.buffer == nullptr) {
            return fail(GltfError::MissingRequiredField, "bufferView has no buffer");
        }
        if (view.buffer->data == nullptr) {
            return fail(GltfError::AccessorOutOfRange, "buffer data is not available");
        }

        std::uint64_t viewEnd = 0;
        if (!checkedAdd(view.offset, view.size, viewEnd)) {
            return fail(GltfError::AccessorOutOfRange, "bufferView range overflows");
        }
        if (viewEnd > view.buffer->size) {
            return fail(GltfError::AccessorOutOfRange, "bufferView exceeds buffer byteLength");
        }
    }

    return {};
}

StageResult validateAccessors(const cgltf_data& data, const AccessorSet& vertexAccessors,
                              const AccessorSet& indexAccessors) {
    for (std::size_t i = 0; i < data.accessors_count; ++i) {
        const cgltf_accessor& accessor = data.accessors[i];

        if (accessor.type == cgltf_type_invalid) {
            return fail(GltfError::UnsupportedAccessorType, "accessor type is invalid");
        }
        if (accessor.component_type == cgltf_component_type_invalid) {
            return fail(GltfError::UnsupportedComponentType, "accessor component type is invalid");
        }
        if (accessor.is_sparse) {
            return fail(GltfError::UnsupportedAccessorType, "sparse accessors are not supported");
        }
        if (accessor.buffer_view == nullptr) {
            return fail(GltfError::AccessorOutOfRange, "accessor has no bufferView");
        }
        if (accessor.count == 0) {
            continue;
        }

        const std::uint64_t componentSize = cgltf_component_size(accessor.component_type);
        const std::uint64_t elementSize = cgltf_calc_size(accessor.type, accessor.component_type);
        if ((componentSize == 0) || (elementSize == 0)) {
            return fail(GltfError::UnsupportedComponentType, "accessor element size is invalid");
        }

        if ((accessor.offset % componentSize) != 0) {
            return fail(GltfError::InvalidStride, "accessor byteOffset is not aligned");
        }
        if (accessor.stride < elementSize) {
            return fail(GltfError::InvalidStride, "accessor stride is smaller than element size");
        }
        if ((accessor.stride % componentSize) != 0) {
            return fail(GltfError::InvalidStride, "accessor stride is not aligned");
        }

        if (indexAccessors.contains(&accessor)) {
            if (accessor.stride != componentSize) {
                return fail(GltfError::InvalidStride, "index accessor stride must equal component size");
            }
        } else if (vertexAccessors.contains(&accessor)) {
            if ((accessor.stride % 4) != 0) {
                return fail(GltfError::InvalidStride, "vertex accessor stride must be 4-byte aligned");
            }

            std::uint64_t effectiveOffset = 0;
            if (!checkedAdd(accessor.buffer_view->offset, accessor.offset, effectiveOffset) ||
                ((effectiveOffset % 4) != 0)) {
                return fail(GltfError::InvalidStride, "vertex accessor byteOffset must be 4-byte aligned");
            }
        }

        if ((accessor.buffer_view->stride != 0) && (accessor.buffer_view->stride < elementSize)) {
            return fail(GltfError::InvalidStride, "bufferView byteStride is smaller than element size");
        }

        std::uint64_t required = 0;
        if (!checkedMul(accessor.stride, accessor.count - 1, required) ||
            !checkedAdd(required, accessor.offset, required) || !checkedAdd(required, elementSize, required)) {
            return fail(GltfError::AccessorOutOfRange, "accessor range overflows");
        }
        if (required > accessor.buffer_view->size) {
            return fail(GltfError::AccessorOutOfRange, "accessor exceeds bufferView range");
        }
    }

    return {};
}

StageResult validateIndexValues(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];
        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            if (primitive.indices == nullptr) {
                continue;
            }

            const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
            if (position == nullptr) {
                continue;
            }

            for (std::size_t k = 0; k < primitive.indices->count; ++k) {
                const cgltf_size index = cgltf_accessor_read_index(primitive.indices, k);
                if (index >= position->count) {
                    return fail(GltfError::IndexOutOfRange, "index is greater than or equal to vertex count");
                }
            }
        }
    }

    return {};
}

// ---------------------------------------------------------------------------
// 11. 노드 변환
// ---------------------------------------------------------------------------

StageResult validateNodeTransforms(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.nodes_count; ++i) {
        const cgltf_node& node = data.nodes[i];

        if (node.has_matrix && (node.has_translation || node.has_rotation || node.has_scale)) {
            return fail(GltfError::InvalidNodeTransform, "node has both matrix and TRS");
        }

        if (node.has_matrix && !finiteArray(node.matrix, 16)) {
            return fail(GltfError::InvalidNodeTransform, "node matrix contains a non-finite value");
        }
        if (node.has_translation && !finiteArray(node.translation, 3)) {
            return fail(GltfError::InvalidNodeTransform, "node translation contains a non-finite value");
        }
        if (node.has_rotation) {
            if (!finiteArray(node.rotation, 4)) {
                return fail(GltfError::InvalidNodeTransform, "node rotation contains a non-finite value");
            }

            const float norm = node.rotation[0] * node.rotation[0] + node.rotation[1] * node.rotation[1] +
                               node.rotation[2] * node.rotation[2] + node.rotation[3] * node.rotation[3];
            if (!std::isfinite(norm) || !(norm > 0.0f)) {
                return fail(GltfError::InvalidNodeTransform, "node rotation is not a valid quaternion");
            }
        }
        if (node.has_scale && !finiteArray(node.scale, 3)) {
            return fail(GltfError::InvalidNodeTransform, "node scale contains a non-finite value");
        }

        if (!validParentChain(&node, data.nodes_count)) {
            return fail(GltfError::InvalidNodeTransform, "node hierarchy contains a cycle");
        }

        std::array<float, 16> local{};
        cgltf_node_transform_local(&node, local.data());

        if (!finiteArray(local.data(), local.size())) {
            return fail(GltfError::InvalidNodeTransform, "node local transform contains a non-finite value");
        }
        if (determinant3(local.data()) < 0.0f) {
            return fail(GltfError::InvalidNodeTransform, "node local transform has a negative determinant");
        }
    }

    return {};
}

const cgltf_node* findMeshNode(const cgltf_data& data, bool& multiple, std::string& detail) {
    multiple = false;

    std::vector<const cgltf_node*> stack;
    std::vector<const cgltf_node*> visited;

    const cgltf_scene* scene = data.scene;
    if (scene == nullptr && data.scenes_count > 0) {
        scene = &data.scenes[0];
    }

    if (scene != nullptr) {
        for (std::size_t i = 0; i < scene->nodes_count; ++i) {
            if (scene->nodes[i] != nullptr) {
                stack.push_back(scene->nodes[i]);
            }
        }
    } else {
        for (std::size_t i = 0; i < data.nodes_count; ++i) {
            stack.push_back(&data.nodes[i]);
        }
    }

    const cgltf_node* found = nullptr;
    while (!stack.empty()) {
        const cgltf_node* node = stack.back();
        stack.pop_back();

        if (node == nullptr) {
            continue;
        }
        if (std::find(visited.begin(), visited.end(), node) != visited.end()) {
            continue;
        }
        visited.push_back(node);

        if (node->mesh != nullptr) {
            if (found != nullptr) {
                multiple = true;
                detail = "multiple mesh instances are not supported by 2-A";
                return found;
            }
            found = node;
        }

        for (std::size_t i = 0; i < node->children_count; ++i) {
            stack.push_back(node->children[i]);
        }
    }

    return found;
}

StageResult resolveMeshNode(const cgltf_data& data, const cgltf_node*& out) {
    bool multiple = false;
    std::string detail;
    const cgltf_node* meshNode = findMeshNode(data, multiple, detail);

    if (multiple) {
        return fail(GltfError::UnsupportedSceneFeature, std::move(detail));
    }
    if ((meshNode == nullptr) || (meshNode->mesh == nullptr)) {
        return fail(GltfError::EmptyMesh, "no mesh node exists in the scene");
    }

    out = meshNode;
    return {};
}

StageResult computeWorldTransform(const cgltf_node& node, std::array<float, 16>& world) {
    cgltf_node_transform_world(&node, world.data());
    if (!finiteArray(world.data(), world.size())) {
        return fail(GltfError::InvalidNodeTransform, "node world transform contains a non-finite value");
    }
    if (determinant3(world.data()) < 0.0f) {
        return fail(GltfError::InvalidNodeTransform, "node world transform has a negative determinant");
    }

    return {};
}

// ---------------------------------------------------------------------------
// 12. base color 이미지 참조
// ---------------------------------------------------------------------------

/**
 * @brief 메시가 참조하는 baseColorTexture 이미지의 위치를 기록한다.
 *
 * 이미지 참조의 문제는 GltfImageRef::error로 남기고 메시 로딩을 실패시키지
 * 않는다. 외부 파일은 경로만 담고 실제 읽기는 텍스처 요청이 담당한다.
 */
void resolveBaseColorImage(const cgltf_data& data, const cgltf_node& meshNode, std::optional<GltfImageRef>& out) {
    out.reset();
    if (meshNode.mesh == nullptr) {
        return;
    }

    const cgltf_mesh& mesh = *meshNode.mesh;
    const cgltf_texture_view* shared = nullptr;
    for (std::size_t i = 0; i < mesh.primitives_count; ++i) {
        const cgltf_material* material = mesh.primitives[i].material;
        if ((material == nullptr) || !material->has_pbr_metallic_roughness) {
            continue;
        }

        const cgltf_texture_view& view = material->pbr_metallic_roughness.base_color_texture;
        if (view.texture != nullptr) {
            shared = &view;
            break;
        }
    }

    if (shared == nullptr) {
        return;
    }

    GltfImageRef ref;
    const cgltf_texture& texture = *shared->texture;
    ref.texCoord = static_cast<std::uint32_t>(shared->texcoord);
    ref.textureIndex = static_cast<std::uint32_t>(&texture - data.textures);
    if (texture.sampler != nullptr) {
        ref.samplerIndex = static_cast<std::uint32_t>(texture.sampler - data.samplers);
    }

    if (texture.image == nullptr) {
        ref.error = texture::TextureError::MissingImageSource;
        ref.detail = "base color texture has no image";
        out = std::move(ref);
        return;
    }

    const cgltf_image& image = *texture.image;
    ref.imageIndex = static_cast<std::uint32_t>(&image - data.images);
    const std::string_view mimeType = viewOf(image.mime_type);
    ref.mimeType = std::string{mimeType};

    if (image.buffer_view != nullptr) {
        ref.storage = texture::TextureStorage::BufferView;
        if (mimeType.empty()) {
            ref.error = texture::TextureError::UnsupportedMimeType;
            ref.detail = "bufferView image requires a supported mimeType";
            out = std::move(ref);
            return;
        }
        if (!texture::formatFromMime(mimeType).has_value()) {
            ref.error = texture::TextureError::UnsupportedMimeType;
            ref.detail = "bufferView image mimeType is not PNG or JPEG";
            out = std::move(ref);
            return;
        }

        const cgltf_buffer_view& view = *image.buffer_view;
        if ((view.buffer == nullptr) || (view.buffer->data == nullptr)) {
            ref.error = texture::TextureError::ImageOutOfRange;
            ref.detail = "bufferView image data is not available";
            out = std::move(ref);
            return;
        }

        const auto* begin = static_cast<const std::byte*>(view.buffer->data) + view.offset;
        ref.bytes.assign(begin, begin + view.size);
        out = std::move(ref);
        return;
    }

    if (image.uri != nullptr) {
        const std::string_view uri = viewOf(image.uri);

        if (isDataUri(uri)) {
            ref.storage = texture::TextureStorage::DataUriBase64;

            std::string mediaType;
            std::string detail;
            const GltfError decodeError = decodeDataUri(uri, ref.bytes, &mediaType, detail);
            if (decodeError != GltfError::None) {
                ref.error = texture::TextureError::MalformedImage;
                ref.detail = std::move(detail);
                out = std::move(ref);
                return;
            }

            if (!mediaType.empty()) {
                ref.mimeType = mediaType;
                if (!texture::formatFromMime(mediaType).has_value()) {
                    ref.error = texture::TextureError::UnsupportedMimeType;
                    ref.detail = "data URI image media type is not PNG or JPEG";
                    out = std::move(ref);
                    return;
                }
            }
        } else {
            ref.storage = texture::TextureStorage::ExternalFile;

            const std::optional<std::string> decodedUri = percentDecode(uri);
            if (!decodedUri.has_value()) {
                ref.error = texture::TextureError::FileNotFound;
                ref.detail = "image URI is not decodable";
                out = std::move(ref);
                return;
            }
            if (hasUriSchema(*decodedUri)) {
                ref.error = texture::TextureError::UnsupportedUriScheme;
                ref.detail = "only data URIs and relative image paths are supported";
                out = std::move(ref);
                return;
            }
            if (!texture::formatFromPath(*decodedUri).has_value()) {
                ref.error = texture::TextureError::UnsupportedFormat;
                ref.detail = "only .png, .jpg, and .jpeg images are supported";
                out = std::move(ref);
                return;
            }
            if (!mimeType.empty() && !texture::formatFromMime(mimeType).has_value()) {
                ref.error = texture::TextureError::UnsupportedMimeType;
                ref.detail = "image mimeType is not PNG or JPEG";
                out = std::move(ref);
                return;
            }

            ref.uri = *decodedUri;
        }

        out = std::move(ref);
        return;
    }

    ref.error = texture::TextureError::MissingImageSource;
    ref.detail = "image has neither uri nor bufferView";
    out = std::move(ref);
}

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

    for (std::size_t i = 0; i < mesh.primitives_count; ++i) {
        const cgltf_primitive& primitive = mesh.primitives[i];

        const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
        const cgltf_accessor* texCoord = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);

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
    }

    if (cpuMesh.vertices.empty()) {
        return failure(GltfError::EmptyMesh, "mesh has no vertices");
    }

    std::copy(world.begin(), world.end(), cpuMesh.transform.begin());

    GltfLoadResult result;
    result.mesh = std::move(cpuMesh);
    return result;
}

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
