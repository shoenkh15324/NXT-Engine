#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <vector>

namespace nxt::renderer {

/// @brief 한 종류가 가질 수 있는 bindless descriptor 슬롯 상한이다.
inline constexpr std::uint32_t kMaxBindlessDescriptors = 4096u;

/// @brief 유효하지 않은 bindless 인덱스이다.
inline constexpr std::uint32_t kInvalidBindlessIndex = 0xFFFFFFFFu;

/// @brief 5-A2 고정 descriptor 배열의 base color 텍스처 슬롯 수이다.
inline constexpr std::uint32_t kBindlessTextureCapacity = 64u;

/// @brief 5-A2 고정 descriptor 배열의 재질 uniform 슬롯 수이다.
inline constexpr std::uint32_t kBindlessMaterialCapacity = 64u;

/**
 * @brief bindless 힙이 발급하는 descriptor 종류이다.
 *
 * 5-A1은 텍스처(SampledImage)와 재질 스칼라(UniformBuffer)를 포함한 종류별
 * 풀을 둔다. 실제 배열 descriptor set에 묶는 일은 5-A2가 맡는다.
 */
enum class BindlessDescriptorType : std::uint8_t {
    /// @brief base color 같은 sampled image + sampler 조합이다.
    SampledImage = 0,
    /// @brief 단독 sampler이다.
    Sampler,
    /// @brief 재질 스칼라 같은 uniform buffer이다.
    UniformBuffer,
    /// @brief 인스턴스·재질 배열 같은 storage buffer이다.
    StorageBuffer,
    /// @brief storage image이다.
    StorageImage,
};

/// @brief BindlessDescriptorType의 개수이다.
inline constexpr std::size_t kBindlessDescriptorTypeCount =
    static_cast<std::size_t>(BindlessDescriptorType::StorageImage) + 1u;

/**
 * @brief descriptor 종류를 배열 인덱스로 바꾼다.
 *
 * 범위를 벗어난 enum 값을 넣으면 kBindlessDescriptorTypeCount 이상이 나온다.
 * 호출자는 그 값을 보고 InvalidIndex로 거부한다.
 */
[[nodiscard]]
constexpr std::size_t bindlessTypeIndex(BindlessDescriptorType type) noexcept {
    return static_cast<std::size_t>(type);
}

/// @brief 힙 할당·해제 결과이다.
enum class BindlessHeapError : std::uint8_t {
    /// @brief 성공이다.
    None = 0,
    /// @brief 장치가 descriptorIndexing을 지원하지 않아 힙이 비활성이다.
    Unsupported,
    /// @brief 해당 종류의 상한을 모두 썼다.
    HeapFull,
    /// @brief 인덱스가 범위를 벗어났거나 종류가 잘못됐다.
    InvalidIndex,
    /// @brief 이미 해제한 슬롯을 다시 해제하려 했다.
    AlreadyFreed,
};

/**
 * @brief 힙 생성 설정이다.
 *
 * capacities는 종류별 슬롯 수이고, kMaxBindlessDescriptors로 다시 한 번
 * 잘린다. enabled가 false면 모든 풀이 비어 있고 할당은 Unsupported로 끝난다.
 */
struct BindlessHeapDesc {
    /// @brief 힙을 켤지 여부이다. DeviceFeatures::descriptorIndexing에서 온다.
    bool enabled{false};

    /// @brief 종류별 슬롯 수이다. 0이면 그 종류는 할당할 수 없다.
    std::array<std::uint32_t, kBindlessDescriptorTypeCount> capacities{};
};

/// @brief allocate()의 결과이다.
struct BindlessAllocation {
    /// @brief 성공 여부와 실패 이유이다.
    BindlessHeapError error{BindlessHeapError::None};

    /// @brief 발급된 인덱스이다. 실패하면 kInvalidBindlessIndex이다.
    std::uint32_t index{kInvalidBindlessIndex};

    /// @brief 성공했는지 반환한다.
    [[nodiscard]]
    bool ok() const noexcept {
        return (error == BindlessHeapError::None) && (index != kInvalidBindlessIndex);
    }
};

/// @brief 한 종류의 용량과 현재 할당 수이다.
struct BindlessTypeStats {
    /// @brief 이 종류의 슬롯 수이다.
    std::uint32_t capacity{0};

    /// @brief 이 종류에서 현재 사용 중인 슬롯 수이다.
    std::uint32_t allocated{0};
};

/// @brief 힙 전체 통계이다.
struct BindlessHeapStats {
    /// @brief 힙이 활성인지 여부이다.
    bool enabled{false};

    /// @brief 종류별 통계이다.
    std::array<BindlessTypeStats, kBindlessDescriptorTypeCount> types{};

    /// @brief 모든 종류의 용량 합이다.
    std::uint32_t totalCapacity{0};

    /// @brief 모든 종류의 현재 할당 합이다.
    std::uint32_t totalAllocated{0};

    /// @brief 지금까지 관측한 totalAllocated의 최댓값이다.
    std::uint32_t peakAllocated{0};

    /// @brief 지금까지 성공한 할당 횟수이다 (5-A4).
    std::uint64_t allocationCount{0};

    /// @brief 풀을 다시 만든(재할당) 횟수이다 (5-A4). 고정 배열 힙은 항상 0이어야 한다.
    std::uint64_t reallocationCount{0};

    /// @brief 힙 메타데이터가 차지하는 CPU 바이트 수이다 (5-A4).
    std::uint64_t memoryBytes{0};
};

/**
 * @brief bindless descriptor 인덱스를 결정적으로 발급하는 풀이다.
 *
 * 종류별로 0부터 오름차순으로 할당하고, 해제한 인덱스는 LIFO로 재사용한다.
 * 같은 할당·해제 순서를 주면 항상 같은 인덱스 열이 나온다.
 *
 * 상한을 넘으면 조용히 감추지 않고 BindlessHeapError::HeapFull과
 * kInvalidBindlessIndex로 거부한다. 잘못된 해제는 InvalidIndex/AlreadyFreed로
 * 구분한다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 * @note GPU descriptor를 직접 쓰지 않는다. 인덱스 수명만 관리하며, 실제
 *       descriptor set 기록은 5-A2가 맡는다.
 * @note free()는 생성 때 예약한 free list 용량 안에서만 동작하므로 noexcept이다.
 */
class BindlessHeap {
public:
    /// @brief 비활성 힙을 만든다.
    BindlessHeap() = default;

    /// @brief 설정에 따라 종류별 풀을 만든다.
    explicit BindlessHeap(const BindlessHeapDesc& desc);

    BindlessHeap(const BindlessHeap&) = delete;
    BindlessHeap& operator=(const BindlessHeap&) = delete;
    BindlessHeap(BindlessHeap&&) = delete;
    BindlessHeap& operator=(BindlessHeap&&) = delete;

    /**
     * @brief 종류에서 인덱스 하나를 발급한다.
     *
     * @param[in] type 발급할 descriptor 종류.
     * @return 성공하면 None과 인덱스, 실패하면 이유와 kInvalidBindlessIndex.
     */
    [[nodiscard]]
    BindlessAllocation allocate(BindlessDescriptorType type);

    /**
     * @brief 인덱스를 풀로 돌려준다.
     *
     * 이 인덱스를 참조하는 GPU 제출이 끝난 뒤에 부른다. 재사용은 LIFO이다.
     *
     * @param[in] type  인덱스를 발급한 종류.
     * @param[in] index 돌려줄 인덱스.
     * @return 성공하면 None, 실패하면 이유.
     */
    [[nodiscard]]
    BindlessHeapError free(BindlessDescriptorType type, std::uint32_t index) noexcept;

    /// @brief 인덱스가 지금 사용 중인지 반환한다.
    [[nodiscard]]
    bool contains(BindlessDescriptorType type, std::uint32_t index) const noexcept;

    /// @brief 모든 할당을 해제하고 인덱스 순서를 처음 상태로 되돌린다.
    void clear() noexcept;

    /// @brief 힙이 활성인지 반환한다.
    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 종류의 슬롯 수를 반환한다. 잘못된 종류면 0이다.
    [[nodiscard]]
    std::uint32_t capacity(BindlessDescriptorType type) const noexcept;

    /// @brief 종류의 현재 할당 수를 반환한다. 잘못된 종류면 0이다.
    [[nodiscard]]
    std::uint32_t allocated(BindlessDescriptorType type) const noexcept;

    /// @brief 전체·종류별 통계를 반환한다.
    [[nodiscard]]
    BindlessHeapStats stats() const noexcept;

private:
    /// @brief 한 descriptor 종류의 슬롯 상태이다.
    struct Pool {
        /// @brief 이 풀의 슬롯 수이다.
        std::uint32_t capacity{0};

        /// @brief 현재 사용 중인 슬롯 수이다.
        std::uint32_t allocated{0};

        /// @brief 인덱스별 사용 여부이다. 1이면 사용 중이다.
        std::vector<std::uint8_t> used;

        /// @brief 재사용할 인덱스 목록이다. 뒤에서 꺼내므로 LIFO이다.
        std::vector<std::uint32_t> freeList;
    };

    /// @brief 풀을 빈 상태로 초기화하고 0..capacity-1을 오름차순으로 채운다.
    static void resetPool(Pool& pool, std::uint32_t capacity);

    /// @brief 힙 활성 여부이다.
    bool enabled_{false};

    /// @brief 종류별 풀이다.
    std::array<Pool, kBindlessDescriptorTypeCount> pools_{};

    /// @brief 지금까지 관측한 전체 할당 수의 최댓값이다.
    std::uint32_t peakAllocated_{0};

    /// @brief 지금까지 성공한 할당 횟수이다.
    std::uint64_t allocationCount_{0};

    /// @brief 풀을 다시 만든 횟수이다. 고정 크기 풀은 생성 뒤 재할당하지 않는다.
    std::uint64_t reallocationCount_{0};
};

/**
 * @brief DeviceFeatures에서 힙 설정을 만든다.
 *
 * descriptorIndexing이 false면 비활성 설정을 돌려준다. 활성이면 종류별
 * 용량을 장치의 maxPerStageDescriptor*와 kMaxBindlessDescriptors 중 작은
 * 값으로 정한다. 장치 한계가 0(조회되지 않음)이면 kMaxBindlessDescriptors를
 * 쓴다.
 *
 * @param[in] features 5-A0가 캐시한 장치 기능·한계.
 * @return 힙 생성 설정.
 */
[[nodiscard]]
BindlessHeapDesc makeBindlessHeapDesc(const ::nxt::graphics::rhi::DeviceFeatures& features) noexcept;

/**
 * @brief 5-A2 고정 크기 descriptor 배열용 힙 설정을 만든다.
 *
 * 고정 배열은 descriptorIndexing 없이 동작하므로 장치 기능과 무관하게 힙을
 * 활성화한다. 텍스처와 재질 uniform 슬롯만 capacity를 준다.
 *
 * @return 텍스처·재질 배열 슬롯 수에 맞춘 힙 설정.
 */
[[nodiscard]]
BindlessHeapDesc makeBindlessArrayHeapDesc() noexcept;

} // namespace nxt::renderer
