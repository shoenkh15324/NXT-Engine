#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/descriptor/bindless_heap.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 재질 하나의 uniform 바이트 크기이다. vec4 두 개이다.
inline constexpr std::uint32_t kMaterialDataSize = 32u;

/// @brief 재질 uniform buffer의 전체 바이트 크기이다.
inline constexpr std::uint32_t kMaterialBufferSize = kBindlessMaterialCapacity * kMaterialDataSize;

/// @brief 재질 uniform buffer의 set 1 binding 번호이다.
inline constexpr std::uint32_t kMaterialBufferBinding = 1u;

/// @brief 재질 배열에 올리는 스칼라 값이다. GLSL std140 layout과 같아야 한다.
struct alignas(16) MaterialData {
    /// @brief base color factor이다.
    math::Vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};

    /// @brief x=metallic, y=roughness, z=useTexture, w=0이다.
    math::Vec4 params{0.0f, 1.0f, 0.0f, 0.0f};
};

static_assert(sizeof(MaterialData) == kMaterialDataSize, "MaterialData는 32바이트여야 한다.");
static_assert(alignof(MaterialData) == 16, "MaterialData는 16바이트 정렬이어야 한다.");

/// @brief 재질 하나를 식별하는 값이다.
struct MaterialKey {
    /// @brief base color 텍스처의 bindless 인덱스이다. fallback이면 fallback 인덱스이다.
    std::uint32_t textureIndex{kInvalidBindlessIndex};

    /// @brief base color factor이다.
    math::Vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};

    /// @brief 금속성이다.
    float metallic{0.0f};

    /// @brief 거칠기이다.
    float roughness{1.0f};

    /// @brief 텍스처를 실제로 샘플링할지 여부이다.
    bool useTexture{false};

    [[nodiscard]]
    bool operator==(const MaterialKey& other) const noexcept;
};

/// @brief 재질 하나를 배열에 묶은 결과이다.
struct MaterialBinding {
    /// @brief 재질 uniform 배열 인덱스이다.
    std::uint32_t materialIndex{0};

    /// @brief base color 텍스처 배열 인덱스이다.
    std::uint32_t textureIndex{0};

    /// @brief 텍스처 샘플링 여부이다.
    bool useTexture{false};
};

/**
 * @brief 고정 크기 descriptor 배열과 재질 uniform 배열을 소유한다 (5-A2).
 *
 * set 1은 프레임 슬롯마다 하나씩 두고, 그 레인의 fence가 끝난 뒤에만 재질
 * uniform을 다시 채운다. 텍스처 배열은 시작 시 fallback으로 모두 채워 두고,
 * 텍스처 업로드 때 해당 슬롯만 갱신한다.
 *
 * 인덱스 0은 각각 fallback 텍스처와 fallback 재질로 예약된다. 재질 인덱스는
 * 레인 로컬 배열 슬롯이며 beginFrame()에서 초기화된다 (5-A4).
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 */
class BindlessMaterialSet {
public:
    /**
     * @param[in] device  descriptor set과 buffer를 만들 디바이스.
     * @param[in] heap    bindless 인덱스 풀. 이 객체보다 오래 산다.
     * @param[in] sampler 모든 base color 텍스처가 공유하는 sampler. 이 객체보다 오래 산다.
     */
    BindlessMaterialSet(const rhi::Device& device, BindlessHeap& heap, const rhi::Sampler& sampler);

    ~BindlessMaterialSet();

    BindlessMaterialSet(const BindlessMaterialSet&) = delete;
    BindlessMaterialSet& operator=(const BindlessMaterialSet&) = delete;
    BindlessMaterialSet(BindlessMaterialSet&&) = delete;
    BindlessMaterialSet& operator=(BindlessMaterialSet&&) = delete;

    /// @brief set 1의 descriptor set layout을 반환한다.
    [[nodiscard]]
    const rhi::DescriptorSetLayout& layout() const noexcept {
        return layout_;
    }

    /// @brief 프레임 슬롯에 해당하는 set 1을 반환한다.
    [[nodiscard]]
    const rhi::DescriptorSet& setForSlot(std::size_t slot) const noexcept {
        return lanes_[slot % lanes_.size()].set;
    }

    /// @brief fallback 텍스처 인덱스이다. 보통 0이다.
    [[nodiscard]]
    std::uint32_t fallbackTextureIndex() const noexcept {
        return fallbackTextureIndex_;
    }

    /// @brief fallback 재질 인덱스이다. 보통 0이다.
    [[nodiscard]]
    std::uint32_t fallbackMaterialIndex() const noexcept {
        return fallbackMaterialIndex_;
    }

    /**
     * @brief 모든 텍스처 배열 슬롯을 fallback 텍스처로 초기화한다.
     *
     * 화이트 텍스처 업로드 직후 한 번 부른다. 이 호출 전에는 어떤 프레임도
     * 이 set을 사용하면 안 된다.
     */
    void initializeFallbackTexture(const rhi::ImageView& fallbackView, std::uint32_t fallbackIndex);

    /**
     * @brief 새 텍스처를 위해 SampledImage 인덱스를 할당하고 모든 레인 set에 기록한다.
     *
     * 인덱스 0은 fallback으로 예약되어 있으므로 화이트 텍스처가 가장 먼저
     * 할당받는다.
     *
     * @return 성공하면 인덱스, 힙이 가득 차면 kInvalidBindlessIndex.
     */
    [[nodiscard]]
    std::uint32_t allocateTexture(const rhi::ImageView& view);

    /**
     * @brief 텍스처 인덱스를 힙에 반환한다.
     *
     * 이 인덱스를 참조하는 제출이 모두 끝난 뒤에 부른다.
     */
    void freeTexture(std::uint32_t index) noexcept;

    /**
     * @brief 프레임 슬롯의 재질 테이블을 비운다.
     *
     * 0번 fallback 슬롯만 남기고 나머지 레인 로컬 슬롯을 재사용 상태로 되돌린다.
     * 호출 전에 해당 슬롯의 fence가 완료되어 있어야 한다.
     */
    void beginFrame(std::size_t slot) noexcept;

    /**
     * @brief 이번 프레임의 재질을 등록하고 인덱스를 반환한다.
     *
     * 같은 키가 이미 있으면 기존 인덱스를 재사용한다. 배열이 가득 차면
     * fallback 재질 인덱스 0을 반환한다.
     */
    [[nodiscard]]
    MaterialBinding intern(std::size_t slot, const MaterialKey& key);

    /// @brief descriptor set에 기록한 누적 횟수이다.
    [[nodiscard]]
    std::size_t descriptorUpdates() const noexcept {
        return descriptorUpdates_;
    }

    /// @brief 프레임 레인별 재질 uniform buffer가 차지하는 바이트 수이다 (5-A4).
    [[nodiscard]]
    static constexpr std::uint64_t memoryBytes() noexcept {
        return static_cast<std::uint64_t>(kFrameUniformSlots) * kMaterialBufferSize;
    }

private:
    /// @brief 프레임 레인 하나가 소유하는 set 1과 재질 uniform buffer이다.
    struct Lane {
        rhi::DescriptorSet set{};
        rhi::BufferAllocation materialBuffer{};
        void* mapped{nullptr};
        std::array<MaterialKey, kBindlessMaterialCapacity> keys{};
        std::uint32_t materialCount{0};
    };

    /// @brief 모든 레인의 텍스처 배열 index 슬롯에 view를 기록한다.
    void writeTextureToAllLanes(std::uint32_t index, const rhi::ImageView& view);

    const rhi::Device& device_;
    BindlessHeap& heap_;
    const rhi::Sampler& sampler_;
    rhi::DescriptorSetLayout layout_{};
    rhi::DescriptorPool pool_{};
    std::array<Lane, kFrameUniformSlots> lanes_{};
    std::uint32_t fallbackTextureIndex_{kInvalidBindlessIndex};
    std::uint32_t fallbackMaterialIndex_{kInvalidBindlessIndex};
    rhi::ImageView fallbackView_{};
    std::size_t descriptorUpdates_{0};
};

} // namespace nxt::renderer
