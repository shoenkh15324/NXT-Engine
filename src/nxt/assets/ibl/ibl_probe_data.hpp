#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nxt::assets::ibl {

/// @brief 큐브맵 면 수이다.
inline constexpr std::uint32_t kCubemapFaceCount = 6;

/// @brief IBL 데이터를 만들 때 쓰는 고정 설정이다.
struct IblProbeSettings {
    /// @brief 원본 절차적 환경 큐브맵 한 면의 해상도이다.
    std::uint32_t environmentSize = 128;

    /// @brief irradiance map 한 면의 해상도이다.
    std::uint32_t irradianceSize = 32;

    /// @brief pre-filtered map 밉 0 한 면의 해상도이다.
    std::uint32_t prefilterSize = 128;

    /// @brief pre-filtered map 밉 단계 수이다. 128 기준 5밉(128 ~ 8)이다.
    std::uint32_t prefilterMipLevels = 5;

    /// @brief BRDF LUT 한 변의 해상도이다.
    std::uint32_t brdfLutSize = 512;

    /// @brief irradiance 적분 샘플 수이다.
    std::uint32_t irradianceSamples = 64;

    /// @brief prefilter 적분 샘플 수이다.
    std::uint32_t prefilterSamples = 64;

    /// @brief BRDF LUT 적분 샘플 수이다.
    std::uint32_t brdfSamples = 64;
};

/// @brief RGBA float 큐브맵 데이터이다. mip-major, face-major, row-major 순서이다.
struct IblCubemapData {
    /// @brief 밉 0 한 면의 해상도이다.
    std::uint32_t size = 0;

    /// @brief 밉 단계 수이다.
    std::uint32_t mipLevels = 1;

    /// @brief RGBA float 텍셀 배열이다. 한 텍셀은 float 4개이다.
    std::vector<float> pixels;

    /// @brief 지정한 밉의 한 면 해상도를 반환한다.
    [[nodiscard]]
    std::uint32_t mipExtent(std::uint32_t mip) const noexcept;

    /// @brief 지정한 밉·면의 첫 float 인덱스를 반환한다.
    [[nodiscard]]
    std::size_t mipFaceOffset(std::uint32_t mip, std::uint32_t face) const noexcept;
};

/// @brief RG float BRDF LUT 데이터이다. row-major이며 x=NdotV, y=roughness이다.
struct IblBrdfLutData {
    /// @brief LUT 한 변의 해상도이다.
    std::uint32_t size = 0;

    /// @brief RG float 텍셀 배열이다. 한 텍셀은 float 2개이다.
    std::vector<float> pixels;
};

/// @brief renderer가 업로드할 IBL CPU 데이터 묶음이다.
struct IblProbeData {
    IblCubemapData environment;
    IblCubemapData irradiance;
    IblCubemapData prefiltered;
    IblBrdfLutData brdfLut;

    /// @brief CPU 데이터 전체 바이트 수이다.
    [[nodiscard]]
    std::uint64_t cpuBytes() const noexcept;
};

/// @brief 설정에 맞는 IBL 데이터를 절차적으로 생성한다.
[[nodiscard]]
IblProbeData generateIblProbeData(const IblProbeSettings& settings);

} // namespace nxt::assets::ibl
