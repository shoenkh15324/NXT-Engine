#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 전송 함수 LUT 가로 항목 수이다 (6-B3). 밀도 [0,1]을 이만큼 단계로 양자화한다.
inline constexpr std::uint32_t kVolumeTransferLutWidth = 256u;

/// @brief LUT 텍셀의 채널 수이다. RGB=색, A=불투명도 순서이다 (6-B3).
inline constexpr std::uint32_t kVolumeTransferChannels = 4u;

/// @brief LUT 텍셀 하나의 바이트 수이다 (RGBA32F).
inline constexpr std::uint32_t kVolumeTransferTexelBytes =
    kVolumeTransferChannels * static_cast<std::uint32_t>(sizeof(float));

/// @brief 전송 함수 LUT 아틀라스 전체(모든 프리셋 행)의 GPU 바이트이다.
inline constexpr std::uint64_t kVolumeTransferLutBytes =
    static_cast<std::uint64_t>(kVolumeTransferLutWidth) * kVolumeTransferPresetCount * kVolumeTransferTexelBytes;

/// @brief LUT 아틀라스 전체의 float 수이다 (행 우선, 행 안은 밀도 오름차순).
inline constexpr std::size_t kVolumeTransferLutFloatCount =
    static_cast<std::size_t>(kVolumeTransferLutBytes) / sizeof(float);

static_assert(kVolumeTransferTexelBytes == 16u, "RGBA32F texel must be 16 bytes.");
static_assert(kVolumeTransferPresetCount == 4u, "프리셋 수가 열거와 어긋나면 LUT 행과 셰이더 색인이 어긋난다.");

/// @brief 프리셋을 LUT 행 번호로 바꾼다. 행 순서가 곧 열거 순서다.
[[nodiscard]]
constexpr std::uint32_t volumeTransferPresetIndex(VolumeTransferPreset preset) noexcept {
    return static_cast<std::uint32_t>(preset);
}

/**
 * @brief 전송 함수 LUT 한 항목 (R,G,B=색, A=불투명도)을 계산한다.
 *
 * t는 index / (kVolumeTransferLutWidth - 1)로 정규화한 밀도이다. 순수 계산이라
 * GPU 없이 계약 테스트로 끝점·단조성을 검증한다.
 *
 * @param[in] preset 프리셋.
 * @param[in] index  LUT 가로 색인. 0 이상 kVolumeTransferLutWidth 미만이다.
 * @return (색 r,g,b, 알파). 모두 [0,1]이다.
 */
[[nodiscard]]
std::array<float, 4> transferTexel(VolumeTransferPreset preset, std::uint32_t index) noexcept;

/**
 * @brief 모든 프리셋 행을 쌓은 LUT 아틀라스 데이터를 만든다.
 *
 * 행 순서는 VolumeTransferPreset 열거 순서(volumeTransferPresetIndex)이고
 * 행 안은 밀도 오름차순이다. 이미지 복사는 x가 가장 빠른 순서로 읽는다.
 */
[[nodiscard]]
std::vector<float> makeVolumeTransferLutData();

/**
 * @brief 볼륨 전송 함수 LUT 아틀라스의 이미지·뷰·샘플러를 소유한다 (6-B3).
 *
 * 6-B2의 상수 배율 매핑을 1D LUT 조회로 바꾼다. 모든 프리셋 행을 생성 때
 * 한 번 스테이징 복사로 올리고 ShaderReadOnlyOptimal로 전이해 둔다. 실행 중
 * 프리셋 전환은 재업로드·descriptor 갱신 없이 셰이더가 push constant로 행을
 * 골라 즉시 반영된다 — "tf를 실시간으로 변경할 수 있게 한다"의 구현이다.
 *
 * 정적 자원이라 그래프에 가져오지 않는다(화이트 텍스처·fallback 깊이 이미지와
 * 같은 관례). 외부 입력이 없어 실패 경로가 없고, 생성이 실패하면 assert로
 * 멈춘다(rhi 관례) — 조용한 비활성 경로를 두지 않는다.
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

    /// @brief LUT 아틀라스 형식이다. RGBA32F이며 RGB=색, A=불투명도이다.
    [[nodiscard]]
    static constexpr rhi::Format format() noexcept {
        return rhi::Format::R32G32B32A32Sfloat;
    }

    /// @brief 활성 전송 함수 아틀라스가 차지하는 GPU 바이트이다.
    [[nodiscard]]
    static constexpr std::uint64_t memoryBytesFor() noexcept {
        return kVolumeTransferLutBytes;
    }

    /// @brief 실제로 잡아 둔 GPU 바이트이다. 생성 후 항상 memoryBytesFor()와 같다.
    [[nodiscard]]
    std::uint64_t gpuBytes() const noexcept {
        return memoryBytesFor();
    }

    /// @brief LUT 아틀라스 뷰이다. 레이 마칭 패스가 샘플링에 쓴다.
    [[nodiscard]]
    rhi::ImageView view() const noexcept {
        return view_;
    }

    /// @brief LUT 샘플러이다. Linear·ClampToEdge로 밀도 축을 보간한다.
    [[nodiscard]]
    rhi::Sampler sampler() const noexcept {
        return sampler_;
    }

    /// @brief 이미지·뷰·샘플러를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    void uploadLutData();

    const rhi::Device& device_;
    bool destroyed_{false};
    rhi::ImageAllocation allocation_{};
    rhi::ImageView view_{};
    rhi::Sampler sampler_{};
};

} // namespace nxt::renderer
