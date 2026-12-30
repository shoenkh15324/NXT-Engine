#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief transient 이미지 하나가 차지하는 GPU 자원 묶음이다.
struct TransientAllocation {
    rhi::ImageAllocation allocation{};
    rhi::ImageView view{};
};

/// @brief usage 하나를 이미지 용도 플래그로 옮긴다.
[[nodiscard]]
rhi::ImageUsage imageUsageFlags(ResourceUsage usage) noexcept;

/// @brief usage 목록을 이미지 용도 플래그 합집합으로 옮긴다.
[[nodiscard]]
rhi::ImageUsage imageUsageFlagsFor(std::span<const ResourceUsage> usages) noexcept;

/**
 * @brief 형식·크기·밉·레이어로 transient 바이트를 어림한다.
 *
 * 드라이버가 알려주는 실제 할당 크기는 API로 노출되지 않으므로,
 * 픽셀 형식의 바이트 수로 계산한 추정치이다. 리포트 비교용으로 쓴다.
 *
 * @param[in] arrayLayers 배열 레이어 수이다. 큐브맵은 6이다 (5-D3). 기본값은 2D 단일 이미지다.
 */
[[nodiscard]]
std::uint64_t estimateTransientBytes(rhi::Format format, rhi::Extent2D extent, std::uint32_t mipLevels,
                                     std::uint32_t arrayLayers = 1) noexcept;

/**
 * @brief 배리어 단계 하나를 encoder에 기록한다.
 *
 * from이 없거나 Undefined이면 Undefined에서 시작하는 첫 전이로 기록한다.
 *
 * @param[in] image       대상 이미지이다.
 * @param[in] step        배리어 계획 한 단계이다.
 * @param[in] mipLevels   전이할 밉 단계 수이다.
 * @param[in] arrayLayers 전이할 배열 레이어 수이다. 큐브맵은 6이다 (5-D3).
 * @param[in] computeQueue compute 전용 큐에 기록 중이면 true다. 지원하지 않는
 *                          그래픽스 stage를 compute 호환 stage로 보정한다.
 */
void recordImageBarrier(rhi::CommandEncoder& encoder, rhi::Image image, const BarrierStep& step,
                        std::uint32_t mipLevels, std::uint32_t arrayLayers = 1, bool computeQueue = false);

/// @brief 풀 캐시 키이다. 형식·크기·밉·용도·레이어 수가 모두 같아야 재사용한다.
struct TransientPoolKey {
    rhi::Format format{rhi::Format::Undefined};
    rhi::Extent2D extent{};
    std::uint32_t mipLevels{1};
    rhi::ImageUsage usage{rhi::ImageUsage::None};
    /// @brief 배열 레이어 수이다. 큐브맵은 6이다 (5-D3).
    std::uint32_t arrayLayers{1};

    [[nodiscard]]
    bool operator<(const TransientPoolKey& other) const noexcept {
        if (format != other.format) {
            return static_cast<std::uint32_t>(format) < static_cast<std::uint32_t>(other.format);
        }
        if (extent.width != other.extent.width) {
            return extent.width < other.extent.width;
        }
        if (extent.height != other.extent.height) {
            return extent.height < other.extent.height;
        }
        if (mipLevels != other.mipLevels) {
            return mipLevels < other.mipLevels;
        }
        if (static_cast<std::uint32_t>(usage) != static_cast<std::uint32_t>(other.usage)) {
            return static_cast<std::uint32_t>(usage) < static_cast<std::uint32_t>(other.usage);
        }
        return arrayLayers < other.arrayLayers;
    }

    [[nodiscard]]
    bool operator==(const TransientPoolKey& other) const noexcept {
        return (format == other.format) && (extent.width == other.extent.width) &&
               (extent.height == other.extent.height) && (mipLevels == other.mipLevels) &&
               (usage == other.usage) && (arrayLayers == other.arrayLayers);
    }
};

/**
 * @brief transient 이미지를 키로 캐시하는 풀이다.
 *
 * acquire()로 꺼낸 할당은 releaseAll() 전까지 다시 내주지 않는다.
 * 같은 키의 할당은 다음 프레임에 재사용하되, 동시에 살아 있는 두 자원에는
 * 서로 다른 할당을 준다(메모리 aliasing을 하지 않는다).
 *
 * 생성과 해제는 팩토리 함수로 주입한다. 운영에서는 Renderer가 Vulkan 생성을
 * 넘기고, 테스트에서는 가짜 개수를 세는 함수를 넣는다.
 *
 * @note thread-safe하지 않다. 프레임 기록 스레드 하나에서만 쓴다.
 */
class TransientPool {
public:
    /// @brief 키로 새 할당을 만드는 함수이다.
    using CreateFunction = std::function<TransientAllocation(const struct TransientPoolKey&)>;

    /// @brief 할당 하나를 해제하는 함수이다.
    using DestroyFunction = std::function<void(TransientAllocation&)>;

    TransientPool(const TransientPool&) = delete;
    TransientPool& operator=(const TransientPool&) = delete;
    TransientPool(TransientPool&&) = delete;
    TransientPool& operator=(TransientPool&&) = delete;

    TransientPool(CreateFunction create, DestroyFunction destroy);

    /**
     * @brief 키에 맞는 할당을 꺼내거나 새로 만든다.
     *
     * @return 풀 안에 보관된 할당에 대한 참조이다. releaseAll()나
     *         destroyAll() 전까지 풀에서 제거되지 않는다.
     */
    [[nodiscard]]
    TransientAllocation& acquire(const TransientPoolKey& key);

    /// @brief 꺼내 둔 할당 전부를 풀에 돌려준다. 프레임 끝 처리에 쓴다.
    void releaseAll() noexcept;

    /// @brief 캐시된 할당 전부를 해제한다. 소유자가 waitIdle 뒤에 부른다.
    void destroyAll();

    /// @brief 지금까지 만든 할당의 총 개수이다.
    [[nodiscard]]
    std::size_t createdCount() const noexcept;

    /// @brief 지금 꺼내 둔 할당 수이다.
    [[nodiscard]]
    std::size_t checkedOutCount() const noexcept;

    /// @brief 풀에 남아 있는 할당 수이다.
    [[nodiscard]]
    std::size_t cachedCount() const noexcept;

    /// @brief 캐시된 할당 바이트 추정치 합이다.
    [[nodiscard]]
    std::uint64_t cachedBytes() const noexcept;

private:
    struct Entry {
        TransientPoolKey key;
        TransientAllocation allocation;
        bool checkedOut{false};
        std::uint64_t estimatedBytes{0};
    };

    CreateFunction create_;
    DestroyFunction destroy_;
    std::deque<Entry> entries_;
    std::size_t createdCount_{0};
    std::size_t checkedOutCount_{0};
};

} // namespace nxt::renderer
