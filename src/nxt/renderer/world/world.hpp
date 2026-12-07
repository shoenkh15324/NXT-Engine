#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/mesh/mesh_handle.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

/**
 * @brief WorldObject의 transform과 bounds가 사는 좌표 공간이다.
 */
enum class ObjectSpace : std::uint8_t {
    /// @brief clip 공간. Phase1의 10만 삼각형 회귀 모드가 쓴다.
    Clip = 0,

    /// @brief 월드 공간. 2-A5의 GPU Mesh 경로가 쓴다.
    World,
};

/**
 * @brief 한 프레임에 그릴 오브젝트 하나이다.
 *
 * mesh가 무효면 공유 단위 삼각형을 그리고, 유효하면 그 핸들의 GPU Mesh를
 * MeshRegistry에서 찾아 draw 범위만큼 그린다.
 *
 * bounds는 transform을 적용한 뒤의 축 정렬 경계 상자이며, space와 같은
 * 공간에 있어야 컬링이 올바르다.
 *
 * @note 값 타입이다. World가 vector로 소유한다.
 */
struct WorldObject {
    /// @brief 단위 삼각형에 적용할 변환이다. 서브스텝 1-A1은 clip 공간 좌표를 만든다.
    math::Mat4 transform{};

    /// @brief transform을 적용한 뒤의 축 정렬 경계 상자이다.
    math::Aabb bounds{};

    /// @brief 프래그먼트의 base color factor이다. 텍스처가 있으면 여기에 곱한다.
    math::Vec3 color{1.0f, 1.0f, 1.0f};

    /// @brief 그릴 base color 텍스처 핸들이다. 무효면 color 단색으로 그린다.
    TextureHandle texture{};

    /// @brief 그릴 GPU Mesh 핸들이다. 무효면 단위 삼각형을 그린다.
    MeshHandle mesh{};

    /// @brief transform과 bounds의 공간이다.
    ObjectSpace space = ObjectSpace::Clip;
};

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
     * @brief 오브젝트를 목록 끝에 더한다.
     *
     * 순서가 곧 draw 순서다. 같은 입력에서 같은 순서를 유지해야 벤치마크가
     * 재현된다 (phase1.md §5.4).
     *
     * @param[in] object 더할 오브젝트. 값으로 받아 이동해 보관한다.
     */
    void add(WorldObject object);

    /// @brief 지금까지 더한 오브젝트 수를 반환한다. draw call 수의 기준이다.
    [[nodiscard]]
    std::size_t objectCount() const noexcept;

    /// @brief draw 순서대로 정렬된 오브젝트 목록을 반환한다.
    [[nodiscard]]
    std::span<const WorldObject> objects() const noexcept;

private:
    /// @brief 추가된 순서를 그대로 유지하는 오브젝트 목록이다.
    std::vector<WorldObject> objects_;
};

} // namespace nxt::renderer
