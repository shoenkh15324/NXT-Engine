#pragma once

#include <cstddef>
#include <deque>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_material.hpp>
#include <nxt/core/handle/handle_manager.hpp>
#include <utility>

namespace nxt::engine {

/**
 * @brief CPU 재질 서술을 세대 핸들로 소유한다.
 *
 * GPU 표현(descriptor·uniform)은 renderer가 소유한다 (4-B2). 이 클래스는
 * 게시 시점에 스냅샷으로 복사해 넘기는 CPU 쪽만 다룬다.
 *
 * @note Thread safety: thread-safe하지 않다. 메인 스레드에서만 쓴다.
 */
class MaterialRegistry {
public:
    /**
     * @brief 재질을 등록하고 핸들을 반환한다.
     * @return 등록된 핸들. 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    assets::MaterialHandle add(assets::MaterialDesc desc) {
        const assets::MaterialHandle handle = handles_.create();
        if (!handle.valid()) {
            return handle;
        }
        if (materials_.size() <= handle.index()) {
            materials_.resize(handle.index() + 1);
        }
        materials_[handle.index()] = std::move(desc);
        ++count_;
        return handle;
    }

    /**
     * @brief 핸들의 서술을 반환한다.
     * @return 유효한 핸들이면 서술 포인터, 아니면 nullptr.
     * @note 포인터는 다음 add()/destroy()까지만 유효하다. 게시 시점에 즉시 복사할 것.
     */
    [[nodiscard]]
    const assets::MaterialDesc* find(assets::MaterialHandle handle) const noexcept {
        if (!handles_.contains(handle)) {
            return nullptr;
        }
        return &materials_[handle.index()];
    }

    /**
     * @brief 재질을 해제한다. 해제된 핸들은 이후 find()에서 nullptr이다.
     * @return 해제했으면 true.
     */
    bool destroy(assets::MaterialHandle handle) noexcept {
        if (!handles_.destroy(handle)) {
            return false;
        }
        materials_[handle.index()] = assets::MaterialDesc{};
        --count_;
        return true;
    }

    /// @brief 살아 있는 재질 수를 반환한다.
    [[nodiscard]]
    std::size_t count() const noexcept {
        return count_;
    }

private:
    nxt::core::handle::HandleManager<assets::MaterialTag> handles_;
    std::deque<assets::MaterialDesc> materials_;
    std::size_t count_{0};
};

} // namespace nxt::engine
