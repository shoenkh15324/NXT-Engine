#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <span>

namespace nxt::core::jobs {

class Scheduler;

}

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 입자 갱신 계약 상수이다 (6-A1).
inline constexpr std::uint32_t kParticleCapacity = 1024u;

/// @brief 입자·볼륨 compute descriptor set 번호이다.
inline constexpr std::uint32_t kParticleUpdateSet = 0u;

/// @brief 입자 위치 storage buffer binding 번호이다.
inline constexpr std::uint32_t kParticlePositionBinding = 0u;

/// @brief 입자 속도 storage buffer binding 번호이다.
inline constexpr std::uint32_t kParticleVelocityBinding = 1u;

/// @brief 볼륨 밀도 storage image binding 번호이다.
inline constexpr std::uint32_t kVolumeDensityBinding = 2u;

/// @brief 갱신이 상태를 이어받는 이전 슬롯 입자 위치 storage buffer binding 번호이다.
inline constexpr std::uint32_t kParticlePreviousPositionBinding = 3u;

/// @brief 갱신이 상태를 이어받는 이전 슬롯 입자 속도 storage buffer binding 번호이다.
inline constexpr std::uint32_t kParticlePreviousVelocityBinding = 4u;

/// @brief 입자 갱신 compute 셰이더의 workgroup 크기이다.
inline constexpr std::uint32_t kParticleUpdateWorkgroupSize = 64u;

/// @brief 볼륨 갱신 compute 셰이더의 X workgroup 크기이다.
inline constexpr std::uint32_t kVolumeUpdateWorkgroupWidth = 8u;

/// @brief 볼륨 갱신 compute 셰이더의 Y workgroup 크기이다.
inline constexpr std::uint32_t kVolumeUpdateWorkgroupHeight = 8u;

/// @brief 볼륨 밀도 이미지의 너비이다.
inline constexpr std::uint32_t kVolumeDensityWidth = 64u;

/// @brief 볼륨 밀도 이미지의 높이이다.
inline constexpr std::uint32_t kVolumeDensityHeight = 64u;

/// @brief 한 프레임에 기록하는 particleVolumeUpdate 패스의 dispatch 수이다.
inline constexpr std::uint32_t kParticleVolumeDispatchCount = 2u;

/// @brief 입자 갱신에 쓰는 고정 시간 스텝(초)이다.
inline constexpr float kParticleFixedDeltaSeconds = 1.0f / 60.0f;

/// @brief in-flight 프레임 사이에 겹쳐 쓸 입자·볼륨 슬롯 수이다 (6-A2).
///        기존 프레임 레인 계약과 같은 수로 두어 swapchain 이미지 2~3개의 겹침을 안전하게 덮는다.
inline constexpr std::size_t kParticleVolumeSlots = kFrameUniformSlots;

/// @brief 입자 수에 필요한 X 방향 workgroup 수를 반환한다.
[[nodiscard]]
constexpr std::uint32_t particleUpdateGroupCount(std::uint32_t count) noexcept {
    if (count == 0u) {
        return 0u;
    }
    return (count + kParticleUpdateWorkgroupSize - 1u) / kParticleUpdateWorkgroupSize;
}

/// @brief 볼륨 너비에 필요한 X 방향 workgroup 수를 반환한다.
[[nodiscard]]
constexpr std::uint32_t volumeUpdateGroupCountX(std::uint32_t width) noexcept {
    if (width == 0u) {
        return 0u;
    }
    return (width + kVolumeUpdateWorkgroupWidth - 1u) / kVolumeUpdateWorkgroupWidth;
}

/// @brief 볼륨 높이에 필요한 Y 방향 workgroup 수를 반환한다.
[[nodiscard]]
constexpr std::uint32_t volumeUpdateGroupCountY(std::uint32_t height) noexcept {
    if (height == 0u) {
        return 0u;
    }
    return (height + kVolumeUpdateWorkgroupHeight - 1u) / kVolumeUpdateWorkgroupHeight;
}

/// @brief 입자 하나의 CPU 초기 상태이다. GPU std430 vec4 두 개와 같은 크기이다.
struct ParticleState {
    std::array<float, 4> position{};
    std::array<float, 4> velocity{};
};

static_assert(sizeof(ParticleState) == 32u, "ParticleState must match two GPU vec4 elements.");

/// @brief 인덱스만으로 입자의 초기 위치 및 속도를 계산한다.
[[nodiscard]]
ParticleState initialParticleState(std::uint32_t index) noexcept;

/**
 * @brief 입자 및 볼륨 갱신 compute 패스의 슬롯별 리소스와 파이프라인을 소유한다.
 *
 * 6-A1의 단일 슬롯을 6-A2에서 프레임 슬롯 링으로 확장했다. 슬롯마다 입자 위치·속도
 * storage buffer 2개와 RGBA32F 2D storage image 1개, compute descriptor set 1개를
 * 소유한다. 프레임 N+1 갱신이 프레임 N 그래픽스와 겹쳐도 서로 다른 슬롯을
 * 쓰므로 자원 충돌이 없다.
 *
 * 6-A3은 슬롯을 서로 독립인 상태에서 상태 체이닝으로 바꿨다. 갱신은 이전 프레임
 * 슬롯(binding 3/4)의 위치·속도를 읽어 현재 슬롯(binding 0/1)에 한 스텝 진행하고,
 * 소비 그래픽스 패스는 방금 갱신된 현재 슬롯을 그린다. 그래서 입자는 링 주기(16
 * 프레임)마다 한 번 뛰지 않고 매 프레임 한 스텝씩 움직인다.
 *
 * 6-A4에서 입자 수를 생성 시 설정으로 받는다. 기본값은 kParticleCapacity이고,
 * 버퍼 크기·초기화 범위·dispatch workgroup 수가 모두 이 수를 따른다.
 */
class ParticleVolumePass final {
public:
    ParticleVolumePass(const rhi::Device& device, ::nxt::core::jobs::Scheduler& scheduler, bool enabled,
                       std::uint32_t capacity, std::span<const std::uint32_t> particleShader,
                       std::span<const std::uint32_t> volumeShader);
    ~ParticleVolumePass();

    ParticleVolumePass(const ParticleVolumePass&) = delete;
    ParticleVolumePass& operator=(const ParticleVolumePass&) = delete;
    ParticleVolumePass(ParticleVolumePass&&) = delete;
    ParticleVolumePass& operator=(ParticleVolumePass&&) = delete;

    /// @brief 패스가 완전히 생성되었는지 반환한다.
    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 이 패스가 시뮬레이션하는 입자 수이다 (6-A4).
    [[nodiscard]]
    std::uint32_t capacity() const noexcept {
        return capacity_;
    }

    /// @brief capacity개의 입자 버퍼와 16슬롯 볼륨 밀도 이미지가 쓰는 예상 GPU 바이트이다 (6-A4).
    [[nodiscard]]
    static constexpr std::uint64_t memoryBytesFor(std::uint32_t capacity) noexcept {
        const std::uint64_t particleBytes = static_cast<std::uint64_t>(kParticleVolumeSlots) * 2u *
                                            static_cast<std::uint64_t>(capacity) * 4u * sizeof(float);
        const std::uint64_t densityBytes = static_cast<std::uint64_t>(kParticleVolumeSlots) * kVolumeDensityWidth *
                                           kVolumeDensityHeight * 4u * sizeof(float);
        return particleBytes + densityBytes;
    }

    /// @brief 이 패스가 실제로 잡아 둔 예상 GPU 바이트이다. 비활성이면 0이다 (6-A4).
    [[nodiscard]]
    std::uint64_t memoryBytes() const noexcept {
        return enabled_ ? memoryBytesFor(capacity_) : 0u;
    }

    /// @brief frameNumber가 사용할 프레임 슬롯 번호이다.
    [[nodiscard]]
    static constexpr std::size_t slotForFrame(std::uint64_t frameNumber) noexcept {
        return static_cast<std::size_t>(frameNumber % kParticleVolumeSlots);
    }

    /// @brief frameNumber 갱신이 상태를 이어받을 이전 프레임 슬롯 번호이다.
    [[nodiscard]]
    static constexpr std::size_t previousSlotForFrame(std::uint64_t frameNumber) noexcept {
        const std::size_t slot = slotForFrame(frameNumber);
        return (slot + kParticleVolumeSlots - 1u) % kParticleVolumeSlots;
    }

    /// @brief 볼륨 밀도 이미지 형식이다.
    [[nodiscard]]
    static constexpr rhi::Format densityFormat() noexcept {
        return rhi::Format::R32G32B32A32Sfloat;
    }

    /// @brief frameNumber 슬롯의 볼륨 밀도 원본 이미지이다. RenderGraph 배리어의 resolveImage에 쓴다.
    [[nodiscard]]
    rhi::Image densityImage(std::uint64_t frameNumber) const noexcept {
        return densityAllocations_[slotForFrame(frameNumber)].image;
    }

    /// @brief frameNumber 슬롯의 볼륨 밀도 이미지 뷰이다.
    [[nodiscard]]
    rhi::ImageView densityView(std::uint64_t frameNumber) const noexcept {
        return densityViews_[slotForFrame(frameNumber)];
    }

    /// @brief frameNumber 슬롯의 입자 위치 storage buffer이다.
    [[nodiscard]]
    rhi::Buffer positionBuffer(std::uint64_t frameNumber) const noexcept {
        return positionBuffers_[slotForFrame(frameNumber)].buffer;
    }

    /// @brief frameNumber 슬롯의 입자 속도 storage buffer이다.
    [[nodiscard]]
    rhi::Buffer velocityBuffer(std::uint64_t frameNumber) const noexcept {
        return velocityBuffers_[slotForFrame(frameNumber)].buffer;
    }

    /// @brief RenderGraph에 compute 도메인 갱신 패스를 선언한다.
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef density, PassCallback callback) const;

    /// @brief compute encoder에 이전 슬롯 상태 배리어와 frameNumber 슬롯의 입자 및 볼륨 dispatch를 기록한다.
    void record(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const;

    /// @brief 그래픽스 encoder에 frameNumber 슬롯 입자 위치 buffer의 compute->vertex 배리어를 기록한다.
    void recordBarrier(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const;

    /// @brief 모든 슬롯의 pipeline·descriptor·buffer·image를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    struct ParticlePushConstants {
        float deltaTime{0.0f};
        std::uint32_t count{0};
        std::uint32_t frameIndex{0};
        std::uint32_t reserved{0};
    };

    struct VolumePushConstants {
        std::uint32_t width{0};
        std::uint32_t height{0};
        std::uint32_t frameIndex{0};
        float deltaTime{0.0f};
    };

    static_assert(sizeof(ParticlePushConstants) == 16u, "particle push constants must be 16 bytes.");
    static_assert(sizeof(VolumePushConstants) == 16u, "volume push constants must be 16 bytes.");

    void createBuffers();
    void createDensityImage();
    void createDescriptors();
    void createPipelines();
    void initializeParticles(::nxt::core::jobs::Scheduler& scheduler);
    void initializeDensity();

    void recordPreviousStateBarrier(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const;
    void recordParticleUpdate(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const;
    void recordVolumeUpdate(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const;

    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};
    std::uint32_t capacity_{kParticleCapacity};

    rhi::Shader particleShader_{};
    rhi::Shader volumeShader_{};
    rhi::DescriptorSetLayout setLayout_{};
    rhi::DescriptorPool pool_{};
    rhi::ComputePipeline particlePipeline_{};
    rhi::ComputePipeline volumePipeline_{};

    std::array<rhi::BufferAllocation, kParticleVolumeSlots> positionBuffers_{};
    std::array<rhi::BufferAllocation, kParticleVolumeSlots> velocityBuffers_{};
    std::array<void*, kParticleVolumeSlots> positionMapped_{};
    std::array<void*, kParticleVolumeSlots> velocityMapped_{};

    std::array<rhi::ImageAllocation, kParticleVolumeSlots> densityAllocations_{};
    std::array<rhi::ImageView, kParticleVolumeSlots> densityViews_{};

    std::array<rhi::DescriptorSet, kParticleVolumeSlots> sets_{};
};

} // namespace nxt::renderer
