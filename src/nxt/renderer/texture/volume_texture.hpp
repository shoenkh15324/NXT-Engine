#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <nxt/graphics/rhi/rhi.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 볼륨 텍스처 가로 복셀 수이다 (6-B1). 정적 볼륨 하나의 고정 해상도이다.
inline constexpr std::uint32_t kVolumeTextureWidth = 32u;

/// @brief 볼륨 텍스처 세로 복셀 수이다 (6-B1).
inline constexpr std::uint32_t kVolumeTextureHeight = 32u;

/// @brief 볼륨 텍스처 깊이(슬라이스 수)이다 (6-B1).
inline constexpr std::uint32_t kVolumeTextureDepth = 32u;

/// @brief 복셀당 채널 수이다. R=밀도, G=색 R, B=색 G, A=색 B 순서이다 (6-B1).
inline constexpr std::uint32_t kVolumeTextureChannels = 4u;

/// @brief 볼륨 전체 복셀 수이다 (32 × 32 × 32 = 32,768).
inline constexpr std::uint32_t kVolumeTextureVoxelCount =
    kVolumeTextureWidth * kVolumeTextureHeight * kVolumeTextureDepth;

/// @brief RGBA32F 텍셀 하나의 바이트 수이다 (4채널 × 4바이트 = 16).
inline constexpr std::uint32_t kVolumeTextureTexelBytes =
    kVolumeTextureChannels * static_cast<std::uint32_t>(sizeof(float));

/// @brief 볼륨 이미지가 차지하는 GPU 바이트이다 (32,768 × 16 = 524,288).
inline constexpr std::uint64_t kVolumeTextureBytes =
    static_cast<std::uint64_t>(kVolumeTextureVoxelCount) * kVolumeTextureTexelBytes;

/// @brief CPU 초기 데이터가 담는 float 수이다 (32,768 × 4 = 131,072).
inline constexpr std::size_t kVolumeTextureFloatCount =
    static_cast<std::size_t>(kVolumeTextureVoxelCount) * static_cast<std::size_t>(kVolumeTextureChannels);

/// @brief 볼륨 해상도(한 변 복셀 수) 기본값이다 (6-B4). 6-B1의 32³ 계약을 유지한다.
inline constexpr std::uint32_t kDefaultVolumeTextureSize = kVolumeTextureWidth;

/// @brief 볼륨 해상도 하한이다 (6-B4). 검증 프로브 네 개가 성립하는 최소 크기이다.
inline constexpr std::uint32_t kMinVolumeTextureSize = 8u;

/// @brief 볼륨 해상도 상한이다 (6-B4). 128³ RGBA32F = 32MiB이다.
inline constexpr std::uint32_t kMaxVolumeTextureSize = 128u;

/// @brief 한 변이 size인 정육면체 볼륨의 복셀 수이다 (6-B4).
[[nodiscard]]
constexpr std::uint32_t volumeTextureVoxelCount(std::uint32_t size) noexcept {
    return size * size * size;
}

/// @brief 한 변이 size인 볼륨 이미지의 GPU 바이트이다 (6-B4).
[[nodiscard]]
constexpr std::uint64_t volumeTextureBytesFor(std::uint32_t size) noexcept {
    return static_cast<std::uint64_t>(volumeTextureVoxelCount(size)) * kVolumeTextureTexelBytes;
}

/// @brief 한 변이 size인 볼륨 초기 데이터의 float 수이다 (6-B4).
[[nodiscard]]
constexpr std::size_t volumeTextureFloatCountFor(std::uint32_t size) noexcept {
    return static_cast<std::size_t>(volumeTextureVoxelCount(size)) * static_cast<std::size_t>(kVolumeTextureChannels);
}

/// @brief 해상도를 [kMinVolumeTextureSize, kMaxVolumeTextureSize] 범위로 자른다 (6-B4).
[[nodiscard]]
constexpr std::uint32_t clampVolumeTextureSize(std::uint32_t size) noexcept {
    if (size < kMinVolumeTextureSize) {
        return kMinVolumeTextureSize;
    }
    return (size > kMaxVolumeTextureSize) ? kMaxVolumeTextureSize : size;
}

static_assert(kVolumeTextureBytes == volumeTextureBytesFor(kVolumeTextureWidth),
              "기본 32^3 바이트 상수와 해상도 공식이 어긋난다.");

/// @brief 샘플링 검증 compute 셰이더의 descriptor set 번호이다.
inline constexpr std::uint32_t kVolumeSampleSet = 0u;

/// @brief 검증 셰이더가 읽는 sampler3D binding 번호이다.
inline constexpr std::uint32_t kVolumeSampleSamplerBinding = 0u;

/// @brief 검증 셰이더가 프로브 결과를 쓰는 storage buffer binding 번호이다.
inline constexpr std::uint32_t kVolumeSampleOutputBinding = 1u;

/// @brief 샘플링 검증 프로브 수이다. volume_sample.comp의 프로브 분기와 같아야 한다.
inline constexpr std::uint32_t kVolumeSampleProbeCount = 4u;

/// @brief 검증 셰이더의 local_size_x이다. 프로브 수 이상이어야 한다.
inline constexpr std::uint32_t kVolumeSampleWorkgroupSize = 4u;

/// @brief 프로브 결과가 차지하는 float 수이다 (4프로브 × RGBA 4 = 16).
inline constexpr std::uint32_t kVolumeSampleOutputFloats = kVolumeSampleProbeCount * kVolumeTextureChannels;

/// @brief 프로브 결과 storage buffer 크기(바이트)이다 (16 × 4 = 64).
inline constexpr std::uint64_t kVolumeSampleOutputBytes =
    static_cast<std::uint64_t>(kVolumeSampleOutputFloats) * sizeof(float);

/// @brief GPU 샘플 값과 CPU 기대 값의 허용 오차이다.
inline constexpr float kVolumeSampleTolerance = 1.0e-4f;

/**
 * @brief 볼륨 업로드 한 슬라이스의 결과이다 (6-C2).
 *
 * AssetLoader가 프레임 예산만큼 바이트를 넘기면 consumedBytes를 예산에서 빼고,
 * completed가 참이면 새 데이터가 활성 볼륨이 됐다는 뜻이다. ok가 거짓이면
 * 업로드를 중단하고 취소해야 한다.
 */
struct VolumeUploadResult {
    /// @brief 이번 호출이 성공했는지 여부이다.
    bool ok{false};

    /// @brief 전체 업로드가 끝나 활성 볼륨이 교체됐는지 여부이다.
    bool completed{false};

    /// @brief 실제로 받아들인 바이트 수이다.
    std::uint64_t consumedBytes{0};

    /// @brief 이번 호출이 commitUpload()까지 수행한 경우 그 wall 시간(ns)이다 (6-C4).
    ///        GPU 복사·검증·대기 구간을 포함한다.
    std::uint64_t commitNs{0};
};

static_assert(kVolumeSampleWorkgroupSize >= kVolumeSampleProbeCount, "volume sample workgroup must cover every probe.");
static_assert(kVolumeTextureTexelBytes == 16u, "RGBA32F texel must be 16 bytes.");

/**
 * @brief 볼륨 텍셀 하나의 CPU 값이다.
 *
 * R 채널은 밀도, GBA 채널은 색(RGB)을 담는다. 6-B3의 전송 함수(tf)와 컬러맵은
 * 이 채널을 입력으로 밀도->색·투명도를 계산한다.
 */
struct VolumeTexel {
    /// @brief 밀도이다. 0 이상 1 이하이다.
    float density = 0.0f;

    /// @brief 색 RGB 성분이다. 각 성분은 0 이상 1 이하이다.
    std::array<float, 3> color{};
};

/// @brief 텍셀을 GPU가 읽는 RGBA32F 채널 순서로 담는다. R=밀도, GBA=색이다.
[[nodiscard]]
constexpr std::array<float, 4> packVolumeTexel(const VolumeTexel& texel) noexcept {
    return std::array<float, 4>{texel.density, texel.color[0], texel.color[1], texel.color[2]};
}

/// @brief 복셀 좌표와 해상도만으로 결정적 초기 밀도·색을 계산한다 (6-B4: size 인자).
[[nodiscard]]
VolumeTexel initialVolumeTexel(std::uint32_t x, std::uint32_t y, std::uint32_t z,
                               std::uint32_t size = kDefaultVolumeTextureSize) noexcept;

/**
 * @brief 초기 정적 볼륨 데이터를 x->y->z 순서로 만든다.
 *
 * 배치는 3D 복사가 빈틈없다고 보는 순서와 같다: x가 가장 빠르고, 그 다음 y,
 * 마지막이 z 슬라이스였다. 크기는 volumeTextureBytesFor(size)와 같다.
 *
 * @param[in] size 한 변 복셀 수. 기본값은 32이다 (6-B4 해상도 스윕).
 */
[[nodiscard]]
std::vector<float> makeInitialVolumeData(std::uint32_t size = kDefaultVolumeTextureSize);

/**
 * @brief 샘플링 검증 프로브가 기대하는 텍셀 좌표이다.
 *
 * 프로브 0·1·2는 텍셀 중심을 샘플해 그 텍셀 값이 그대로 나와야 한다.
 * 프로브 3은 범위 밖 (u=-0.5, v=1.5, w=중앙)을 샘플해 ClampToEdge 래핑이
 * (x=0, y=height-1, z=depth/2) 텍셀에 고정되는지 확인한다. volume_sample.comp의
 * 프로브 분기와 같은 좌표여야 한다.
 */
struct VolumeProbeTexel {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
};

/**
 * @brief 프로브 번호에 따른 기대 텍셀 좌표이다 (6-B4: 해상도 인자).
 *
 * volume_sample.comp의 probeCoordinate()와 같은 공식이다. size는 정육면체 한 변이다.
 */
[[nodiscard]]
constexpr VolumeProbeTexel volumeProbeTexel(std::uint32_t probe,
                                            std::uint32_t size = kDefaultVolumeTextureSize) noexcept {
    switch (probe) {
        case 0u:
            return VolumeProbeTexel{.x = 0u, .y = 0u, .z = 0u};
        case 1u:
            return VolumeProbeTexel{.x = size - 1u, .y = size - 1u, .z = size - 1u};
        case 2u:
            return VolumeProbeTexel{.x = size / 2u, .y = size / 2u, .z = size / 2u};
        default:
            return VolumeProbeTexel{.x = 0u, .y = size - 1u, .z = size / 2u};
    }
}

/**
 * @brief 3D 볼륨 텍스처의 sampler 설정이다.
 *
 * 필터는 Linear(텍셀 중심에서는 정확히 그 텍셀 값), 밉 선택은 Nearest(밉 1단계),
 * U·V·W 래핑은 모두 ClampToEdge이다. 깊이 비교는 쓰지 않는다.
 */
[[nodiscard]]
constexpr rhi::SamplerDesc volumeSamplerDesc() noexcept {
    return rhi::SamplerDesc{
        .magFilter = rhi::Filter::Linear,
        .minFilter = rhi::Filter::Linear,
        .mipmapMode = rhi::MipmapMode::Nearest,
        .addressU = rhi::AddressMode::ClampToEdge,
        .addressV = rhi::AddressMode::ClampToEdge,
        .addressW = rhi::AddressMode::ClampToEdge,
    };
}

/**
 * @brief 정적 3D 볼륨 텍스처의 이미지·뷰·샘플러와 샘플링 검증을 소유한다.
 *
 * 생성 때 CPU 초기 데이터를 스테이징 buffer에서 3D 이미지로 복사하고
 * ShaderReadOnlyOptimal로 전이한 뒤, 검증 compute 셰이더로 네 지점을 샘플해
 * CPU 기대 값과 비교한다. 결과는 로그로 남고 validationMismatches()로 읽는다.
 * 검증용 shader·pipeline·descriptor·buffer는 생성 안에서만 쓰고 정리하며,
 * 남는 것은 3D image·view·sampler이다.
 *
 * 6-A의 2D 64x64 밀도 이미지 16슬롯과 별개인 정적 볼륨 하나의 계약이다.
 * 6-B2의 레이 마칭 패스가 이 view와 sampler를 소비한다.
 *
 * @note 수명을 가진 객체다. device·작업 queue보다 먼저 파괴해야 한다.
 */
class VolumeTexture final {
public:
    /**
     * @param[in] size 한 변 복셀 수이다 (6-B4). [kMinVolumeTextureSize, kMaxVolumeTextureSize]로 자른다.
     *                 기본값은 32이다.
     */
    VolumeTexture(const rhi::Device& device, std::span<const std::uint32_t> samplerShader,
                  std::uint32_t size = kDefaultVolumeTextureSize);
    ~VolumeTexture();

    VolumeTexture(const VolumeTexture&) = delete;
    VolumeTexture& operator=(const VolumeTexture&) = delete;
    VolumeTexture(VolumeTexture&&) = delete;
    VolumeTexture& operator=(VolumeTexture&&) = delete;

    /// @brief 볼륨 텍스처가 만들어졌고 사용 가능한지 반환한다.
    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 볼륨 텍스처 형식이다. RGBA32F이며 R=밀도, GBA=색이다.
    [[nodiscard]]
    static constexpr rhi::Format format() noexcept {
        return rhi::Format::R32G32B32A32Sfloat;
    }

    /// @brief 한 변이 size인 볼륨 텍스처가 차지하는 GPU 바이트이다 (6-B4).
    [[nodiscard]]
    static constexpr std::uint64_t memoryBytesFor(std::uint32_t size = kDefaultVolumeTextureSize) noexcept {
        return volumeTextureBytesFor(size);
    }

    /// @brief 클램프된 실제 볼륨 해상도(한 변 복셀 수)이다 (6-B4).
    [[nodiscard]]
    std::uint32_t size() const noexcept {
        return size_;
    }

    /// @brief 실제로 잡아 둔 GPU 바이트이다. 비활성이면 0이다.
    [[nodiscard]]
    std::uint64_t gpuBytes() const noexcept {
        return enabled_ ? volumeTextureBytesFor(size_) : 0u;
    }

    /// @brief 볼륨 3D 이미지이다. RenderGraph 배리어의 resolveImage에 쓴다.
    [[nodiscard]]
    rhi::Image image() const noexcept {
        return allocation_.image;
    }

    /// @brief 볼륨 3D 이미지 뷰이다. 6-B2 레이 마칭 패스가 샘플링에 쓴다.
    [[nodiscard]]
    rhi::ImageView view() const noexcept {
        return view_;
    }

    /// @brief 볼륨 텍스처 sampler이다. volumeSamplerDesc() 설정을 따른다.
    [[nodiscard]]
    rhi::Sampler sampler() const noexcept {
        return sampler_;
    }

    /// @brief 검증 프로브 중 기대 값과 일치한 수이다.
    [[nodiscard]]
    std::uint32_t validationMatches() const noexcept {
        return validationMatches_;
    }

    /// @brief 검증 프로브 중 기대 값과 어긋난 수이다. 0이면 검증 통과다.
    [[nodiscard]]
    std::uint32_t validationMismatches() const noexcept {
        return validationMismatches_;
    }

    /// @brief 검증 프로브에서 관측한 최대 절대 오차이다.
    [[nodiscard]]
    float validationMaxDelta() const noexcept {
        return validationMaxDelta_;
    }

    // --- 6-C2: 예산 기반 런타임 업로드·원자적 교체 ---

    /**
     * @brief 새 볼륨 데이터를 받을 스테이징 buffer를 준비한다.
     *
     * 기존 활성 이미지는 그대로 유지한다. 전체 크기는 현재 볼륨
     * `volumeTextureBytesFor(size())`와 정확히 같아야 한다. 진행 중 업로드가
     * 있거나 텍스처가 비활성이면 false이다.
     */
    [[nodiscard]]
    bool beginUpload(std::uint64_t totalBytes);

    /**
     * @brief 스테이징 buffer에 데이터 조각을 덧붙인다.
     *
     * 나머지 용량을 넘으면 아무것도 쓰지 않고 false이다.
     */
    [[nodiscard]]
    bool appendUpload(std::span<const std::byte> bytes);

    /// @brief 업로드가 진행 중인지 반환한다.
    [[nodiscard]]
    bool uploadActive() const noexcept {
        return uploadActive_;
    }

    /// @brief 전체 바이트가 스테이징에 모였는지 반환한다.
    [[nodiscard]]
    bool uploadComplete() const noexcept {
        return uploadActive_ && (uploadWrittenBytes_ == uploadTotalBytes_);
    }

    /**
     * @brief 스테이징 데이터를 새 3D 이미지로 복사·검증한 뒤 활성 볼륨을 교체한다.
     *
     * 새 이미지를 먼저 TransferDst→ShaderReadOnly로 전이하고 샘플링 검증을
     * 수행한다. 검증 불일치나 준비 오류면 새 자원만 정리하고 기존 활성 볼륨을
     * 유지한 채 false를 돌려준다. 성공하면 이전 이미지·뷰를 device.waitIdle()
     * 뒤에 해제한다 — 호출자가 돌아온 뒤 새 view로 descriptor를 다시 묶어야 한다.
     */
    [[nodiscard]]
    bool commitUpload();

    /// @brief 진행 중인 업로드(스테이징·미완성 이미지)를 버린다. 활성 볼륨은 유지한다.
    void cancelUpload() noexcept;

    /// @brief 이미지·뷰·샘플러를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    using ProbeExpectation = std::array<std::array<float, kVolumeTextureChannels>, kVolumeSampleProbeCount>;

    void uploadInitialData();
    void createSampleResources();
    void destroySampleResources() noexcept;
    void validateSamples(rhi::ImageView targetView, const ProbeExpectation& expected);
    void submitOnce(const std::function<void(rhi::CommandEncoder&)>& record);
    void destroyPendingImage() noexcept;
    void destroyStaging() noexcept;

    const rhi::Device& device_;
    std::uint32_t size_{kDefaultVolumeTextureSize};
    bool enabled_{false};
    bool destroyed_{false};
    rhi::ImageAllocation allocation_{};
    rhi::ImageView view_{};
    rhi::Sampler sampler_{};
    std::uint32_t validationMatches_{0};
    std::uint32_t validationMismatches_{0};
    float validationMaxDelta_{0.0f};

    /// @brief 런타임 업로드 검증에 재사용할 샘플링 검증 셰이더이다.
    std::vector<std::uint32_t> samplerShader_{};

    /// @brief 업로드 스테이징 buffer와 매핑 주소이다.
    rhi::BufferAllocation uploadStaging_{};
    void* uploadMapped_{nullptr};
    std::uint64_t uploadTotalBytes_{0};
    std::uint64_t uploadWrittenBytes_{0};
    bool uploadActive_{false};

    /// @brief 교체 대기 중인 새 이미지와 뷰이다.
    rhi::ImageAllocation pendingAllocation_{};
    rhi::ImageView pendingView_{};

    /// @brief 런타임 업로드 검증에 재사용하는 compute 파이프라인·descriptor·출력 buffer이다 (6-C4).
    rhi::ComputePipeline samplePipeline_{};
    rhi::DescriptorSetLayout sampleSetLayout_{};
    rhi::DescriptorPool samplePool_{};
    rhi::DescriptorSet sampleSet_{};
    rhi::BufferAllocation sampleOutput_{};
    void* sampleOutputMapped_{nullptr};
};

} // namespace nxt::renderer
