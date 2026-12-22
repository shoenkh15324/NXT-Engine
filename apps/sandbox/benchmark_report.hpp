#pragma once

#include "options.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nxt/engine/engine.hpp>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <nxt/renderer/camera/camera.hpp>
#include <string>

namespace nxt::sandbox {

/**
 * @brief 벤치마크 결과가 실패로 판정되는지 반환한다 (3-D2).
 *
 * 창이 닫혔거나 자산 로딩·업로드 실패가 하나라도 있으면 true이다. 종료 코드와
 * JSON `status`가 이 판정을 공유한다.
 *
 * @param[in] result 벤치마크 결과.
 * @return 실패면 true.
 */
[[nodiscard]]
bool benchmarkFailed(const engine::BenchmarkResult& result) noexcept;

/// @brief 리포트에 함께 찍는 실행 환경 정보이다.
struct BenchmarkReportInfo {
    /// @brief 콘텐츠 해시.
    std::uint64_t fixtureHash{0};

    /// @brief 캡처 해시. 캡처가 없으면 비어 있다.
    std::string frameHash;

    /// @brief 실제로 만든 worker 수.
    std::size_t actualWorkers{0};

    /// @brief 벤치마크 헤더와 같은 메시 수 정의.
    std::size_t meshCount{0};

    /// @brief 기본 데모에 적용한 재질 수이다. 메시·객체 월드는 0이다.
    std::size_t materialCount{0};

    /// @brief 실제 디바이스 기능 판정이다.
    graphics::rhi::DeviceFeatures deviceFeatures{};
};

/**
 * @brief 벤치마크 전체 결과를 JSON으로 쓴다 (3-D2).
 *
 * @param[in] path    출력 경로.
 * @param[in] options 적용된 옵션.
 * @param[in] result  벤치마크 결과.
 * @param[in] info    해시·worker 수·메시 수 묶음.
 * @param[in] camera  적용된 카메라 (엔진 카메라의 현재 값).
 * @return 쓰기에 성공하면 true.
 */
[[nodiscard]]
bool writeBenchmarkReportJson(const std::filesystem::path& path, const Options& options,
                              const engine::BenchmarkResult& result, const BenchmarkReportInfo& info,
                              const renderer::Camera& camera);

} // namespace nxt::sandbox
