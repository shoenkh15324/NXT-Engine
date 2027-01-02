#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/passes/volumetric/transfer_function_model.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief GPU 전송 함수 LUT 가로 항목 수이다 (6-C3). 밀도 [0,1]을 이만큼 단계로 양자화한다.
inline constexpr std::uint32_t kVolumeTransferLutWidth = kTransferFunctionDefaultLutWidth;

/// @brief LUT 텍셀의 채널 수이다. RGB=색, A=투명도 순서이다.
inline constexpr std::uint32_t kVolumeTransferChannels = kTransferFunctionChannels;

/// @brief LUT 텍셀 하나의 바이트 수이다 (RGBA32F).
inline constexpr std::uint32_t kVolumeTransferTexelBytes = kTransferFunctionTexelBytes;

/// @brief GPU 활성 LUT 한 행이 차지하는 바이트이다 (256 × 16 = 4,096).
inline constexpr std::uint64_t kVolumeTransferLutBytes =
    static_cast<std::uint64_t>(kVolumeTransferLutWidth) * kVolumeTransferTexelBytes;

/// @brief GPU 활성 LUT 한 행의 float 수이다 (256 × 4 = 1,024).
inline constexpr std::size_t kVolumeTransferLutFloatCount =
    static_cast<std::size_t>(kVolumeTransferLutBytes) / sizeof(float);

/// @brief 모든 프리셋 행을 쌓은 CPU 프리뷰 아틀라스의 float 수이다.
inline constexpr std::size_t kVolumeTransferPresetAtlasFloatCount =
    static_cast<std::size_t>(kVolumeTransferLutWidth) * kTransferFunctionPresetCount * kTransferFunctionChannels;

static_assert(kVolumeTransferTexelBytes == 16u, "RGBA32F texel must be 16 bytes.");
static_assert(kTransferFunctionPresetCount == 7u, "프리셋 수가 모델 계약과 어긋나면 CLI·LUT 매핑이 어긋난다.");

/// @brief 전송 함수 GPU LUT 업로드 한 슬라이스의 결과이다 (6-C3).
struct TransferFunctionUploadResult {
    /// @brief 이번 호출이 성공했는지 여부이다.
    bool ok{false};

    /// @brief 전체 LUT 업로드가 끝나 활성 LUT가 교체됐는지 여부이다.
    bool completed{false};

    /// @brief 실제로 받아들인 바이트 수이다.
    std::uint64_t consumedBytes{0};
};

/// @brief 프리셋을 LUT 행/배열 번호로 바꾼다. 모델 프리셋 순서와 같다.
[[nodiscard]]
constexpr std::uint32_t volumeTransferPresetIndex(VolumeTransferPreset preset) noexcept {
    return transferFunctionPresetIndex(preset);
}

/**
 * @brief 전송 함수 LUT 한 항목 (R,G,B=색, A=투명도)을 계산한다.
 *
 * t는 index / (kVolumeTransferLutWidth - 1)로 정규화한 밀도이다. 프리셋 모델의
 * 컬러맵·제어점으로 결정적으로 계산하므로 GPU 없이 계약 테스트로 검증한다.
 */
[[nodiscard]]
std::array<float, 4> transferTexel(VolumeTransferPreset preset, std::uint32_t index) noexcept;

/**
 * @brief 모든 프리셋 행을 쌓은 CPU 프리뷰 아틀라스 데이터를 만든다.
 *
 * 행 순서는 TransferFunctionPreset 열거 순서이고 행 안은 밀도 오름차순이다.
 * GPU는 활성 모델 한 행만 유지하지만 테스트·프리셋 비교용으로 전체를 만든다.
 */
[[nodiscard]]
std::vector<float> makeVolumeTransferLutData();

/**
 * @brief 활성 볼륨 전송 함수 LUT 이미지·뷰·샘플러와 예산 기반 업로드를 소유한다 (6-B3, 6-C3).
 *
 * 256×1 RGBA32F LUT 이미지 하나를 유지한다. 생성 시 기본 blue-red 프리셋 LUT를
 * 올리고, 런타임 모델 변경은 프레임 예산만큼 스테이징 buffer에 LUT 바이트를
 * 나눠 받은 뒤 commitUpload()에서 GPU가 유휴일 때 활성 이미지를 원자적으로
 * 덮어쓴다. 이전 LUT는 commit 전까지 유지된다.
 *
 * @note 수명을 가진 객체다. device보다 먼저 파괴해야 한다.
 */
class VolumeTransferFunction final {
public:
    explicit VolumeTransferFunction(const rhi::Device& device);
    ~VolumeTransferFunction();

    VolumeTransferFunction(const VolumeTransferFunction&) = delete;
    VolumeTransferFunction& operator=(const VolumeTransferFunction&) = delete;
    VolumeTransferFunction(VolumeTransferFunction&&) = delete;
    VolumeTransferFunction& operator=(VolumeTransferFunction&&) = delete;

    /// @brief LUT 이미지 형식이다. RGBA32F이며 RGB=색, A=투명도이다.
    [[nodiscard]]
    static constexpr rhi::Format format() noexcept {
        return rhi::Format::R32G32B32A32Sfloat;
    }

    /// @brief 활성 전송 함수 LUT가 차지하는 GPU 바이트이다.
    [[nodiscard]]
    static constexpr std::uint64_t memoryBytesFor() noexcept {
        return kVolumeTransferLutBytes;
    }

    /// @brief 실제로 잡아 둔 GPU 바이트이다.
    [[nodiscard]]
    std::uint64_t gpuBytes() const noexcept {
        return memoryBytesFor();
    }

    /// @brief LUT 이미지 뷰이다. 레이 마칭 패스가 샘플링에 쓴다.
    [[nodiscard]]
    rhi::ImageView view() const noexcept {
        return view_;
    }

    /// @brief LUT 샘플러이다. Linear·ClampToEdge로 밀도 축을 보간한다.
    [[nodiscard]]
    rhi::Sampler sampler() const noexcept {
        return sampler_;
    }

    // --- 6-C3: 예산 기반 LUT 업로드 ---

    /// @brief 새 LUT를 받을 스테이징 buffer를 준비한다. totalBytes는 memoryBytesFor()와 같아야 한다.
    [[nodiscard]]
    bool beginUpload(std::uint64_t totalBytes);

    /// @brief 스테이징 buffer에 LUT 바이트 조각을 덧붙인다.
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
     * @brief 스테이징 LUT를 GPU 이미지에 원자적으로 덮어쓴다.
     *
     * 이전 LUT를 사용하는 제출이 끝나도록 device.waitIdle() 뒤 이미지를
     * TransferDst→ShaderReadOnly로 전이하고 복사한다. 성공하면 true이다.
     */
    [[nodiscard]]
    bool commitUpload();

    /// @brief 진행 중인 LUT 업로드를 취소하고 스테이징 buffer를 해제한다.
    void cancelUpload() noexcept;

    /// @brief 이미지·뷰·샘플러를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    void uploadInitialData();
    void destroyStaging() noexcept;

    const rhi::Device& device_;
    bool destroyed_{false};
    rhi::ImageAllocation allocation_{};
    rhi::ImageView view_{};
    rhi::Sampler sampler_{};

    rhi::BufferAllocation uploadStaging_{};
    void* uploadMapped_{nullptr};
    std::uint64_t uploadTotalBytes_{0};
    std::uint64_t uploadWrittenBytes_{0};
    bool uploadActive_{false};
};

} // namespace nxt::renderer
