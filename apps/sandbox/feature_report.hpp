#pragma once

#include <filesystem>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <string>

namespace nxt::sandbox {

/**
 * @brief DeviceFeatures를 JSON 객체 문자열로 직렬화한다 (5-A0).
 *
 * 벤치마크 리포트의 "device" 값과 --feature-report 파일이 같은 함수를 쓴다.
 * 반환값은 바깥 중괄호를 포함한 JSON 객체이다.
 */
[[nodiscard]]
std::string deviceFeaturesJsonObject(const graphics::rhi::DeviceFeatures& features);

/**
 * @brief --feature-report PATH 파일을 작성한다 (5-A0).
 *
 * @param[in] path     출력 JSON 경로.
 * @param[in] features 디바이스 기능 판정.
 * @return 쓰기에 성공하면 true.
 */
[[nodiscard]]
bool writeFeatureReportJson(const std::filesystem::path& path, const graphics::rhi::DeviceFeatures& features);

} // namespace nxt::sandbox
