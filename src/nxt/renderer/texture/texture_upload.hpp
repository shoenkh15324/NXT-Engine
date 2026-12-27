#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <optional>
#include <span>

namespace nxt::renderer {

class AsyncUploadQueue;
class BindlessMaterialSet;

namespace rhi = ::nxt::graphics::rhi;

/// @brief 2-B가 GPU로 올리는 이미지의 픽셀당 바이트 수이다. RGBA8이다.
inline constexpr std::uint64_t kTextureBytesPerPixel = 4;

/// @brief base color 텍스처의 지정 형식이다. sRGB 해석은 sampler가 맡는다.
inline constexpr rhi::Format kBaseColorTextureFormat = rhi::Format::R8G8B8A8Srgb;

/// @brief 일반 수치 데이터의 지정 형식이다.
inline constexpr rhi::Format kLinearTextureFormat = rhi::Format::R8G8B8A8Unorm;

/**
 * @brief GPU로 올릴 CPU 이미지의 밉 0이다.
 *
 * assets::CpuImage에 의존하지 않도록 픽셀 뷰만 받는다. 호출자가
 * TexturePixelFormat을 rhi::Format으로 매핑해 넘긴다.
 *
 * @note pixels는 width * height * 4 바이트여야 한다. 행 우선이고 첫 행이 위쪽이다.
 */
struct TextureUploadData {
    /// @brief 밉 0의 RGBA8 픽셀 바이트이다.
    std::span<const std::byte> pixels;

    /// @brief 이미지의 가로 크기이다. 0이면 안 된다.
    std::uint32_t width = 0;

    /// @brief 이미지의 세로 크기이다. 0이면 안 된다.
    std::uint32_t height = 0;

    /// @brief 픽셀 형식이다. R8G8B8A8Unorm 또는 R8G8B8A8Srgb만 지원한다.
    rhi::Format format = kBaseColorTextureFormat;
};

/**
 * @brief 주어진 크기에서 만들 수 있는 밉 단계 수를 반환한다.
 *
 * 가장 큰 변이 1이 될 때까지 절반으로 줄인 수에 0단계를 더한다.
 * 예로 2048x2048은 12단계, 4x2는 3단계다.
 */
[[nodiscard]]
constexpr std::uint32_t mipLevelCount(std::uint32_t width, std::uint32_t height) noexcept {
    std::uint32_t extent = (width > height) ? width : height;
    std::uint32_t levels = 1;
    while (extent > 1) {
        extent >>= 1;
        ++levels;
    }
    return levels;
}

/**
 * @brief 기준 크기에서 level번째 밉의 한 번 크기를 반환한다.
 *
 * 각 단계에서 절반으로 줄이고 최소 1을 유지한다.
 */
[[nodiscard]]
constexpr std::uint32_t mipExtent(std::uint32_t baseExtent, std::uint32_t level) noexcept {
    const std::uint32_t shifted = (level >= 32) ? 0 : (baseExtent >> level);
    return (shifted > 0) ? shifted : 1;
}

/// @brief 업로드 계획을 세울 때 발견한 오류이다.
enum class TextureUploadError : std::uint8_t {
    /// @brief 성공이다.
    None = 0,
    /// @brief 픽셀이 하나도 없다.
    EmptyPixels,
    /// @brief 가로 또는 세로가 0이다.
    InvalidExtent,
    /// @brief 2-B가 지원하지 않는 형식이다.
    UnsupportedFormat,
    /// @brief 픽셀 바이트 수가 width * height * 4와 다르다.
    PixelSizeMismatch,
    /// @brief 크기 계산이 64비트를 넘는다.
    SizeOverflow,
    /// @brief 한 번에 올릴 수 있는 바이트 상한을 넘는다.
    ByteLimitExceeded,
};

/// @brief 계산된 밉 체인과 staging 크기이다.
struct TextureUploadPlan {
    /// @brief 오류 코드이다.
    TextureUploadError error = TextureUploadError::None;

    /// @brief 이미지 가로 크기이다.
    std::uint32_t width = 0;

    /// @brief 이미지 세로 크기이다.
    std::uint32_t height = 0;

    /// @brief 만들 밉 단계 수이다.
    std::uint32_t mipLevels = 0;

    /// @brief 밉 0의 바이트 수이다. staging 크기와 같다.
    std::uint64_t mip0Bytes = 0;

    /// @brief 전체 밉 체인이 차지하는 논리 바이트 수이다. 소유량 로그에 쓴다.
    std::uint64_t gpuBytes = 0;

    /// @brief host-visible staging 버퍼의 바이트 수이다.
    std::uint64_t stagingBytes = 0;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == TextureUploadError::None;
    }
};

/**
 * @brief 업로드 크기와 밉 단계 수를 계산하고 예산을 검사한다.
 *
 * GPU를 건드리지 않으므로 단위 테스트에서 그대로 검증할 수 있다.
 *
 * @param[in] data      올릴 데이터.
 * @param[in] byteLimit staging에 쓸 수 있는 최대 바이트.
 * @return 계산 결과. 실패하면 error가 None이 아니다.
 */
[[nodiscard]]
TextureUploadPlan planTextureUpload(const TextureUploadData& data, std::uint64_t byteLimit);

/// @brief 2-B2 텍스처 업로드 예산이다.
struct TextureUploadLimits {
    /// @brief 한 번의 업로드에서 staging -> GPU로 복사하는 최대 바이트이다.
    std::uint64_t bytesPerUpload = 16ull * 1024ull * 1024ull;
};

/**
 * @brief device-local image, image view와 그 descriptor set을 가진 GPU 텍스처이다.
 *
 * 업로드가 끝난 뒤 view는 모든 밉을 포함하고, image layout은
 * ShaderReadOnlyOptimal이다. bindlessIndex는 set 1의 base color 텍스처 배열에서
 * 이 view가 차지하는 슬롯이며, 업로드 시점에 기록된다.
 *
 * @note 복사하면 핸들이 중복 소유된다. 복사를 금지하고 이동만 허용한다.
 * @note 소멸자가 자원을 해제하지 않는다. GPU 사용이 끝난 뒤 destroy()를
 *       명시적으로 부른다.
 */
struct GpuTexture {
    GpuTexture() = default;
    ~GpuTexture() = default;

    GpuTexture(const GpuTexture&) = delete;
    GpuTexture& operator=(const GpuTexture&) = delete;
    GpuTexture(GpuTexture&&) = default;
    GpuTexture& operator=(GpuTexture&&) = default;

    [[nodiscard]]
    bool valid() const noexcept {
        return image.image.valid() && view.valid() &&
               ((bindlessIndex != kInvalidBindlessIndex) || descriptorSet.valid());
    }

    /**
     * @brief image view와 image를 해제한다. 인덱스는 호출자/레지스트리가 반환한다.
     *
     * bindless를 끈 경로에서는 descriptorSet도 함께 해제한다. pool이 무효면
     * descriptorSet은 bindless 경로에서 쓰지 않으므로 그대로 비운다.
     */
    void destroy(const rhi::Device& device, const rhi::DescriptorPool& pool = {}) noexcept;

    rhi::ImageAllocation image;
    rhi::ImageView view;

    /// @brief bindless base color 텍스처 배열에서 이 텍스처가 차지하는 슬롯이다.
    std::uint32_t bindlessIndex{kInvalidBindlessIndex};

    /// @brief bindless를 끈 per-texture 경로에서 이 텍스처가 쓰는 descriptor set이다 (5-A4).
    rhi::DescriptorSet descriptorSet{};

    rhi::Format format = rhi::Format::Undefined;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mipLevels = 0;

    /// @brief 전체 밉 체인이 차지하는 논리 바이트 수이다. 소유량 로그·검증에 쓴다.
    std::uint64_t gpuBytes = 0;
};

/**
 * @brief staging → device-local image 복사와 GPU mipmap 생성을 수행한다.
 *
 * 2-B2는 한 번에 하나를 동기로 올린다. staging은 fence가 신호된 뒤에만 해제한다.
 * 비동기 예산·분할 처리는 2-B4의 측정 결과를 본 뒤 확장한다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 * @note GpuTexture를 교체할 때는 이전 텍스처를 쓰는 제출이 끝난 뒤에 destroy()한다.
 */
class TextureUploader {
public:
    /**
     * @param[in] device      이미지를 만들 디바이스. 이 객체보다 오래 산다.
     * @param[in] materials   base color 텍스처 배열과 sampler를 소유하는 세트.
     * @param[in] limits      업로드 예산.
     * @param[in] uploadQueue 비동기 업로드 큐이다. null이면 동기 경로를 쓴다 (5-C2).
     */
    TextureUploader(const rhi::Device& device, BindlessMaterialSet& materials, TextureUploadLimits limits = {},
                    AsyncUploadQueue* uploadQueue = nullptr);

    /**
     * @brief bindless를 끈 per-texture descriptor set 업로더를 만든다 (5-A4).
     *
     * @param[in] device      이미지를 만들 디바이스. 이 객체보다 오래 산다.
     * @param[in] setLayout   텍스처 하나짜리 descriptor set layout.
     * @param[in] pool        set을 발급·반환할 pool.
     * @param[in] sampler     모든 텍스처가 공유하는 sampler.
     * @param[in] limits      업로드 예산.
     * @param[in] uploadQueue 비동기 업로드 큐이다. null이면 동기 경로를 쓴다 (5-C2).
     */
    TextureUploader(const rhi::Device& device, const rhi::DescriptorSetLayout& setLayout,
                    const rhi::DescriptorPool& pool, const rhi::Sampler& sampler, TextureUploadLimits limits = {},
                    AsyncUploadQueue* uploadQueue = nullptr);

    ~TextureUploader();

    TextureUploader(const TextureUploader&) = delete;
    TextureUploader& operator=(const TextureUploader&) = delete;

    /**
     * @brief 밉 0을 올리고 GPU blit으로 나머지 밉을 만든 뒤 fence를 기다린다.
     *
     * fence가 신호된 뒤 view를 만들고, bindless 텍스처 배열의 슬롯 하나에
     * 기록한다. 반환된 텍스처는 즉시 샘플링할 수 있다.
     *
     * @return 성공하면 GPU 텍스처. 예산·형식·blit 지원이 맞지 않으면 nullopt.
     */
    [[nodiscard]]
    std::optional<GpuTexture> upload(const TextureUploadData& data);

    /**
     * @brief per-texture 경로에서 descriptor set을 기록한 누적 횟수이다 (5-A4).
     *
     * bindless 경로에서는 세트가 업로더가 아니라 BindlessMaterialSet이 관리하므로
     * 0으로 남는다.
     */
    [[nodiscard]]
    std::size_t descriptorUpdates() const noexcept {
        return descriptorUpdates_;
    }

private:
    /**
     * @brief 이미 올라간 밉 0에서 나머지 밉을 blit으로 만들고 전체를 셰이더 읽기 layout으로 전이한다.
     *
     * @param[in] encoder    기록 중인 encoder. render pass 밖에서만 부른다.
     * @param[in] image      밉 0이 TransferSrcOptimal로 준비된 이미지.
     * @param[in] plan       밉 단계 수와 크기를 담은 계획.
     * @param[in] asyncQueue true면 최종 전이를 Transfer 단계로 마무리한다 (5-C2).
     */
    void recordMipChain(rhi::CommandEncoder& encoder, const rhi::Image& image, const TextureUploadPlan& plan,
                        bool asyncQueue = false);

    const rhi::Device& device_;
    BindlessMaterialSet* materials_{nullptr};
    rhi::DescriptorSetLayout setLayout_{};
    rhi::DescriptorPool pool_{};
    rhi::Sampler sampler_{};
    TextureUploadLimits limits_;
    AsyncUploadQueue* uploadQueue_{nullptr};
    std::size_t descriptorUpdates_{0};
};

} // namespace nxt::renderer
