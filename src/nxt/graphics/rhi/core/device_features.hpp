#pragma once

#include <cstdint>
#include <string>

namespace nxt::graphics::rhi {

/// @brief queue family 인덱스가 없음을 나타내는 값이다.
inline constexpr std::uint32_t kInvalidQueueFamily = 0xFFFFFFFFu;

/**
 * @brief 디바이스 생성 시 조회한 선택 기능과 한계이다.
 *
 * Device가 생성될 때 한 번 조회해 캐시하고, Device가 사는 동안 변경되지
 * 않는다. 로그·벤치마크 리포트·--feature-report가 같은 값을 쓰기 위한
 * 단일 출처이다.
 *
 * 지원 여부 판정과 미지원 폴백 경로:
 * - bindless: descriptorIndexing, 폴백 per-object-descriptor
 * - indirect: drawIndirect, 폴백 per-object-draw
 * - timestamp: timestamp, 폴백 cpu-timer
 * - asyncCompute: dedicatedComputeQueueFamily, 폴백 graphics-queue
 * - transferQueue: dedicatedTransferQueueFamily, 폴백 graphics-queue
 *
 * @note Thread safety: 값으로 복사해 쓰며, 읽기만 하면 thread-safe하다.
 */
struct DeviceFeatures {
    /// @brief 드라이버가 보고한 물리 디바이스 이름이다.
    std::string deviceName{};

    /// @brief 물리 디바이스가 보고한 Vulkan packed API 버전이다.
    std::uint32_t apiVersion{0};

    /// @brief VK_EXT_descriptor_indexing / Vulkan 1.2 descriptorIndexing이다.
    bool descriptorIndexing{false};

    /// @brief 간접 드로우 지원 여부이다. Vulkan 1.0 core 필수 기능이라 항상 true이다.
    bool drawIndirect{false};

    /// @brief drawIndirectCount/drawIndexedIndirectCount를 사용할 수 있는지 (5-C4).
    bool drawIndirectCount{false};

    /// @brief shader의 gl_DrawID/gl_BaseInstance를 사용할 수 있는지 (5-C5).
    bool shaderDrawParameters{false};

    /// @brief 선택한 그래픽스 queue family가 timestamp를 지원하는지 여부이다.
    bool timestamp{false};

    /// @brief 한 셰이더 단계에서 쓸 수 있는 sampler descriptor 최대 수이다.
    std::uint32_t maxPerStageDescriptorSamplers{0};

    /// @brief 한 셰이더 단계에서 쓸 수 있는 sampled image descriptor 최대 수이다.
    std::uint32_t maxPerStageDescriptorSampledImages{0};

    /// @brief 한 셰이더 단계에서 쓸 수 있는 uniform buffer descriptor 최대 수이다.
    std::uint32_t maxPerStageDescriptorUniformBuffers{0};

    /// @brief 한 셰이더 단계에서 쓸 수 있는 storage buffer descriptor 최대 수이다.
    std::uint32_t maxPerStageDescriptorStorageBuffers{0};

    /// @brief 한 셰이더 단계에서 쓸 수 있는 storage image descriptor 최대 수이다.
    std::uint32_t maxPerStageDescriptorStorageImages{0};

    /// @brief 디바이스 생성에 쓴 그래픽스·present queue family 인덱스이다.
    std::uint32_t graphicsQueueFamily{kInvalidQueueFamily};

    /// @brief 그래픽스가 아닌 전용 compute queue family 인덱스이다. 없으면 kInvalidQueueFamily.
    std::uint32_t dedicatedComputeQueueFamily{kInvalidQueueFamily};

    /// @brief 그래픽스·compute가 아닌 전용 transfer queue family 인덱스이다. 없으면 kInvalidQueueFamily.
    std::uint32_t dedicatedTransferQueueFamily{kInvalidQueueFamily};

    /// @brief 전용 compute queue family가 있는지 반환한다.
    [[nodiscard]]
    bool hasDedicatedComputeQueue() const noexcept {
        return dedicatedComputeQueueFamily != kInvalidQueueFamily;
    }

    /// @brief 전용 transfer queue family가 있는지 반환한다.
    [[nodiscard]]
    bool hasDedicatedTransferQueue() const noexcept {
        return dedicatedTransferQueueFamily != kInvalidQueueFamily;
    }

    /// @brief GPU 컬링에 필요한 간접 draw·간접 count 기능이 있는지 반환한다 (5-D6).
    [[nodiscard]]
    bool supportsGpuCull() const noexcept {
        return drawIndirect && drawIndirectCount;
    }

    /// @brief 다중 간접 draw에 필요한 기능이 있는지 반환한다 (5-D6).
    [[nodiscard]]
    bool supportsMultiIndirect() const noexcept {
        return supportsGpuCull() && shaderDrawParameters;
    }
};

} // namespace nxt::graphics::rhi
