#pragma once

#include <cstdint>
#include <filesystem>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/cpu_image.hpp>
#include <string>
#include <string_view>

namespace nxt::assets::gltf {

/**
 * @brief glTF 메시의 baseColorTexture를 CPU 이미지로 디코딩한 결과이다.
 *
 * `sourcePath`와 `imageIndex`는 실패를 원래 요청과 연결하기 위한 정보다.
 * 텍스처 실패는 메시 로딩 결과와 분리되어 있으며, 실패해도 기존 씬·메시는
 * 바뀌지 않는다.
 */
struct TextureLoadResult {
    texture::TextureError error = texture::TextureError::None;

    CpuImage image;

    std::string detail;

    /// @brief 요청한 glTF의 'content/' 기준 상대 경로이다.
    std::string sourcePath;

    /// @brief 해석된 이미지 위치이다. 외부 파일이면 상대 URI, 내장이면 빈 값이다.
    std::string imageUri;

    std::uint32_t imageIndex{0};
    std::uint32_t textureIndex{0};
    std::uint32_t samplerIndex{texture::kNoSamplerIndex};
    std::uint32_t texCoord{0};

    /// @brief glTF 파일과 외부 이미지 읽기 시간이다. (ns)
    std::uint64_t readNs{0};

    /// @brief 이미지 헤더 검사와 픽셀 디코딩 시간이다. (ns)
    std::uint64_t decodeNs{0};

    [[nodiscard]]
    bool ok() const noexcept {
        return error == texture::TextureError::None;
    }
};

/**
 * @brief glTF 하나에서 메시의 base color 이미지를 읽어 RGBA8로 디코딩한다.
 *
 * 지원 범위는 `docs/assets/texture-contract.md`에 고정돼 있다.
 * 메시가 baseColorTexture를 참조하지 않으면 `no_texture_reference`를
 * 반환하며, 이는 호출자가 단색 렌더링으로 대체해야 한다는 뜻이다.
 *
 * @note Thread safety: 파일 읽기·디코딩만 하며 공유 상태를 쓰지 않는다.
 *       여러 worker가 동시에 호출해도 된다.
 */
[[nodiscard]]
TextureLoadResult loadGltfTexture(const std::filesystem::path& contentRoot, std::string_view relativePath,
                                  texture::TextureColorSpace colorSpace = texture::TextureColorSpace::Srgb,
                                  const texture::TextureLimits& limits = texture::kTextureLimits,
                                  const GltfLimits& gltfLimits = kGltfLimits);

} // namespace nxt::assets::gltf
