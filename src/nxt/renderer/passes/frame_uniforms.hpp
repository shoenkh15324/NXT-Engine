#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>

namespace nxt::renderer {

/**
 * @brief 프레임 공통 uniform의 descriptor set 번호이다 (4-B2).
 *
 * scene.vert의 `layout(set = 0, binding = 0) uniform FrameUniforms`와 같아야
 * 한다. 재질(base color 텍스처)은 그 다음 set을 쓴다 (texture_sampler.hpp의
 * kBaseColorTextureSet = 1).
 */
inline constexpr std::uint32_t kFrameUniformSet = 0;

/// @brief 프레임 공통 uniform block의 binding 번호이다. scene.vert와 같아야 한다.
inline constexpr std::uint32_t kFrameUniformBinding = 0;

/**
 * @brief 프레임 공통 uniform을 몇 슬롯 두는지이다 (4-B2).
 *
 * 프레임 레인마다 한 슬롯씩 쓰고, 레인을 다시 쓸 때는 그 레인의 이전 제출이
 * fence로 끝난 뒤이므로 in-flight 제출과 경쟁하지 않는다. 레인 수(보통 2~3)보다
 * 넉넉히 잡는다. EnvironmentPass의 그리드 uniform 슬롯과 같은 수다.
 */
inline constexpr std::size_t kFrameUniformSlots = 16;

/**
 * @brief 한 프레임의 카메라·조명을 담는 uniform block이다 (4-B2, 256바이트).
 *
 * scene.vert의 `layout(set = 0, binding = 0) uniform FrameUniforms`와 같은
 * std140 배치여야 한다. mat4 세 개가 offset 0/64/128(16바이트 정렬 64바이트)을
 * 차지하고 vec4 네 개가 192/208/224/240에 온다.
 *
 * 조명 값은 engine의 방향광 서술과 ambient로 채운다.
 *
 * @note 값 타입이다. ScenePass가 프레임마다 하나를 만들어 레인 슬롯에 복사한다.
 */
struct alignas(16) FrameUniforms {
    /// @brief 월드 -> 뷰 변환이다.
    math::Mat4 view{};

    /// @brief 뷰 -> clip 변환이다.
    math::Mat4 projection{};

    /// @brief 월드 -> clip 변환이다. projection x view를 한 번만 곱해 둔다.
    math::Mat4 viewProjection{};

    /// @brief xyz는 표면에서 광원으로 향하는 단위 벡터, w는 세기이다.
    math::Vec4 lightDirection{};

    /// @brief rgb는 선형 광원 색, w는 ambient 세기이다.
    math::Vec4 lightColor{};

    /// @brief xyz는 월드 공간 카메라 위치, w는 IBL pre-filtered 최대 LOD이다 (ScenePass가 record 시 덮어씀).
    math::Vec4 cameraPosition{};

    /// @brief rgb는 선형 ambient 조도, w는 offscreen R/B 스왑 플래그.
    math::Vec4 ambient{};
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(offsetof(FrameUniforms, view) == 0, "view는 offset 0에 있어야 한다.");
static_assert(offsetof(FrameUniforms, projection) == 64, "projection은 offset 64에 있어야 한다.");
static_assert(offsetof(FrameUniforms, viewProjection) == 128, "viewProjection은 offset 128에 있어야 한다.");
static_assert(offsetof(FrameUniforms, lightDirection) == 192, "lightDirection은 offset 192에 있어야 한다.");
static_assert(offsetof(FrameUniforms, lightColor) == 208, "lightColor는 offset 208에 있어야 한다.");
static_assert(offsetof(FrameUniforms, cameraPosition) == 224, "cameraPosition은 offset 224에 있어야 한다.");
static_assert(offsetof(FrameUniforms, ambient) == 240, "ambient는 offset 240에 있어야 한다.");
static_assert(sizeof(FrameUniforms) == 256, "프레임 공통 uniform은 256바이트여야 한다.");
static_assert(alignof(FrameUniforms) == 16, "프레임 공통 uniform은 16바이트 정렬이어야 한다.");

/// @brief 프레임 공통 uniform block의 바이트 크기이다. uniform buffer 크기와 같아야 한다.
inline constexpr std::uint32_t kFrameUniformSize = static_cast<std::uint32_t>(sizeof(FrameUniforms));

struct FrameContext;

/**
 * @brief 이번 프레임의 카메라 값으로 uniform 내용을 만든다 (4-B2).
 *
 * viewProjection을 한 번만 곱해 두고, 카메라 위치는 inverse(view)의 원점 변환으로
 * 구한다. 조명과 ambient는 FrameContext 값을 그대로 옮긴다. cameraPosition.w는
 * 여기서 0으로 두고 ScenePass가 프레임 기록 시 IBL 최대 LOD로 덮어쓴다 (5-D2).
 *
 * @param[in] context 이번 프레임의 뷰·투영 행렬.
 * @return 채운 프레임 공통 uniform.
 */
[[nodiscard]]
FrameUniforms makeFrameUniforms(const FrameContext& context) noexcept;

} // namespace nxt::renderer
