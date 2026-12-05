#pragma once

#include <cstddef>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace jobs = ::nxt::core::jobs;

/**
 * @brief 이번 프레임에 그릴 visible 오브젝트 목록이다.
 *
 * World의 오브젝트를 가리키는 포인터만 담는다. 오브젝트를 복사하지 않으므로
 * 100k 목록을 매 프레임 다시 만들어도 값 비용이 들지 않는다.
 *
 * @note World의 오브젝트 주소를 가리킨다. World가 수정되거나 파괴된 뒤에 쓰면
 *       안 된다. 매 프레임 buildDrawList()로 다시 채운다.
 * @note 값 타입이다. Engine이 프레임을 넘겨 재사용하고 capacity를 유지한다.
 * @note Thread safety: thread-safe하지 않다. 만드는 스레드와 소비하는 스레드가
 *       같아야 한다. Phase 1은 둘 다 메인 스레드다.
 */
class DrawList final {
public:
    /// @brief 목록을 비운다. capacity는 유지한다.
    void clear() noexcept;

    /// @brief 오브젝트 하나를 목록 끝에 더한다. World 순서를 유지한다.
    void add(const WorldObject& object);

    /// @brief 담긴 오브젝트 수이다. 이번 프레임의 draw call 수와 같다.
    [[nodiscard]]
    std::size_t size() const noexcept;

    /// @brief 목록이 비었는지 여부이다.
    [[nodiscard]]
    bool empty() const noexcept;

    /// @brief draw 순서대로 정렬된 오브젝트 포인터 목록이다.
    [[nodiscard]]
    std::span<const WorldObject* const> objects() const noexcept;

private:
    /// @brief World의 오브젝트를 가리키는 포인터 목록이다.
    std::vector<const WorldObject*> objects_;
};

/**
 * @brief 병렬 컬링에서 청크 하나가 채우는 visible 목록이다.
 *
 * 청크는 서로 다른 worker가 동시에 채운다. 두 청크의 vector 헤더가 같은 캐시
 * 라인에 있으면 push_back마다 그 라인이 worker 사이를 오가 병렬화 이득이 사라진다.
 * 그래서 청크 하나가 캐시 라인 하나를 차지하게 정렬한다.
 *
 * @note 값 타입이다. 청크 슬롯 배열이 소유하고 프레임 사이에 재사용한다.
 * @note Thread Safety: 청크마다 잡 하나만 만진다. 같은 청크를 둘이 만지면 안 된다.
 */
struct alignas(64) DrawListChunk {
    /// @brief 이 청크에서 보인 오브젝트 목록이다.
    DrawList list;
};

/**
 * @brief World를 한 번 훑어 이번 프레임의 visible 목록을 만든다.
 *
 * cullingEnabled가 false면 모든 오브젝트를, true면 frustum과 겹치는 오브젝트만
 * 담는다. 어느 쪽이든 World 순서를 유지하므로 draw 순서가 입력 순서와 같다.
 *
 * @param[in]  world          훑을 월드.
 * @param[in]  frustum        World 공간 오브젝트에 쓸 카메라 프러스텀.
 *                            Clip 공간 오브젝트는 내부에서 clipSpace()를 쓴다.
 * @param[in]  cullingEnabled false면 컬링을 건너뛴다.
 * @param[out] output         채울 목록. 먼저 비운 뒤 World 순서대로 채운다.
 */
void buildDrawList(const World& world, const math::Frustum& frustum, bool cullingEnabled, DrawList& output);

/**
 * @brief World를 청크로 나눠 worker에서 훑고, 청크 순서대로 합쳐 visible 목록을 만든다.
 *
 * 결과는 순차 버전과 같다. 청크는 월드 순서의 연속 구간이므로 합친 뒤에도 draw
 * 순서가 월드 순서와 같다. 컬링 규칙도 같다.
 *
 * chunks는 청크 슬롯으로 쓴다. 크기가 모자라면 늘리지만 줄이지는 않으므로,
 * 프레임 사이에 넘겨주면 청크별 capacity가 유지된다. 원소 수가 줄어든 프레임에는
 * 앞쪽 chunkCount개만 쓰고 남는 슬롯은 건드리지 않는다.
 *
 * @param[in]     world          훑을 월드.
 * @param[in]     frustum        World 공간 오브젝트에 쓸 카메라 프러스텀.
 *                               Clip 공간 오브젝트는 내부에서 clipSpace()를 쓴다.
 * @param[in]     cullingEnabled false면 컬링을 건너뛴다.
 * @param[in,out] scheduler      잡을 제출할 스케줄러. 소유 스레드에서만 부른다.
 * @param[in,out] chunks         청크 슬롯. 필요하면 늘어난다.
 * @param[out]    output         채울 목록. 먼저 비운다.
 *
 * @note 반환할 때 모든 청크의 쓰기가 끝나 있다. 청크마다 잡이 하나뿐이라 청크
 *       사이에 락이 필요 없다.
 * @note scheduler가 running이어야 한다. stop() 뒤에 부르면 waitIdle()이 멈춘다.
 */
void buildDrawList(const World& world, const math::Frustum& frustum, bool cullingEnabled, jobs::Scheduler& scheduler,
                   std::vector<DrawListChunk>& chunks, DrawList& output);

} // namespace nxt::renderer
