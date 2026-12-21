#include <algorithm>
#include <cmath>
#include <limits.h>
#include <nxt/renderer/shadow/shadow_matrix.hpp>
#include <nxt/renderer/world/world.hpp>

namespace nxt::renderer {

namespace {

constexpr float kMinShadowExtent = 1.0e-3f;
constexpr float kMinDirectionLengthSquared = 1.0e-12f;
constexpr float kShadowDepthPadding = 0.05f;

struct SnappedAxis {
    float center{0.0f};
    float halfExtent{0.0f};
    float texelSize{0.0f};
};

[[nodiscard]]
SnappedAxis snapAxis(float minValue, float maxValue, std::uint32_t shadowSize) noexcept {
    const float extent = std::max(maxValue - minValue, kMinShadowExtent);
    const float initialTexel = extent / static_cast<float>(shadowSize);
    // 스냅으로 중심이 반 텍셀 이하 이동해도 씬이 잘리지 않도록 양쪽에 한 텍셀 씩
    // 여유를 둔다. 텍셀 크기도 확장된 범위 기준으로 다시 계산한다.
    const float expandedExtent = extent + (2.0f * initialTexel);
    const float texel = expandedExtent / static_cast<float>(shadowSize);
    const float rawCenter = (minValue + maxValue) * 0.5f;
    const float snappedCenter = std::floor((rawCenter / texel) + 0.5f) * texel;
    return SnappedAxis{snappedCenter, expandedExtent * 0.5f, texel};
}

[[nodiscard]]
math::Mat4 makeOrthographicOffCenter(float left, float right, float bottom, float top, float nearPlane,
                                     float farPlane) noexcept {
    math::Mat4 result{};
    result(0, 0) = 2.0f / (right - left);
    result(0, 3) = -(right + left) / (right - left);
    result(1, 1) = -2.0f / (top - bottom);
    result(1, 3) = (top + bottom) / (top - bottom);
    result(2, 2) = 1.0f / (nearPlane - farPlane);
    result(2, 3) = nearPlane / (nearPlane - farPlane);
    return result;
}

} // namespace

std::optional<math::Aabb> sceneWorldBounds(const World& world) noexcept {
    bool found = false;
    math::Aabb result{};

    for (const SceneProxy& object : world.objects()) {
        if ((object.space != ObjectSpace::World) || !object.castsShadow) {
            continue;
        }
        if (!found) {
            result = object.bounds;
            found = true;
            continue;
        }
        result.min.x = std::min(result.min.x, object.bounds.min.x);
        result.min.y = std::min(result.min.y, object.bounds.min.y);
        result.min.z = std::min(result.min.z, object.bounds.min.z);
        result.max.x = std::max(result.max.x, object.bounds.max.x);
        result.max.y = std::max(result.max.y, object.bounds.max.y);
        result.max.z = std::max(result.max.z, object.bounds.max.z);
    }

    if (!found) {
        return std::nullopt;
    }
    return result;
}

ShadowMatrix buildDirectionalShadowMatrix(const math::Aabb& sceneBounds, const math::Vec3& lightDirectionWorld,
                                          std::uint32_t shadowSize) noexcept {
    ShadowMatrix matrix{};
    if ((shadowSize == 0) || (math::lengthSquared(lightDirectionWorld) <= kMinDirectionLengthSquared)) {
        return matrix;
    }
    if ((sceneBounds.min.x > sceneBounds.max.x) || (sceneBounds.min.y > sceneBounds.max.y) ||
        (sceneBounds.min.z > sceneBounds.max.z)) {
        return matrix;
    }

    const math::Vec3 lightDir = math::normalized(lightDirectionWorld);
    const math::Vec3 forward = -lightDir;
    const math::Vec3 referenceUp =
        (std::abs(lightDir.y) < 0.99f) ? math::Vec3{0.0f, 1.0f, 0.0f} : math::Vec3{1.0f, 0.0f, 0.0f};

    // 번역 없는 광원 회전 행렬이다. q = rotation x p의 z는 도트(L, p)이다.
    const math::Mat4 rotation = math::lookAt(math::Vec3{}, forward, referenceUp);

    const math::Vec3 corners[8]{
        {sceneBounds.min.x, sceneBounds.min.y, sceneBounds.min.z},
        {sceneBounds.max.x, sceneBounds.min.y, sceneBounds.min.z},
        {sceneBounds.min.x, sceneBounds.max.y, sceneBounds.min.z},
        {sceneBounds.max.x, sceneBounds.max.y, sceneBounds.min.z},
        {sceneBounds.min.x, sceneBounds.min.y, sceneBounds.max.z},
        {sceneBounds.max.x, sceneBounds.min.y, sceneBounds.max.z},
        {sceneBounds.min.x, sceneBounds.max.y, sceneBounds.max.z},
        {sceneBounds.max.x, sceneBounds.max.y, sceneBounds.max.z},
    };

    float minX = std::numeric_limits<float>::infinity();
    float maxX = -std::numeric_limits<float>::infinity();
    float minY = std::numeric_limits<float>::infinity();
    float maxY = -std::numeric_limits<float>::infinity();
    float minZ = std::numeric_limits<float>::infinity();
    float maxZ = -std::numeric_limits<float>::infinity();

    for (const math::Vec3& corner : corners) {
        const math::Vec3 q = math::transformPoint(rotation, corner);
        minX = std::min(minX, q.x);
        maxX = std::max(maxX, q.x);
        minY = std::min(minY, q.y);
        maxY = std::max(maxY, q.y);
        minZ = std::min(minZ, q.z);
        maxZ = std::max(maxZ, q.z);
    }

    const SnappedAxis axisX = snapAxis(minX, maxX, shadowSize);
    const SnappedAxis axisY = snapAxis(minY, maxY, shadowSize);

    const math::Vec3 halfExtents{(sceneBounds.max.x - sceneBounds.min.x) * 0.5f,
                                 (sceneBounds.max.y - sceneBounds.min.y) * 0.5f,
                                 (sceneBounds.max.z - sceneBounds.min.z) * 0.5f};
    const float radius = math::length(halfExtents);
    const float distance = std::max(0.0f, maxZ) + std::max(0.5f, radius * 0.1f);
    const float depthPadding = std::max(kShadowDepthPadding, radius * 0.05f);

    const float nearPlane = std::max(0.001f, (distance - maxZ) - depthPadding);
    const float farPlane = std::max(nearPlane + 0.001f, (distance - minZ) + depthPadding);

    const math::Vec3 eye = lightDir * distance;
    matrix.view = math::lookAt(eye, math::Vec3{}, referenceUp);
    matrix.projection = makeOrthographicOffCenter(axisX.center - axisX.halfExtent, axisX.center + axisX.halfExtent,
                                                  axisY.center - axisY.halfExtent, axisY.center + axisY.halfExtent,
                                                  nearPlane, farPlane);
    matrix.viewProjection = matrix.projection * matrix.view;
    matrix.nearPlane = nearPlane;
    matrix.farPlane = farPlane;
    matrix.texelWidth = axisX.texelSize;
    matrix.texelHeight = axisY.texelSize;
    matrix.valid = true;
    return matrix;
}

} // namespace nxt::renderer
