#pragma once

// gltf 분할 구현 파일들이 공유하는 내부 선언이다. 공개 헤더가 아니므로
// nxt_assets 타깃의 PRIVATE FILE_SET에만 등록한다.

#include <array>
#include <cgltf.h>
#include <cstddef>
#include <cstdint>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace nxt::assets::gltf {

inline constexpr std::uint32_t kGlbMagic = 0x46546C67u;
inline constexpr std::uint32_t kGlbVersion = 2u;
inline constexpr std::uint32_t kGlbJsonChunk = 0x4E4F534Au;
inline constexpr std::uint32_t kGlbBinChunk = 0x004E4942u;

/// @brief 검사 단계 하나의 결과이다. 첫 오류만 보고한다.
struct StageResult {
    GltfError error = GltfError::None;
    std::string detail;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == GltfError::None;
    }
};

inline StageResult fail(GltfError error, std::string detail) {
    return StageResult{error, std::move(detail)};
}

inline GltfLoadResult failure(GltfError error, std::string detail) {
    GltfLoadResult result;
    result.error = error;
    result.detail = std::move(detail);
    return result;
}

using AccessorSet = std::unordered_set<const cgltf_accessor*>;

struct BufferStorage {
    std::vector<std::vector<std::byte>> buffers;
};

// uri / base64 / data-uri helpers (gltf_uri.cpp)
bool checkedAdd(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept;
bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept;
std::uint32_t readLe32(const std::byte* bytes) noexcept;
std::string_view viewOf(const char* text) noexcept;
std::string lowerAscii(std::string_view text);
bool isDataUri(std::string_view uri) noexcept;
bool hasUriSchema(std::string_view uri) noexcept;
int hexValue(char c) noexcept;
std::optional<std::string> percentDecode(std::string_view text);
int base64Value(char c) noexcept;
bool decodeBase64(std::string_view text, std::vector<std::byte>& out);
GltfError decodeDataUri(std::string_view uri, std::vector<std::byte>& out, std::string* mediaType, std::string& detail);

// container / schema checks (gltf_container.cpp)
StageResult checkContainer(GltfContainer container, std::span<const std::byte> bytes, const GltfLimits& limits);
GltfError parseCgltf(GltfContainer container, std::span<const std::byte> bytes, cgltf_data** out, std::string& detail);
bool isVersion2(std::string_view version) noexcept;
bool finiteArray(const float* values, std::size_t count) noexcept;
float determinant3(const float* matrix) noexcept;
bool validParentChain(const cgltf_node* node, std::size_t nodeCount) noexcept;
StageResult checkDocumentSchema(const cgltf_data& data);
StageResult checkSupportedFeatures(const cgltf_data& data);
StageResult checkDeclaredBudgets(const cgltf_data& data, const GltfLimits& limits);

// validation stages (gltf_validate.cpp)
bool materialHasUnsupportedFeature(const cgltf_material& material, std::string& detail);
StageResult validatePrimitives(const cgltf_data& data, AccessorSet& vertexAccessors, AccessorSet& indexAccessors);
StageResult validateBaseColorTextures(const cgltf_data& data);
StageResult loadBuffers(cgltf_data& data, const GltfBufferReader& readBuffer, const GltfLimits& limits,
                        BufferStorage& storage, std::uint64_t& totalBytes);
StageResult validateBufferViews(const cgltf_data& data);
StageResult validateAccessors(const cgltf_data& data, const AccessorSet& vertexAccessors,
                              const AccessorSet& indexAccessors);
StageResult validateIndexValues(const cgltf_data& data);
StageResult validateNodeTransforms(const cgltf_data& data);

// mesh node resolution (gltf_resolve.cpp)
const cgltf_node* findMeshNode(const cgltf_data& data, bool& multiple, std::string& detail);
StageResult resolveMeshNode(const cgltf_data& data, const cgltf_node*& out);
StageResult computeWorldTransform(const cgltf_node& node, std::array<float, 16>& world);
void resolveBaseColorImage(const cgltf_data& data, const cgltf_node& meshNode, std::optional<GltfImageRef>& out);

// CPU mesh build (gltf_loader.cpp)
GltfLoadResult buildCpuMesh(const cgltf_node& meshNode, const GltfLimits& limits, const std::array<float, 16>& world);

} // namespace nxt::assets::gltf
