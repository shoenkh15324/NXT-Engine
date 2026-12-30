#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/renderer/graph/transient_pool.hpp>

namespace {

using nxt::renderer::estimateTransientBytes;
using nxt::renderer::imageUsageFlagsFor;
using nxt::renderer::TransientAllocation;
using nxt::renderer::TransientPool;
using nxt::renderer::TransientPoolKey;

namespace rhi = ::nxt::graphics::rhi;

[[nodiscard]]
TransientPoolKey makeKey(std::uint32_t width = 64, std::uint32_t height = 64) {
    return TransientPoolKey{
        .format = rhi::Format::R32G32B32Sfloat,
        .extent = {.width = width, .height = height},
        .mipLevels = 1,
        .usage = rhi::ImageUsage::ColorAttachment | rhi::ImageUsage::Sampled,
    };
}

} // namespace

TEST_CASE("풀은 반납한 할당을 같은 키로 재사용한다") {
    int created = 0;
    int destroyed = 0;
    TransientPool pool{
        [&created](const TransientPoolKey&) {
            ++created;
            return TransientAllocation{};
        },
        [&destroyed](TransientAllocation&) { ++destroyed; },
    };

    const TransientPoolKey key = makeKey();
    (void)pool.acquire(key);
    (void)pool.acquire(key);
    CHECK(pool.createdCount() == 2);
    CHECK(pool.checkedOutCount() == 2);

    pool.releaseAll();
    CHECK(pool.checkedOutCount() == 0);
    (void)pool.acquire(key);
    CHECK(pool.createdCount() == 2);

    pool.destroyAll();
    CHECK(destroyed == 2);
    CHECK(pool.cachedCount() == 0);
}

TEST_CASE("usage 합집합과 바이트 추정치") {
    const std::array usages{nxt::renderer::ResourceUsage::ColorAttachment, nxt::renderer::ResourceUsage::Sampled,
                            nxt::renderer::ResourceUsage::DepthWrite};
    const rhi::ImageUsage flags = imageUsageFlagsFor(usages);
    const auto bits = static_cast<std::uint32_t>(flags);
    CHECK((bits & static_cast<std::uint32_t>(rhi::ImageUsage::ColorAttachment)) != 0);
    CHECK((bits & static_cast<std::uint32_t>(rhi::ImageUsage::Sampled)) != 0);
    CHECK((bits & static_cast<std::uint32_t>(rhi::ImageUsage::DepthStencilAttachment)) != 0);

    // 2x2, RGBA32F(12바이트), 밉 1개 = 48바이트.
    CHECK(estimateTransientBytes(rhi::Format::R32G32B32Sfloat, {.width = 2, .height = 2}, 1) == 48);
    // 4x4, 밉 3개 = (16 + 4 + 1) texel * 12 = 252바이트.
    CHECK(estimateTransientBytes(rhi::Format::R32G32B32Sfloat, {.width = 4, .height = 4}, 3) == 252);
}

TEST_CASE("레이어 수는 바이트 추정과 풀 키에 반영된다 (5-D3)") {
    // 6레이어 큐브맵은 같은 면 해상도 2D 이미지 6장 분이다.
    CHECK(estimateTransientBytes(rhi::Format::R32G32B32Sfloat, {.width = 2, .height = 2}, 1, 6) ==
          estimateTransientBytes(rhi::Format::R32G32B32Sfloat, {.width = 2, .height = 2}, 1) * 6);

    const TransientPoolKey twoD = makeKey();
    TransientPoolKey cube = makeKey();
    cube.arrayLayers = 6;
    CHECK_FALSE(twoD == cube);
    CHECK(twoD < cube);
}
