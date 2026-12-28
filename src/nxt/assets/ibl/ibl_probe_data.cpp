#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <nxt/assets/ibl/ibl_probe_data.hpp>
#include <nxt/math/vec3.hpp>

namespace nxt::assets::ibl {

namespace {

using math::Vec3;

constexpr float kPi = 3.14159265359f;

[[nodiscard]]
constexpr float clamp01(float value) noexcept {
    return std::max(0.0f, std::min(1.0f, value));
}

/// @brief Vulkan 큐브맵 face/u/v를 world 방향으로 바꾼다.
[[nodiscard]]
Vec3 faceDirection(std::uint32_t face, float u, float v) noexcept {
    switch (face) {
        case 0:
            return math::normalized({1.0f, -v, -u});
        case 1:
            return math::normalized({-1.0f, -v, u});
        case 2:
            return math::normalized({u, 1.0f, v});
        case 3:
            return math::normalized({u, -1.0f, -v});
        case 4:
            return math::normalized({u, -v, 1.0f});
        default:
            return math::normalized({-u, -v, -1.0f});
    }
}

/// @brief 방향을 큐브맵 face와 uv로 바꾼다.
[[nodiscard]]
Vec3 directionToFaceUv(Vec3 dir, std::uint32_t& face, float& u, float& v) noexcept {
    const float ax = std::fabs(dir.x);
    const float ay = std::fabs(dir.y);
    const float az = std::fabs(dir.z);
    float sc = 0.0f;
    float tc = 0.0f;
    float major = 1.0f;
    if ((ax >= ay) && (ax >= az)) {
        if (dir.x >= 0.0f) {
            face = 0;
            sc = -dir.z;
            tc = -dir.y;
        } else {
            face = 1;
            sc = dir.z;
            tc = -dir.y;
        }
        major = ax;
    } else if (ay >= az) {
        if (dir.y >= 0.0f) {
            face = 2;
            sc = dir.x;
            tc = dir.z;
        } else {
            face = 3;
            sc = dir.x;
            tc = -dir.z;
        }
        major = ay;
    } else {
        if (dir.z >= 0.0f) {
            face = 4;
            sc = dir.x;
            tc = -dir.y;
        } else {
            face = 5;
            sc = -dir.x;
            tc = -dir.y;
        }
        major = az;
    }
    major = std::max(major, 1.0e-6f);
    u = clamp01((sc / major) * 0.5f + 0.5f);
    v = clamp01((tc / major) * 0.5f + 0.5f);
    return dir;
}

[[nodiscard]]
float radicalInverseVdC(std::uint32_t bits) noexcept {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

[[nodiscard]]
Vec3 hammersley(std::uint32_t index, std::uint32_t count) noexcept {
    return {static_cast<float>(index) / static_cast<float>(count), radicalInverseVdC(index), 0.0f};
}

/// @brief 절차적 환경 복사휘도이다. 대기·지면·태양을 포함한다.
[[nodiscard]]
Vec3 environmentRadiance(Vec3 dir) noexcept {
    const float h = dir.y;
    const Vec3 zenith{0.10f, 0.22f, 0.48f};
    const Vec3 horizon{0.72f, 0.80f, 0.92f};
    const Vec3 ground{0.20f, 0.16f, 0.12f};
    Vec3 color{};
    if (h >= 0.0f) {
        const float t = std::pow(clamp01(h), 0.55f);
        color = horizon * (1.0f - t) + zenith * t;
    } else {
        const float t = clamp01(-h * 3.0f);
        color = horizon * (1.0f - t) + ground * t;
    }
    const Vec3 sunDir = math::normalized({-0.45f, 0.50f, -0.75f});
    const float sunAmount = std::max(math::dot(dir, sunDir), 0.0f);
    const Vec3 sunColor{1.35f, 1.20f, 0.95f};
    color = color + sunColor * (std::pow(sunAmount, 256.0f) * 4.0f);
    color = color + sunColor * (std::pow(sunAmount, 8.0f) * 0.12f);
    return color;
}

[[nodiscard]]
Vec3 sampleCubemap(const IblCubemapData& data, Vec3 dir) noexcept {
    std::uint32_t face = 0;
    float u = 0.0f;
    float v = 0.0f;
    (void)directionToFaceUv(math::normalized(dir), face, u, v);
    const std::uint32_t extent = std::max(1u, data.mipExtent(0));
    const float fx = u * static_cast<float>(extent - 1u);
    const float fy = v * static_cast<float>(extent - 1u);
    const std::uint32_t x0 = static_cast<std::uint32_t>(std::floor(fx));
    const std::uint32_t y0 = static_cast<std::uint32_t>(std::floor(fy));
    const std::uint32_t x1 = std::min(x0 + 1u, extent - 1u);
    const std::uint32_t y1 = std::min(y0 + 1u, extent - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const std::size_t base = data.mipFaceOffset(0, face);
    const auto texel = [&](std::uint32_t x, std::uint32_t y) {
        const std::size_t index = base + (static_cast<std::size_t>(y) * extent + x) * 4u;
        return Vec3{data.pixels[index], data.pixels[index + 1u], data.pixels[index + 2u]};
    };
    const Vec3 c00 = texel(x0, y0);
    const Vec3 c10 = texel(x1, y0);
    const Vec3 c01 = texel(x0, y1);
    const Vec3 c11 = texel(x1, y1);
    const Vec3 top = c00 * (1.0f - tx) + c10 * tx;
    const Vec3 bottom = c01 * (1.0f - tx) + c11 * tx;
    return top * (1.0f - ty) + bottom * ty;
}

[[nodiscard]]
Vec3 importanceSampleGGX(Vec3 xi, Vec3 normal, float roughness) noexcept {
    const float a = roughness * roughness;
    const float a2 = a * a;
    const float phi = 2.0f * kPi * xi.x;
    const float cosTheta = std::sqrt((1.0f - xi.y) / (1.0f + (a2 - 1.0f) * xi.y));
    const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
    const Vec3 h{std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta};
    const Vec3 up = (std::fabs(normal.z) < 0.999f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 tangent = math::normalized(math::cross(up, normal));
    const Vec3 bitangent = math::cross(normal, tangent);
    return math::normalized(tangent * h.x + bitangent * h.y + normal * h.z);
}

[[nodiscard]]
Vec3 tangentBasisFromNormal(Vec3 normal, Vec3& tangent, Vec3& bitangent) noexcept {
    const Vec3 up = (std::fabs(normal.z) < 0.999f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    tangent = math::normalized(math::cross(up, normal));
    bitangent = math::cross(normal, tangent);
    return normal;
}

void writeTexel(IblCubemapData& data, std::uint32_t mip, std::uint32_t face, std::uint32_t x, std::uint32_t y,
                Vec3 color) noexcept {
    const std::uint32_t extent = data.mipExtent(mip);
    const std::size_t index = data.mipFaceOffset(mip, face) + (static_cast<std::size_t>(y) * extent + x) * 4u;
    data.pixels[index] = color.x;
    data.pixels[index + 1u] = color.y;
    data.pixels[index + 2u] = color.z;
    data.pixels[index + 3u] = 1.0f;
}

[[nodiscard]]
std::uint32_t clampMipCount(std::uint32_t size, std::uint32_t requested) noexcept {
    std::uint32_t maxLevels = 1;
    std::uint32_t extent = std::max(1u, size);
    while (extent > 1u) {
        extent >>= 1u;
        ++maxLevels;
    }
    return std::max(1u, std::min(requested, maxLevels));
}

[[nodiscard]]
IblCubemapData makeEnvironmentCube(std::uint32_t size) {
    const std::uint32_t extent = std::max(1u, size);
    IblCubemapData data;
    data.size = extent;
    data.mipLevels = 1;
    data.pixels.assign(static_cast<std::size_t>(kCubemapFaceCount) * extent * extent * 4u, 0.0f);
    for (std::uint32_t face = 0; face < kCubemapFaceCount; ++face) {
        for (std::uint32_t y = 0; y < extent; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(extent) * 2.0f - 1.0f;
            for (std::uint32_t x = 0; x < extent; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(extent) * 2.0f - 1.0f;
                writeTexel(data, 0, face, x, y, environmentRadiance(faceDirection(face, u, v)));
            }
        }
    }
    return data;
}

[[nodiscard]]
IblCubemapData makeIrradianceCube(const IblCubemapData& environment, const IblProbeSettings& settings) {
    const std::uint32_t extent = std::max(1u, settings.irradianceSize);
    const std::uint32_t samples = std::max(1u, settings.irradianceSamples);
    IblCubemapData data;
    data.size = extent;
    data.mipLevels = 1;
    data.pixels.assign(static_cast<std::size_t>(kCubemapFaceCount) * extent * extent * 4u, 0.0f);
    for (std::uint32_t face = 0; face < kCubemapFaceCount; ++face) {
        for (std::uint32_t y = 0; y < extent; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(extent) * 2.0f - 1.0f;
            for (std::uint32_t x = 0; x < extent; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(extent) * 2.0f - 1.0f;
                const Vec3 normal = faceDirection(face, u, v);
                Vec3 tangent{};
                Vec3 bitangent{};
                (void)tangentBasisFromNormal(normal, tangent, bitangent);
                Vec3 sum{};
                for (std::uint32_t sampleIndex = 0; sampleIndex < samples; ++sampleIndex) {
                    const Vec3 xi = hammersley(sampleIndex, samples);
                    const float phi = 2.0f * kPi * xi.x;
                    const float cosTheta = std::sqrt(1.0f - xi.y);
                    const float sinTheta = std::sqrt(xi.y);
                    const Vec3 local{std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta};
                    const Vec3 direction = math::normalized(tangent * local.x + bitangent * local.y + normal * local.z);
                    sum = sum + sampleCubemap(environment, direction);
                }
                writeTexel(data, 0, face, x, y, sum * (1.0f / static_cast<float>(samples)));
            }
        }
    }
    return data;
}

[[nodiscard]]
IblCubemapData makePrefilteredCube(const IblCubemapData& environment, const IblProbeSettings& settings) {
    const std::uint32_t size = std::max(1u, settings.prefilterSize);
    const std::uint32_t levels = clampMipCount(size, settings.prefilterMipLevels);
    const std::uint32_t samples = std::max(1u, settings.prefilterSamples);
    IblCubemapData data;
    data.size = size;
    data.mipLevels = levels;
    std::size_t totalTexels = 0;
    for (std::uint32_t mip = 0; mip < levels; ++mip) {
        const std::uint32_t extent = std::max(1u, size >> mip);
        totalTexels += static_cast<std::size_t>(kCubemapFaceCount) * extent * extent;
    }
    data.pixels.assign(totalTexels * 4u, 0.0f);
    for (std::uint32_t mip = 0; mip < levels; ++mip) {
        const float roughness = (levels > 1u) ? static_cast<float>(mip) / static_cast<float>(levels - 1u) : 0.0f;
        const std::uint32_t extent = data.mipExtent(mip);
        for (std::uint32_t face = 0; face < kCubemapFaceCount; ++face) {
            for (std::uint32_t y = 0; y < extent; ++y) {
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(extent) * 2.0f - 1.0f;
                for (std::uint32_t x = 0; x < extent; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(extent) * 2.0f - 1.0f;
                    const Vec3 normal = faceDirection(face, u, v);
                    Vec3 sum{};
                    float weightSum = 0.0f;
                    for (std::uint32_t sampleIndex = 0; sampleIndex < samples; ++sampleIndex) {
                        const Vec3 xi = hammersley(sampleIndex, samples);
                        const Vec3 halfVector = importanceSampleGGX(xi, normal, roughness);
                        const Vec3 light =
                            math::normalized(normal * (2.0f * math::dot(normal, halfVector)) - halfVector);
                        const float ndotl = math::dot(normal, light);
                        if (ndotl > 0.0f) {
                            sum = sum + sampleCubemap(environment, light) * ndotl;
                            weightSum += ndotl;
                        }
                    }
                    const Vec3 color = (weightSum > 1.0e-6f) ? sum * (1.0f / weightSum) : Vec3{};
                    writeTexel(data, mip, face, x, y, color);
                }
            }
        }
    }
    return data;
}

[[nodiscard]]
IblBrdfLutData makeBrdfLut(const IblProbeSettings& settings) {
    const std::uint32_t size = std::max(1u, settings.brdfLutSize);
    const std::uint32_t samples = std::max(1u, settings.brdfSamples);
    IblBrdfLutData data;
    data.size = size;
    data.pixels.assign(static_cast<std::size_t>(size) * size * 2u, 0.0f);
    for (std::uint32_t y = 0; y < size; ++y) {
        const float roughness = std::max(0.04f, (static_cast<float>(y) + 0.5f) / static_cast<float>(size));
        for (std::uint32_t x = 0; x < size; ++x) {
            const float ndotv = clamp01((static_cast<float>(x) + 0.5f) / static_cast<float>(size));
            const float sinV = std::sqrt(std::max(0.0f, 1.0f - ndotv * ndotv));
            const Vec3 view{sinV, 0.0f, ndotv};
            const Vec3 normal{0.0f, 0.0f, 1.0f};
            float scale = 0.0f;
            float bias = 0.0f;
            for (std::uint32_t sampleIndex = 0; sampleIndex < samples; ++sampleIndex) {
                const Vec3 halfVector = importanceSampleGGX(hammersley(sampleIndex, samples), normal, roughness);
                const Vec3 light = math::normalized(halfVector * (2.0f * math::dot(view, halfVector)) - view);
                const float ndotl = std::max(light.z, 0.0f);
                if (ndotl > 0.0f) {
                    const float ndoth = std::max(halfVector.z, 0.0f);
                    const float vdoth = std::max(math::dot(view, halfVector), 0.0f);
                    const float k = ((roughness + 1.0f) * (roughness + 1.0f)) / 8.0f;
                    const float gView = ndotv / std::max(ndotv * (1.0f - k) + k, 1.0e-5f);
                    const float gLight = ndotl / std::max(ndotl * (1.0f - k) + k, 1.0e-5f);
                    const float gVis = (gView * gLight * vdoth) / std::max(ndoth * ndotv, 1.0e-5f);
                    const float fc = std::pow(1.0f - vdoth, 5.0f);
                    scale += (1.0f - fc) * gVis;
                    bias += fc * gVis;
                }
            }
            const std::size_t index = (static_cast<std::size_t>(y) * size + x) * 2u;
            data.pixels[index] = scale / static_cast<float>(samples);
            data.pixels[index + 1u] = bias / static_cast<float>(samples);
        }
    }
    return data;
}

} // namespace

std::uint32_t IblCubemapData::mipExtent(std::uint32_t mip) const noexcept {
    const std::uint32_t extent = (size == 0u) ? 0u : std::max(1u, size >> std::min(mip, 31u));
    return extent;
}

std::size_t IblCubemapData::mipFaceOffset(std::uint32_t mip, std::uint32_t face) const noexcept {
    std::size_t offsetTexels = 0;
    for (std::uint32_t level = 0; level < mip; ++level) {
        const std::uint32_t extent = mipExtent(level);
        offsetTexels += static_cast<std::size_t>(kCubemapFaceCount) * extent * extent;
    }
    const std::uint32_t extent = mipExtent(mip);
    offsetTexels += static_cast<std::size_t>(face) * extent * extent;
    return offsetTexels * 4u;
}

std::uint64_t IblProbeData::cpuBytes() const noexcept {
    return (static_cast<std::uint64_t>(environment.pixels.size()) +
            static_cast<std::uint64_t>(irradiance.pixels.size()) +
            static_cast<std::uint64_t>(prefiltered.pixels.size()) + static_cast<std::uint64_t>(brdfLut.pixels.size())) *
           static_cast<std::uint64_t>(sizeof(float));
}

IblProbeData generateIblProbeData(const IblProbeSettings& settings) {
    IblProbeData data;
    data.environment = makeEnvironmentCube(settings.environmentSize);
    data.irradiance = makeIrradianceCube(data.environment, settings);
    data.prefiltered = makePrefilteredCube(data.environment, settings);
    data.brdfLut = makeBrdfLut(settings);
    return data;
}

} // namespace nxt::assets::ibl
