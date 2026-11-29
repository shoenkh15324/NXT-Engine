#pragma once

#include <algorithm>
#include <cstddef>
#include <nxt/core/jobs/scheduler.hpp>

namespace nxt::core::jobs {

/// @brief worker 하나당 만들 청크 수의 상한 배수이다.
inline constexpr std::size_t kChunksPerWorker = 4;

/**
 * @brief 범위를 몇 개의 청크로 나눌지 반환한다.
 *
 * min(원소 수, worker 수 x kChunksPerWorker)이다. 원소가 없으면 0이다.
 * worker 수가 0이면 1로 보고 계산한다.
 *
 * @param[in] workerCount worker 수.
 * @param[in] itemCount 범위의 원소 수.
 * @return 청크 수. 0 이상 itemCount 이하.
 */
[[nodiscard]]
constexpr std::size_t parallelForChunkCount(std::size_t workerCount, std::size_t itemCount) noexcept {
    if (itemCount == 0) {
        return 0;
    }

    const std::size_t effectiveWorkers = std::max<std::size_t>(workerCount, 1);
    const std::size_t maxChunks = effectiveWorkers * kChunksPerWorker;
    return std::min(maxChunks, itemCount);
}

/**
 * @brief [begin, end)를 청크로 나눠 worker에 제출하고 모두 끝날 때까지 기다린다.
 *
 * 청크마다 function(chunk, chunkBegin, chunkEnd)를 정확히 한 번 부른다. 청크는
 * 서로 겹치지 않고 [begin, end)를 모두 덮으며, chunk는 0부터 chunkCount - 1까지
 * 제출 순서대로이다. 청크 크기는 원소가 고르게 나뉜다.
 *
 * chunk 인덱스를 주는 이유는 청크별 결과를 순서대로 합치기 위해서다. 완료 순서는
 * 제출 순서와 다를 수 있으므로, 결과는 chunk를 인덱스로 하는 슬롯에 쓰고 나중에
 * 0번부터 합친다.
 *
 * function은 여러 worker에서 동시에 불릴 수 있다. 서로 다른 인덱스만 만진다면 공유
 * 배열을 락 없이 나눠 쓸 수 있다. 같은 인덱스나 공유 컨테이너를 만지려면 호출자가
 * 동기화한다. function은 예외를 던지면 안 된다.
 *
 * @param[in,out] scheduler 잡을 제출할 스케줄러. 소유 스레드에서만 부른다.
 * @param[in] begin 범위의 시작. 포함한다.
 * @param[in] end 범위의 끝. 포함하지 않는다.
 * @param[in] function 청크마다 부를 함수. void(std::size_t chunk, std::size_t begin,
 *             std::size_t end) 시그니처이다.
 *
 * @note 이 함수는 지금까지 제출된 잡을 모두 기다린다(scheduler.waitIdle()). 같은
 *       배치의 앞선 제출이 남아 있으면 함께 기다린다.
 * @note function은 이 함수가 반환할 때까지 살아 있어야 한다. 잡은 참조로 잡는다.
 * @note begin >= end이면 아무것도 제출하지 않고 반환한다.
 */
template <typename Function>
void parallelFor(Scheduler& scheduler, std::size_t begin, std::size_t end, Function&& function) {
    if (begin >= end) {
        return;
    }

    const std::size_t itemCount = end - begin;
    const std::size_t chunkCount = parallelForChunkCount(scheduler.workerCount(), itemCount);

    // 원소를 고르게 나눈다. 앞쪽 extra개 청크가 1개씩 더 가진다.
    const std::size_t base = itemCount / chunkCount;
    const std::size_t extra = itemCount % chunkCount;

    std::size_t chunkBegin = begin;
    for (std::size_t chunk = 0; chunk < chunkCount; ++chunk) {
        const std::size_t chunkLength = base + (chunk < extra ? 1 : 0);
        const std::size_t chunkEnd = chunkBegin + chunkLength;

        // function은 이 함수가 반환할 때까지 살아 있다. waitIdle()이 모든 청크의
        // 실행을 기다리므로 참조 캡처가 안전하다.
        scheduler.submit([&function, chunk, chunkBegin, chunkEnd] { function(chunk, chunkBegin, chunkEnd); });
        chunkBegin = chunkEnd;
    }

    scheduler.waitIdle();
}

} // namespace nxt::core::jobs
