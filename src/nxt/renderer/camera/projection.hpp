#pragma once

#include <cmath>
#include <cstdint>
#include <nxt/math/mat4.hpp>

namespace nxt::renderer {

/**
 * @brief 3-B1 투영 계약이 거부하는 파라미터 오류이다.
 *
 * 예외를 던지지 않는다. 생성·검증 함수가 이 값을 반환하고 호출자가 판단한다.
 * 여러 규칙을 동시에 어겨도 보고되는 값은 하나이며, 순서는
 * validateProjectionParameters()에 적힌 순서로 고정된다.
 */
enum class ProjectionError : std::uint8_t {
    None = 0,           ///< 성공이다.
    NonFiniteParameter, ///< FOV·aspect·near·far 중 NaN 또는 무한대가 있다.
    InvalidFieldOfView, ///< FOV가 (0, pi) 밖이다.
    InvalidAspect,      ///< aspect가 0 이하다.
    InvalidNearPlane,   ///< near 평면이 0 이하다.
    InvalidFarPlane,    ///< far 평면이 near 평면 이하다.
    Count,
};

/// @brief 원주율이다. FOV 상한 검사에 쓴다.
inline constexpr float kPiRadians = 3.14159265358979323846f;

/**
 * @brief 원근 투영 계약을 이루는 값이다.
 *
 * 기본값은 3-A1 카메라 기본값과 같고 유효성 검사를 통과한다. 생성 시에는 이
 * 값을 validateProjectionParameters()로 검사한 뒤 Projection으로 옮긴다.
 */
struct ProjectionParameters {
    float fovYRadians = 1.04719755f; ///< 세로 시야각이다. 라디안. 60도.
    float aspect = 16.0f / 9.0f;     ///< 가로/세로 비율이다. 0보다 커야 한다.
    float nearPlane = 0.1f;          ///< 가까운 평면 거리이다. 0보다 커야 한다.
    float farPlane = 100.0f;         ///< 먼 평면 거리이다. nearPlane보다 커야 한다.
};

/// @brief 3-B1 기본 투영 파라미터이다. 유효성 검사를 통과한다.
inline constexpr ProjectionParameters kDefaultProjectionParameters{};

/// @brief 투영 파라미터 검증 결과이다.
struct ProjectionValidation {
    /// @brief 첫 번째로 위반한 규칙이다. 통과하면 None이다.
    ProjectionError error = ProjectionError::None;

    /// @brief 검증을 통과했는지 여부를 반환한다.
    [[nodiscard]]
    constexpr bool ok() const noexcept {
        return error == ProjectionError::None;
    }
};

/**
 * @brief 투영 파라미터를 검증한다.
 *
 * 규칙과 보고 순서는 다음과 같다. 앞의 규칙을 어기면 뒤의 규칙은 보지 않는다.
 *
 * 1. FOV·aspect·near·far가 모두 유한해야 한다.
 * 2. FOV는 0보다 크고 pi보다 작아야 한다.
 * 3. aspect는 0보다 커야 한다.
 * 4. near는 0보다 커야 한다.
 * 5. far는 near보다 커야 한다.
 *
 * GPU를 건드리지 않고 난수를 쓰지 않으므로 같은 입력에서 항상 같은 결과가 나온다.
 *
 * @param[in] parameters 검사할 파라미터.
 * @return 첫 번째로 위반한 규칙. 모두 만족하면 ok()가 true이다.
 */
[[nodiscard]]
inline ProjectionValidation validateProjectionParameters(const ProjectionParameters& parameters) noexcept {
    if (!std::isfinite(parameters.fovYRadians) || !std::isfinite(parameters.aspect) ||
        !std::isfinite(parameters.nearPlane) || !std::isfinite(parameters.farPlane)) {
        return {ProjectionError::NonFiniteParameter};
    }

    if (!(parameters.fovYRadians > 0.0f) || !(parameters.fovYRadians < kPiRadians)) {
        return {ProjectionError::InvalidFieldOfView};
    }

    if (!(parameters.aspect > 0.0f)) {
        return {ProjectionError::InvalidAspect};
    }

    if (!(parameters.nearPlane > 0.0f)) {
        return {ProjectionError::InvalidNearPlane};
    }

    if (!(parameters.farPlane > parameters.nearPlane)) {
        return {ProjectionError::InvalidFarPlane};
    }

    return {};
}

/**
 * @brief 원근 투영 계약을 이루는 값 전체이다. FOV·aspect·near·far를 값으로 가진다.
 *
 * 오른손 좌표계(카메라가 -Z를 봄)와 Vulkan 클립 공간(y 아래쪽, 깊이 [0, 1])을
 * 따른다. matrix()는 순수 함수이고 난수나 스레드를 쓰지 않으므로 같은 값에서
 * 항상 같은 행렬이 나온다.
 *
 * @note 값 타입이다. 생성은 createProjection()으로 하고, 필드를 직접 바꾼 뒤에는
 *       validate()로 확인한다.
 * @note matrix()는 파라미터가 유효하다고 가정한다.
 */
struct Projection {
    /// @brief 세로 시야각이다. 라디안.
    float fovYRadians = kDefaultProjectionParameters.fovYRadians;

    /// @brief 가로/세로 비율이다.
    float aspect = kDefaultProjectionParameters.aspect;

    /// @brief 가까운 평면 거리이다.
    float nearPlane = kDefaultProjectionParameters.nearPlane;

    /// @brief 먼 평면 거리이다.
    float farPlane = kDefaultProjectionParameters.farPlane;

    /// @brief 현재 필드를 파라미터 집합으로 복사한다.
    [[nodiscard]]
    ProjectionParameters parameters() const noexcept {
        return ProjectionParameters{fovYRadians, aspect, nearPlane, farPlane};
    }

    /// @brief 현재 필드가 계약을 만족하는지 검사이다.
    [[nodiscard]]
    ProjectionValidation validate() const noexcept {
        return validateProjectionParameters(parameters());
    }

    /**
     * @brief 뷰 -> clip 원근 투영 행렬을 만든다.
     *
     * math::perspective()에 값을 그대로 넘긴다. 행렬은 열 우선이면 uniform
     * buffer에 그대로 올릴 수 있다.
     */
    [[nodiscard]]
    math::Mat4 matrix() const noexcept {
        return math::perspective(fovYRadians, aspect, nearPlane, farPlane);
    }
};

/// @brief 투영 생성 결과이다.
struct ProjectionCreateResult {
    /// @brief 첫 번째로 위반한 규칙이다. 통과하면 None이다.
    ProjectionError error = ProjectionError::None;

    /// @brief 생성된 투영이다. ok()가 false면 기본값일 뿐이므로 쓰지 않는다.
    Projection projection{};

    /// @brief 생성에 성공했는지 여부를 반환한다.
    [[nodiscard]]
    constexpr bool ok() const noexcept {
        return error == ProjectionError::None;
    }
};

/**
 * @brief 파라미터를 검증한 뒤 투영을 만든다.
 *
 * 검증에 실패하면 투영을 만들지 않고 위반한 규칙만 보고한다. 호출자가 잘못된
 * 투영 행렬을 들고 프레임을 그리는 경로를 만들지 않기 위한 유일한 생성 경로이다.
 *
 * @param[in] parameters 생성할 투영의 파라미터.
 * @return 성공하면 error가 None이고 projection이 유효하다.
 */
[[nodiscard]]
inline ProjectionCreateResult createProjection(const ProjectionParameters& parameters) noexcept {
    const ProjectionValidation validate = validateProjectionParameters(parameters);
    if (!validate.ok()) {
        ProjectionCreateResult failed;
        failed.error = validate.error;
        return failed;
    }

    return ProjectionCreateResult{
        .error = ProjectionError::None,
        .projection =
            Projection{
                .fovYRadians = parameters.fovYRadians,
                .aspect = parameters.aspect,
                .nearPlane = parameters.nearPlane,
                .farPlane = parameters.farPlane,
            },
    };
}

} // namespace nxt::renderer
