#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <string>

namespace nxt::engine {

/**
 * @brief Vulkan packed 버전을 "major.minor.patch" 문자열로 바꾼다.
 */
[[nodiscard]]
std::string formatApiVersion(std::uint32_t apiVersion);

/**
 * @brief 디바이스 기능 판정을 로그·리포트 공용 한 줄 설명으로 바꾼다.
 *
 * 로그의 `device features:` 줄과 JSON의 `deviceFeatures`/`summary` 값이 같은
 * 문자열을 쓰도록 이 함수 하나만 사용한다.
 *
 * @param[in] features 조회된 디바이스 기능 판정.
 * @return key=value 형식의 한 줄 설명.
 */
[[nodiscard]]
std::string describeDeviceFeatures(const graphics::rhi::DeviceFeatures& features);

} // namespace nxt::engine
