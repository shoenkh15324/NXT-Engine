#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <span>
#include <vector>

namespace nxt::engine {

/**
 * @brief 논리 씬 물체의 좌표 공간이다.
 *
 * renderer::ObjectSpace와 값만 맞춘다. engine 타입이 renderer를 참조하지 않도록
 * 별도 enum을 둔다.
 */
enum class SceneSpace : std::uint8_t {
    /// @brief clip 공간. Phase 1 회귀 모드가 쓴다.
    Clip = 0,

    /// @brief 월드 공간. glTF Mesh 경로가 쓴다.
    World,
};

/**
 * @brief 렌더러와 무관한 논리 씬 물체의 초기 상태이다.
 *
 * graphics 핸들을 보관하지 않는다. 메시·텍스처는 assets CPU 요청 핸들로만
 * 가리키고, GPU 핸들 변환은 Engine이 SceneProxy를 만들 때 한 번 수행한다.
 *
 * @note 값 타입이다. Scene이 vector로 소유한다.
 */
struct SceneObject {
    /// @brief 물체에 적용할 변환이다.
    math::Mat4 transform{};

    /// @brief 메시가 없을 때 컬링에 쓸 local bounds이다.
    ///        메시가 있으면 CPU 메시의 bounds를 쓴다.
    math::Aabb localBounds{};

    /// @brief base color factor이다. 텍스처가 있으면 여기에 곱한다.
    math::Vec3 color{1.0f, 1.0f, 1.0f};

    /// @brief CPU 메시 요청 핸들이다. Engine::requestMesh()가 채운다.
    assets::MeshHandle mesh{};

    /// @brief CPU 이미지 요청 핸들이다. 무효면 단색으로 그린다.
    assets::TextureHandle texture{};

    /// @brief 재질 핸들이다. 유효하면 color·texture·metallic·roughness를 이 재질에서 가져온다.
    assets::MaterialHandle material{};

    /// @brief transform과 localBounds의 공간이다.
    SceneSpace space = SceneSpace::World;
};

/**
 * @brief 렌더러와 무관한 논리 씬이다.
 *
 * @note GPU 핸들을 보관하지 않는다. 렌더링 상태는 World의 SceneProxy가 가진다.
 * @note Thread safety: thread-safe하지 않다. 메인 스레드에서만 쓴다.
 */
class Scene final {
public:
    /// @brief 물체를 목록 끝에 더한다.
    void add(SceneObject object);

    /// @brief 추가된 물체 수를 반환한다.
    [[nodiscard]]
    std::size_t objectCount() const noexcept;

    /// @brief 추가 순서대로 정렬된 물체 목록을 반환한다.
    [[nodiscard]]
    std::span<const SceneObject> objects() const noexcept;

    /**
     * @brief 씬 소유 메시 핸들을 등록한다.
     *
     * 씬 언로드 시 이 핸들의 CPU 자산을 해제 대상으로 삼는다.
     *
     * @param[in] handle 등록할 메시 핸들.
     */
    void registerOwnedMesh(assets::MeshHandle handle);

    /**
     * @brief 씬 소유 텍스처 핸들을 등록한다.
     *
     * @param[in] handle 등록할 텍스처 핸들.
     */
    void registerOwnedTexture(assets::TextureHandle handle);

    /**
     * @brief 씬 소유 메시 핸들 목록을 반환한다.
     */
    [[nodiscard]]
    std::span<const assets::MeshHandle> ownedMeshes() const noexcept;

    /**
     * @brief 씬 소유 텍스처 핸들 목록을 반환한다.
     */
    [[nodiscard]]
    std::span<const assets::TextureHandle> ownedTextures() const noexcept;

    /**
     * @brief 모든 물체와 소유 핸들 등록을 비운다.
     *
     * 호출 후 ownedMeshes()/ownedTextures()는 비어 있다.
     */
    void clear();

private:
    /// @brief 추가 순서를 유지하는 논리 물체 목록이다.
    std::vector<SceneObject> objects_;

    /// @brief 씬이 소유한 메시 요청 핸들 목록이다.
    std::vector<assets::MeshHandle> ownedMeshes_;

    /// @brief 씬이 소유한 텍스처 요청 핸들 목록이다.
    std::vector<assets::TextureHandle> ownedTextures_;
};

} // namespace nxt::engine
