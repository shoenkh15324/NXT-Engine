#pragma once

#include <array>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <span>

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
 * @brief 입자 및 볼륨 갱신 compute 패스의 리소스와 파이프라인을 소유한다.
 *
 * 5-C3의 ComputePass 패턴을 그대로 따른다. 영속 storage buffer 2개와 RGBA32F
 * 2D storage image 1개를 소유하고, PassDomain::Compute 그래프 패스로 선언해
 * 두 dispatch를 기록한다.
 */
class ParticleVolumePass final {
public:
    ParticleVolumePass(const rhi::Device& device, bool enabled, std::span<const std::uint32_t> particleShader,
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

    /// @brief 볼륨 밀도 이미지 형식이다.
    [[nodiscard]]
    static constexpr rhi::Format densityFormat() noexcept {
        return rhi::Format::R32G32B32A32Sfloat;
    }

    /// @brief 볼륨 밀도 이미지 원본이다. RenderGraph 배리어의 resolveImage에 쓴다.
    [[nodiscard]]
    rhi::Image densityImage() const noexcept {
        return densityAllocation_.image;
    }

    /// @brief 볼륨 밀도 이미지 뷰이다.
    [[nodiscard]]
    rhi::ImageView densityView() const noexcept {
        return densityView_;
    }

    /// @brief 입자 위치 storage buffer이다.
    [[nodiscard]]
    rhi::Buffer positionBuffer() const noexcept {
        return positionBuffer_.buffer;
    }

    /// @brief 입자 속도 storage buffer이다.
    [[nodiscard]]
    rhi::Buffer velocityBuffer() const noexcept {
        return velocityBuffer_.buffer;
    }

    /// @brief RenderGraph에 compute 도메인 갱신 패스를 선언한다.
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef density, PassCallback callback) const;

    /// @brief compute encoder에 입자 및 볼륨 dispatch 두 개를 기록한다.
    void record(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const;

    /// @brief 그래픽스 encoder에 입자 버퍼의 compute->vertex 가시성 배리어를 기록한다.
    void recordBarrier(rhi::CommandEncoder& encoder) const;

    /// @brief pipeline·descriptor·buffer·image를 해제한다. device.waitIdle() 뒤에 호출한다.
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
    void initializeParticles();
    void initializeDensity();

    void recordParticleUpdate(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const;
    void recordVolumeUpdate(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const;

    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};

    rhi::Shader particleShader_{};
    rhi::Shader volumeShader_{};
    rhi::DescriptorSetLayout setLayout_{};
    rhi::DescriptorPool pool_{};
    rhi::DescriptorSet set_{};
    rhi::ComputePipeline particlePipeline_{};
    rhi::ComputePipeline volumePipeline_{};

    rhi::BufferAllocation positionBuffer_{};
    rhi::BufferAllocation velocityBuffer_{};
    void* positionMapped_{nullptr};
    void* velocityMapped_{nullptr};

    rhi::ImageAllocation densityAllocation_{};
    rhi::ImageView densityView_{};
};

} // namespace nxt::renderer
