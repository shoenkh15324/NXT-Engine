#pragma once

#include <nxt/graphics/rhi/common/enums.hpp>
#include <nxt/graphics/rhi/common/handle.hpp>

namespace nxt::graphics::rhi {

class Device;

/// @brief Sampler를 다른 종류의 리소스와 구분하기 위한 빈 태그이다.
struct SamplerTag {};

/**
 * @brief 텍스처를 읽는 방식을 정하는 객체이다.
 *
 * 이미지와 달리 sampler는 메모리를 갖지 않고 읽기 규칙만 갖는다. descriptor set의
 * combined image sampler 바인딩에서 image view와 함께 쓰인다.
 *
 * @note 값 핸들이다. vk 핸들 외에 자체 상태가 없다.
 * @note 소유권이 없다. createSampler()가 만들고 destroySampler()가 해제한다.
 */
using Sampler = ResourceHandle<SamplerTag>;

/**
 * @brief sampler를 만드는 데 필요한 설정이다.
 *
 * 2-B는 base color 텍스처 하나만 다루므로 anisotropy·compare·LOD bias는 넣지 않는다.
 * 밉 단계 선택은 `mipmapMode`가 정하고, 밉이 하나뿐인 이미지는 자동으로 0단계를 쓴다.
 */
struct SamplerDesc {
    /// @brief 확대할 때 채우는 방식이다.
    Filter magFilter = Filter::Linear;

    /// @brief 축소할 때 채우는 방식이다.
    Filter minFilter = Filter::Linear;

    /// @brief 두 밉 단계 사이를 고르는 방식이다.
    MipmapMode mipmapMode = MipmapMode::Linear;

    /// @brief U가 범위를 벗어날 때 읽는 방식이다.
    AddressMode addressU = AddressMode::Repeat;

    /// @brief V가 범위를 벗어날 때 읽는 방식이다.
    AddressMode addressV = AddressMode::Repeat;

    /// @brief W가 범위를 벗어날 때 읽는 방식이다. 3D 볼륨 텍스처의 z축에 쓴다.
    AddressMode addressW = AddressMode::Repeat;

    /// @brief 깊이 비교 샘플러로 쓸지 여부이다. true면 compareOp로 비교한다.
    bool compareEnabled = false;

    /// @brief compareEnabled가 true일 때, 텍셀 값과 비교할 때 쓰는 연산이다.
    CompareOp compareOp = CompareOp::Less;
};

/**
 * @brief sampler를 만든다.
 *
 * @param[in] device sampler를 만들 디바이스.
 * @param[in] desc   필터와 wrap 설정.
 * @return 만들어진 sampler.
 */
[[nodiscard]]
Sampler createSampler(const Device& device, const SamplerDesc& desc);

/**
 * @brief sampler를 해제한다.
 *
 * 이 sampler를 참조하는 descriptor set이 남아 있으면 안 된다 — set을 먼저 해제한다.
 *
 * @param[in] device  sampler를 만든 디바이스.
 * @param[in] sampler 해제할 sampler.
 */
void destroySampler(const Device& device, const Sampler& sampler);

} // namespace nxt::graphics::rhi
