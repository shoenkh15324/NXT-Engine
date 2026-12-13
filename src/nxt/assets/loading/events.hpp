#pragma once

#include <nxt/assets/gltf/gltf_contract.hpp>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/event/event.hpp>

namespace nxt::assets {

/**
 * @brief 메시 파싱 잡이 끝났음을 알리는 이벤트 payload이다.
 *
 * 가변 길이 데이터나 빌린 포인터를 넣지 않는다. CPU 결과는 요청 전용 저장소에
 * 있고, 이 이벤트는 "소비해도 된다"는 핸들만 나른다.
 */
struct MeshLoadCompleted {
    /// @brief 완료된 요청의 세대 핸들이다.
    MeshHandle handle{};

    /// @brief 성공이면 None, 실패면 로더가 분류한 오류이다.
    gltf::GltfError error{gltf::GltfError::None};

    /// @brief 요청 시점의 씬 세대이다. 씬 전환 시 늦은 완료를 식별한다.
    uint32_t sceneGeneration{0};
};

/**
 * @brief 텍스처 디코딩 잡이 끝났음을 알리는 이벤트 payload이다.
 *
 * CpuImage는 요청 전용 저장소에 있고, 이 이벤트는 핸들과 오류 코드만 나른다.
 */
struct TextureLoadCompleted {
    /// @brief 완료된 텍스처 요청의 세대 핸들이다.
    TextureHandle handle{};

    /// @brief 성공이면 None, 실패면 로더가 분류한 오류이다.
    texture::TextureError error{texture::TextureError::None};

    /// @brief 요청 시점의 씬 세대이다. 씬 전환 시 늦은 완료를 식별한다.
    uint32_t sceneGeneration{0};
};

static_assert(nxt::core::event::EventPayloadType<MeshLoadCompleted>,
              "MeshLoadCompleted는 64바이트 이하의 trivially copyable payload여야 한다.");

static_assert(nxt::core::event::EventPayloadType<TextureLoadCompleted>,
              "TextureLoadCompleted는 64바이트 이하의 trivially copyable payload여야 한다.");

} // namespace nxt::assets
