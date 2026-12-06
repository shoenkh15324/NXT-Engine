#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nxt::assets::gltf {

/**
 * @brief 메시의 baseColorTexture가 가리키는 이미지 참조이다.
 *
 * 메시 요청은 이 참조만 만들고 이미지 바이트를 GPU에 올리지 않는다.
 * 외부 파일은 `uri`만 담고, data URI·bufferView는 이미 메모리에 있으므로
 * `bytes`에 복사한다. 이미지 참조 자체의 문제는 `error`로 남겨 메시 로딩을
 * 실패시키지 않는다. 텍스처 요청이 이 오류를 원래 핸들과 함께 보고한다.
 */
struct GltfImageRef {
    texture::TextureError error{texture::TextureError::None};
    std::string detail;
    texture::TextureStorage storage{texture::TextureStorage::ExternalFile};
    std::uint32_t imageIndex{0};
    std::uint32_t textureIndex{0};
    std::uint32_t samplerIndex{texture::kNoSamplerIndex};
    std::uint32_t texCoord{0};
    std::string mimeType;
    std::string uri;
    std::vector<std::byte> bytes;
};

/// @brief 로더의 성공·실패 결과이다.
struct GltfLoadResult {
    GltfError error = GltfError::None;
    CpuMesh mesh;
    std::optional<GltfImageRef> image;
    std::string detail;

    /// @brief 메인 파일 + 외부 버퍼 읽기 시간이다.
    std::uint64_t readNs = 0;

    /// @brief 파일 읽기를 제외한 파싱 시간이다.
    std::uint64_t parseNs = 0;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == GltfError::None;
    }
};

/**
 * @brief 외부 버퍼 파일을 읽는 콜백이다.
 *
 * `uri`는 퍼센트 디코딩이 끝난 glTF 기준 상대 경로이다.
 * 성공하면 `out`에 바이트를 채우고 GltfError::None을 반환한다.
 */
using GltfBufferReader =
    std::function<GltfError(std::string_view uri, std::uint64_t declaredSize, std::vector<std::byte>& out)>;

/**
 * @brief 메모리의 glTF/GLB 바이트를 파싱한다.
 *
 * 파일 I/O가 없으며 외부 버퍼는 readBuffer로 공급한다.
 * readBuffer가 비어 있으면 외부 버퍼는 FileNotFound가 된다.
 */
[[nodiscard]]
GltfLoadResult parseGltf(GltfContainer container, std::span<const std::byte> bytes, const GltfBufferReader& readBuffer,
                         const GltfLimits& limits = kGltfLimits);

/// @brief 외부 버퍼 읽기 없이 파싱한다. data URI와 GLB BIN만 지원한다.
[[nodiscard]]
GltfLoadResult parseGltf(GltfContainer container, std::span<const std::byte> bytes,
                         const GltfLimits& limits = kGltfLimits);

/**
 * @brief contentRoot 기준 상대 경로의 glTF/GLB 파일을 읽고 파싱한다.
 *
 * 경로 검증, 파일 크기, 외부 버퍼 경로 포함 검사는 이 함수가 담당한다.
 */
[[nodiscard]]
GltfLoadResult loadGltfFile(const std::filesystem::path& contentRoot, std::string_view relativePath,
                            const GltfLimits& limits = kGltfLimits);

} // namespace nxt::assets::gltf
