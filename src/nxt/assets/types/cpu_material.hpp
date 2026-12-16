#pragma once

#include <array>
#include <nxt/assets/types/asset_type.hpp>
#include <string>

namespace nxt::assets {

/**
 * @brief 재질 하나에 대한 CPU 서술이다.
 *
 * 값의 단위와 색 공간:
 * - baseColorFactor는 linear RGBA이며 각 성분은 0~1이다. 알파는 불투명 렌더링에서
 *   쓰지 않고 그대로 보관한다.
 * - baseColorTexture는 sRGB 이미지다. Vulkan 샘플러가 읽을 때 linear로 변환하므로
 *   셰이더는 변환된 값을 받는다.
 * - 스왑체인은 sRGB 형식을 우선 선택하므로 출력 인코딩도 하드웨어가 맡는다.
 *   셰이더에 명시 변환을 넣지 않는다 (4-B1 확정).
 *
 * @note 값 타입이다. MaterialRegistry가 슬롯별로 소유한다.
 */
struct MaterialDesc {
    /// @brief 재질 이름이다. 식별용이며 렌더링에 쓰지 않는다.
    std::string name;

    /// @brief base color factor (linear RGBA).
    std::array<float, 4> baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};

    /// @brief 금속성이다. 0~1. 조명 셰이딩은 4-B3에서 쓴다.
    float metallic{0.0f};

    /// @brief 거칠기이다. 0~1. 조명 셰이딩은 4-B3에서 쓴다.
    float roughness{1.0f};

    /// @brief base color 텍스처의 CPU 요청 핸들이다. 무효면 단색으로 그린다.
    TextureHandle baseColorTexture{};
};

} // namespace nxt::assets
