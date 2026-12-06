#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/assets/texture/texture_contract.hpp>
#include <vector>

namespace nxt::assets {

/**
 * @brief 디코딩이 끝난 CPU 이미지이다.
 *
 * 픽셀은 `RGBA8`로 채널이 펼쳐져 있고, 행 우선(row-major)이며 왼쪽 위가
 * 첫 행이다. UV 원점 규칙은 `texture::kTextureUvOrigin`을 따른다.
 *
 * CpuImage는 AssetManager가 소유하며 CpuReady 상태에서만 resolve()로 접근한다.
 * 복사는 큰 버퍼를 조용히 복제하므로 금지하고 이동만 허용한다.
 */
struct CpuImage {
    CpuImage() = default;
    ~CpuImage() = default;

    CpuImage(const CpuImage&) = delete;
    CpuImage& operator=(const CpuImage&) = delete;
    CpuImage(CpuImage&&) = default;
    CpuImage& operator=(CpuImage&&) = default;

    [[nodiscard]]
    bool empty() const noexcept {
        return pixels.empty();
    }

    /// @brief 한 행이 차지하는 바이트 수이다. RGBA8이므로 width x 4 이다.
    [[nodiscard]]
    std::size_t rowPitch() const noexcept {
        return static_cast<std::size_t>(width) * texture::kTextureChannels;
    }

    /// @brief y번째 행의 첫 픽셀 포인터이다. 범위 검사는 호출자 책임이다.
    [[nodiscard]]
    const std::byte* rowData(std::uint32_t y) const noexcept {
        return pixels.data() + (static_cast<std::size_t>(y) * rowPitch());
    }

    /// @brief 디코딩된 픽셀 바이트 수이다. 소유량 로그·검증에 쓴다.
    [[nodiscard]]
    std::uint64_t byteSize() const noexcept {
        return static_cast<std::uint64_t>(pixels.size());
    }

    std::uint32_t width{0};
    std::uint32_t height{0};
    texture::TexturePixelFormat format{texture::TexturePixelFormat::Rgba8Srgb};
    std::vector<std::byte> pixels;
};

} // namespace nxt::assets
