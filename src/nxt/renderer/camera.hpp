#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <nxt/math/frustum.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/projection.hpp>

namespace nxt::renderer {

/**
 * @brief 3-A1 카메라 계약이 거부하는 파라미터 오류이다.
 *
 * 예외를 던지지 않는다. 생성·갱신 함수가 이 값을 반환하고 호출자가 판단한다.
 * 여러 규칙을 동시에 어겨도 보고되는 값은 하나이며, 순서는
 * validateCameraParameters()에 적힌 순서로 고정된다.
 */
enum class CameraError : std::uint8_t {
    None = 0,                ///< 성공이다.
    NonFiniteParameter,      ///< eye·target·up·FOV·aspect·near·far 중 NaN 또는 무한대가 있다.
    InvalidFieldOfView,      ///< FOV가 (0, pi) 밖이다.
    InvalidAspect,           ///< aspect가 0 이하다.
    InvalidNearPlane,        ///< near 평면이 0 이하다.
    InvalidFarPlane,         ///< far 평면이 near 평면 이하다.
    DegenerateViewDirection, ///< eye와 target이 같아 시선을 정할 수 없다.
    DegenerateUpVector,      ///< up이 영 벡터이거나 시선과 평행하다.
    Count,
};

/// @brief 시선 길이의 제곱이 이 값 이하면 퇴화로 본다.
inline constexpr float kMinViewDistanceSquared = 1e-12f;

/// @brief 단위 시선과 up의 외적 길이 제곱이 이 값 이하면 평행으로 본다.
inline constexpr float kMinUpOrthogonalitySquared = 1e-12f;

/// @brief rotate()가 시선을 up 축에서 벗어날 수 있는 최대 각도이다. 89도.
inline constexpr float kMaxPitchRadians = 1.55334303f;

/// @brief zoom()이 FOV를 줄일 수 있는 하한이다. 10도.
inline constexpr float kMinZoomFieldOfViewRadians = 0.17453293f;

/// @brief zoom()이 FOV를 늘릴 수 있는 상한이다. 120도.
inline constexpr float kMaxZoomFieldOfViewRadians = 2.09439510f;

/**
 * @brief 카메라 계약을 이루는 값 전체이다.
 *
 * 기본값은 2-A5의 고정 카메라와 같은 위치·시야각이며, 유효성 검사를 통과한다.
 * 생성 시에는 이 값을 validateCameraParameters()로 검사한 뒤 Camera로 옮긴다.
 */
struct CameraParameters {
    math::Vec3 eye{0.0f, 0.0f, 4.0f};    ///< 카메라 위치이다.
    math::Vec3 target{0.0f, 0.0f, 0.0f}; ///< 바라보는 점이다. 시선은 target - eye이다.
    math::Vec3 up{0.0f, 1.0f, 0.0f};     ///< 위쪽 방향이다. 시선과 평행하지 않아야 한다.
    float fovYRadians = 1.04719755f;     ///< 세로 시야각이다. 라디안. 60도.
    float aspect = 16.0f / 9.0f;         ///< 가로/세로 비율이다. 0보다 커야 한다.
    float nearPlane = 0.1f;              ///< 가까운 평면 거리이다. 0보다 커야 한다.
    float farPlane = 100.0f;             ///< 먼 평면 거리이다. nearPlane보다 커야 한다.
};

/// @brief 3-A1 기본 카메라 파라미터이다. 유효성 검사를 통과한다.
inline constexpr CameraParameters kDefaultCameraParameters{};

/// @brief 파라미터 검증 결과이다.
struct CameraValidation {
    /// @brief 첫 번째로 위반한 규칙이다. 통과하면 None이다.
    CameraError error = CameraError::None;

    /// @brief 검증을 통과했는지 여부를 반환한다.
    [[nodiscard]]
    constexpr bool ok() const noexcept {
        return error == CameraError::None;
    }
};

namespace detail {

/// @brief 세 성분이 모두 유한한지 검사한다,
[[nodiscard]]
inline bool isFinite(const math::Vec3& value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

/**
 * @brief 투영 계약의 오류를 카메라 계약의 오류로 옮긴다.
 *
 * 두 계약은 검증 순서가 같으므로 이름이 같은 값으로 1:1 대응한다. 열거형을
 * 직접 캐스팅하지 않고 switch로 옮겨, 한쪽에 값이 늘어나면 컴파일 경고로
 * 드러나게 한다.
 */
[[nodiscard]]
inline CameraError toCameraError(ProjectionError error) noexcept {
    switch (error) {
        case ProjectionError::None:
        case ProjectionError::Count:
            return CameraError::None;
        case ProjectionError::NonFiniteParameter:
            return CameraError::NonFiniteParameter;
        case ProjectionError::InvalidFieldOfView:
            return CameraError::InvalidFieldOfView;
        case ProjectionError::InvalidAspect:
            return CameraError::InvalidAspect;
        case ProjectionError::InvalidNearPlane:
            return CameraError::InvalidNearPlane;
        case ProjectionError::InvalidFarPlane:
            return CameraError::InvalidFarPlane;
    }
    return CameraError::None;
}

/**
 * @brief 단위 축 주위로 벡터를 회전한다 (로드리게스 공식).
 *
 * math::rotationX/Y/Z는 월드 축 전용이라 임의 축이 필요한 카메라 회전에는 쓸 수
 * 없다. 축이 정규화되어 있다고 가정하며 검사하지 않는다. view 행렬과 같은
 * 오른손 규약을 따른다.
 *
 * @param[in] value   회전할 벡터.
 * @param[in] axis    정규화된 회전축.
 * @param[in] radians 회전 각도. 라디안.
 * @return 회전된 벡터.
 */
[[nodiscard]]
inline math::Vec3 rotateAroundAxis(const math::Vec3& value, const math::Vec3& axis, float radians) noexcept {
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return (value * cosine) + (math::cross(axis, value) * sine) + (axis * (math::dot(axis, value) * (1.0f - cosine)));
}

} // namespace detail

/**
 * @brief 카메라 파라미터를 검증한다.
 *
 * 규칙과 보고 순서는 다음과 같다. 앞의 규칙을 어기면 뒤의 규칙은 보지 않는다.
 *
 * 1. eye·target·up·FOV·aspect·near·far가 모두 유한해야 한다.
 * 2. FOV는 0보다 크고 pi보다 작아야 한다.
 * 3. aspect는 0보다 커야 한다.
 * 4. near는 0보다 커야 한다.
 * 5. far는 near보다 커야 한다.
 * 6. eye와 target의 거리가 kMinViewDistanceSquared보다 커야 한다.
 * 7. up은 영 벡터가 아니고, 단위 시선과 수직에서 충분히 벗어나야 한다.
 *
 * GPU를 건드리지 않고 난수를 쓰지 않으므로 같은 입력에서 항상 같은 결과가 나온다.
 *
 * @param[in] parameters 검사할 파라미터.
 * @return 첫 번째로 위반한 규칙. 모두 만족하면 ok()가 true이다.
 */
[[nodiscard]]
inline CameraValidation validateCameraParameters(const CameraParameters& parameters) noexcept {
    if (!detail::isFinite(parameters.eye) || !detail::isFinite(parameters.target) || !detail::isFinite(parameters.up) ||
        !std::isfinite(parameters.fovYRadians) || !std::isfinite(parameters.aspect) ||
        !std::isfinite(parameters.nearPlane) || !std::isfinite(parameters.farPlane)) {
        return {CameraError::NonFiniteParameter};
    }

    // 투영 파라미터 규칙은 Projection 계약 한 곳에 둔다. 검사 순서와 오류 이름은
    // 3-A1 그대로이며, ProjectionError를 CameraError로 옮겨 기존 호출자 계약을 지킨다.
    const ProjectionValidation projectionValidation = validateProjectionParameters(
        ProjectionParameters{parameters.fovYRadians, parameters.aspect, parameters.nearPlane, parameters.farPlane});
    if (!projectionValidation.ok()) {
        return {detail::toCameraError(projectionValidation.error)};
    }

    // 3-A1의 시선·up 퇴화 규칙은 투영 규칙 뒤에 남는다. 3-B1이 투영 검증만
    // Projection 계약으로 옮기면서 이 두 검사를 빠뜨리면, lookAt()이 0으로 나누는
    // 카메라가 validate()를 통과한다.
    const math::Vec3 forward = parameters.target - parameters.eye;
    const float forwardLengthSquared = math::lengthSquared(forward);
    if (!(forwardLengthSquared > kMinViewDistanceSquared)) {
        return {CameraError::DegenerateViewDirection};
    }

    const float upLengthSquared = math::lengthSquared(parameters.up);
    if (!(upLengthSquared > 0.0f)) {
        return {CameraError::DegenerateUpVector};
    }

    const math::Vec3 unitForward = forward / std::sqrt(forwardLengthSquared);
    const math::Vec3 unitUp = parameters.up / std::sqrt(upLengthSquared);
    if (!(math::lengthSquared(math::cross(unitForward, unitUp)) > kMinUpOrthogonalitySquared)) {
        return {CameraError::DegenerateUpVector};
    }

    return {};
}

/**
 * @brief 3D 카메라이다. 위치·바라보는 방향·up·평면 거리·FOV·aspect를 값으로 가진다.
 *
 * 오른손 좌표계에서 -Z를 바라보고 Y축이 위쪽이며, view 행렬은 math::lookAt으로
 * 만든다. view·projection 계산은 순수 함수이고 난수나 스레드를 쓰지 않으므로
 * 같은 값에서 항상 같은 행렬이 나온다.
 *
 * @note 값 타입이다. Engine이 하나를 소유하고, 앱이 이동·회전·줌을 적용하며,
 *       Engine이 리사이즈 때 aspect를 갱신한다.
 * @note view·projection 행렬을 캐시하지 않는다. move()·rotate()·zoom() 뒤 첫
 *       view() 호출이 바뀐 값으로 계산되므로 별도의 갱신 호출이 필요 없다.
 * @note view()·projection()은 파라미터가 유효하다고 가정한다. 생성은
 *       createCamera()로 하고, 필드를 직접 바꾼 뒤에는 validate()로 확인한다.
 */
struct Camera {
    /// @brief 카메라 위치이다.
    math::Vec3 eye = kDefaultCameraParameters.eye;

    /// @brief 바라보는 점이다.
    math::Vec3 target = kDefaultCameraParameters.target;

    /// @brief 위쪽 방향이다. 시선과 평행하지 않아야 한다.
    math::Vec3 up = kDefaultCameraParameters.up;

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
    CameraParameters parameters() const noexcept {
        return CameraParameters{eye, target, up, fovYRadians, aspect, nearPlane, farPlane};
    }

    /// @brief 현재 필드가 계약을 만족하는지 검사한다.
    [[nodiscard]]
    CameraValidation validate() const noexcept {
        return validateCameraParameters(parameters());
    }

    /**
     * @brief 종횡비를 갱신한다.
     *
     * 유효하지 않은 값은 반영하지 않고 이전 aspect를 유지한다.
     *
     * @param[in] value 새 종횡비.
     * @return 성공하면 None, 실패하면 위반한 규칙.
     */
    [[nodiscard]]
    CameraError setAspect(float value) noexcept {
        if (!std::isfinite(value)) {
            return CameraError::NonFiniteParameter;
        }
        if (!(value > 0.0f)) {
            return CameraError::InvalidAspect;
        }
        aspect = value;
        return CameraError::None;
    }

    /**
     * @brief 카메라를 월드 축 방향으로 이동한다.
     *
     * eye와 target을 같은 양만큼 옮기므로 시선 방향·거리·up은 그대로다.
     * view()는 캐시 없이 현재 값에서 계산하므로 다음 호출에 곧바로 반영된다.
     *
     * @param[in] offset 월드 축 기준 이동량.
     * @return 성공하면 None. 비유한 값이거나 옮긴 결과가 계약을 어기면 실패하며
     *         카메라는 바뀌지 않는다.
     */
    [[nodiscard]]
    CameraError move(const math::Vec3& offset) noexcept {
        if (!detail::isFinite(offset)) {
            return CameraError::NonFiniteParameter;
        }

        CameraParameters next = parameters();
        next.eye = eye + offset;
        next.target = target + offset;

        const CameraValidation validation = validateCameraParameters(next);
        if (!validation.ok()) {
            return validation.error;
        }

        eye = next.eye;
        target = next.target;
        return CameraError::None;
    }

    /**
     * @brief 카메라 위치를 고정하고 시선 방향을 회전한다.
     *
     * yaw는 up 축 둘레로 적용하고, 이어서 pitch를 회전한 시선의 오른쪽 축 둘레로
     * 적용한다 (yaw → pitch). eye와 target 사이 거리는 유지한다. pitch는 시선이
     * up과 평행해져 lookAt이 퇴화하지 않도록 ±kMaxPitchRadians로 제한한다.
     *
     * @param[in] yawRadians   좌우 회전 각도. 라디안. 양수면 오른쪽에서 왼쪽으로 돈다.
     * @param[in] pitchRadians 위아래 회전 각도. 라디안. 양수면 위를 본다.
     * @return 성공하면 None. 비유한 입력, 현재 계약 위반, 회전 결과 위반이면
     *         실패하며 카메라는 바뀌지 않는다.
     */
    [[nodiscard]]
    CameraError rotate(float yawRadians, float pitchRadians) noexcept {
        if (!std::isfinite(yawRadians) || !std::isfinite(pitchRadians)) {
            return CameraError::NonFiniteParameter;
        }

        const CameraValidation current = validate();
        if (!current.ok()) {
            return current.error;
        }

        const math::Vec3 offset = target - eye;
        const float distance = math::length(offset);
        const math::Vec3 upAxis = up / math::length(up);

        math::Vec3 forward = detail::rotateAroundAxis(offset / distance, upAxis, yawRadians);

        math::Vec3 right = math::cross(forward, upAxis);
        const float rightLengthSquared = math::lengthSquared(right);
        if (!(rightLengthSquared > kMinUpOrthogonalitySquared)) {
            return CameraError::DegenerateUpVector;
        }
        right = right / std::sqrt(rightLengthSquared);

        // 현재 고도에 요청한 pitch를 더한 뒤 한계로 자른다. 큰 pitch 한 번으로도
        // 시선이 up과 평행해지지 않게 하는 것이 목적이다.
        const float elevation = std::asin(std::clamp(math::dot(forward, upAxis), -1.0f, 1.0f));
        const float limitedElevation = std::clamp(elevation + pitchRadians, -kMaxPitchRadians, kMaxPitchRadians);
        forward = detail::rotateAroundAxis(forward, right, limitedElevation - elevation);

        CameraParameters next = parameters();
        next.target = eye + (forward * distance);

        const CameraValidation validation = validateCameraParameters(next);
        if (!validation.ok()) {
            return validation.error;
        }

        target = next.target;
        return CameraError::None;
    }

    /**
     * @brief FOV를 delta만큼 바꿔 확대·축소한다.
     *
     * FOV가 작아지면 확대, 커지면 축소다. 결과는
     * [kMinZoomFieldOfViewRadians, kMaxZoomFieldOfViewRadians]로 제한하므로
     * 유효 범위 밖으로 나가지 않는다.
     *
     * @param[in] deltaRadians FOV 변화량. 라디안. 양수면 축소다.
     * @return 성공하면 None. 비유한 입력이면 실패하며 FOV는 바뀌지 않는다.
     */
    [[nodiscard]]
    CameraError zoom(float deltaRadians) noexcept {
        if (!std::isfinite(deltaRadians)) {
            return CameraError::NonFiniteParameter;
        }

        CameraParameters next = parameters();
        next.fovYRadians =
            std::clamp(fovYRadians + deltaRadians, kMinZoomFieldOfViewRadians, kMaxZoomFieldOfViewRadians);

        const CameraValidation validation = validateCameraParameters(next);
        if (!validation.ok()) {
            return validation.error;
        }

        fovYRadians = next.fovYRadians;
        return CameraError::None;
    }

    /// @brief 월드 -> 뷰 변환이다.
    [[nodiscard]]
    math::Mat4 view() const noexcept {
        return math::lookAt(eye, target, up);
    }

    /// @brief 뷰 -> clip 변환이다.
    [[nodiscard]]
    math::Mat4 projection() const noexcept {
        return Projection{fovYRadians, aspect, nearPlane, farPlane}.matrix();
    }

    /// @brief 월드 -> clip 변환이다.
    [[nodiscard]]
    math::Mat4 viewProjection() const noexcept {
        return projection() * view();
    }

    /// @brief 실제 변환에서 추출한 월드 공간 프러스텀이다.
    [[nodiscard]]
    math::Frustum frustum() const noexcept {
        return math::Frustum::fromViewProjection(viewProjection());
    }
};

/**
 * @brief 창·스왑체인의 픽셀 크기에서 종횡비를 계산해 카메라에 반영한다.
 *
 * 리사이즈 경로가 쓰는 aspect 갱신 함수이다. 가로나 세로가 0이면 그릴 영역이
 * 없다는 뜻이므로 아무것도 바꾸지 않고 InvalidAspect를 돌려준다. 이때 카메라는
 * 이전 aspect를 유지하므로, 최소화 중에 마지막 유효 비율로 계속 그릴 수 있다.
 *
 * @param[in,out] camera 갱신할 카메라.
 * @param[in]     width  새 가로 픽셀 수.
 * @param[in]     height 새 세로 픽셀 수.
 * @return 성공하면 None. 실패하면 카메라는 이전 aspect를 유지한다.
 */
[[nodiscard]]
inline CameraError setAspectFromSize(Camera& camera, std::uint32_t width, std::uint32_t height) noexcept {
    if ((width == 0) || (height == 0)) {
        return CameraError::InvalidAspect;
    }
    return camera.setAspect(static_cast<float>(width) / static_cast<float>(height));
}

/// @brief 카메라 생성 결과이다.
struct CameraCreateResult {
    /// @brief 첫 번째로 위반한 규칙이다. 통과하면 None이다.
    CameraError error = CameraError::None;

    /// @brief 생성된 카메라이다. ok()과 false이면 기본값일 뿐이므로 쓰지 않는다.
    Camera camera{};

    /// @brief 생성에 성공했는지 여부를 반환한다.
    [[nodiscard]]
    constexpr bool ok() const noexcept {
        return error == CameraError::None;
    }
};

/**
 * @brief 파라미터를 검증한 뒤 카메라를 만든다.
 *
 * 검증에 실패하면 카메라를 만들지 않고 위반한 규칙만 보고한다. 호출자가 잘못된
 * 카메라를 들고 프레임을 그리는 경로를 만들지 않기 위한 유일한 생성 경로이다.
 *
 * @param[in] parameters 생성할 카메라의 파라미터.
 * @return 성공하면 error가 None이고 camera가 유효하다.
 */
[[nodiscard]]
inline CameraCreateResult createCamera(const CameraParameters& parameters) noexcept {
    const CameraValidation validation = validateCameraParameters(parameters);
    if (!validation.ok()) {
        CameraCreateResult failed;
        failed.error = validation.error;
        return failed;
    }

    return CameraCreateResult{
        .error = CameraError::None,
        .camera =
            Camera{
                .eye = parameters.eye,
                .target = parameters.target,
                .up = parameters.up,
                .fovYRadians = parameters.fovYRadians,
                .aspect = parameters.aspect,
                .nearPlane = parameters.nearPlane,
                .farPlane = parameters.farPlane,
            },
    };
}

} // namespace nxt::renderer
