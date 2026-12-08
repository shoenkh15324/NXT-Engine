#pragma once

#include <cstddef>
#include <nxt/renderer/world/scene_proxy.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

/**
 * @brief World가 보관하는 draw 단위의 기존 이름이다.
 *
 * 2-C1부터 renderer가 소유하는 타입은 SceneProxy이다. DrawList와 pass는 아직
 * 이 별칭을 쓰지만 실제 타입은 하나이다.
 */
using WorldObject = SceneProxy;

/**
 * @brief 프레임을 넘어 사는 렌더링 씬이다.
 *
 * @note 수명을 가진 객체다. Engine이 소유하고 앱이 run() 전에 채운다.
 * @note Thread safety: thread-safe하지 않다. 채우는 스레드와 record하는 스레드가
 *       같아야 한다.
 */
class World final {
public:
    /**
     * @brief 프록시를 목록 끝에 더한다.
     *
     * 순서가 곧 draw 순서다. 같은 입력에서 같은 순서를 유지해야 벤치마크가
     * 재현된다 (phase1.md §5.4).
     *
     * @param[in] object 더할 오브젝트. 값으로 받아 이동해 보관한다.
     */
    void add(SceneProxy object);

    /// @brief 지금까지 더한 오브젝트 수를 반환한다. draw call 수의 기준이다.
    [[nodiscard]]
    std::size_t objectCount() const noexcept;

    /// @brief draw 순서대로 정렬된 오브젝트 목록을 반환한다.
    [[nodiscard]]
    std::span<const SceneProxy> objects() const noexcept;

    /// @brief 모든 오브젝트를 제거한다.
    void clear() noexcept;

private:
    /// @brief 추가된 순서를 그대로 유지하는 오브젝트 목록이다.
    std::vector<SceneProxy> objects_;
};

} // namespace nxt::renderer
