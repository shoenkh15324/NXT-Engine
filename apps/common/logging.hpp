#pragma once

#include <array>
#include <nxt/core/diagnostics/log.hpp>
#include <optional>
#include <string>

// 로그 sink는 OS마다 다르다. 앱은 어느 OS에서 빌드해도 같은 코드를 쓰고,
// 실제 sink 타입만 여기서 고른다.
#if defined(_WIN32)
    #include <nxt/platform/backends/windows/log_sink/win32_console_log_sink.hpp>
    #include <nxt/platform/backends/windows/log_sink/win32_file_log_sink.hpp>
namespace nxt::app {
using ConsoleLogSink = ::nxt::platform::win32::log::Win32ConsoleLogSink;
using FileLogSink = ::nxt::platform::win32::log::Win32FileLogSink;
}
#elif defined(__linux__)
    #include <nxt/platform/backends/linux/log_sink/posix_console_log_sink.hpp>
    #include <nxt/platform/backends/linux/log_sink/posix_file_log_sink.hpp>
namespace nxt::app {
using ConsoleLogSink = ::nxt::platform::posix::log::PosixConsoleLogSink;
using FileLogSink = ::nxt::platform::posix::log::PosixFileLogSink;
}
#else
    #error "app common: no log sink for this platform"
#endif

namespace nxt::app {

/// @brief 시작 배너를 표준 출력에 직접 쓴다.
void printBanner();

/**
 * @brief 콘솔·파일 sink와 전역 LogManager를 한 묶음으로 소유한다.
 *
 * sink 배열은 이 객체가 들고 있고 LogManager는 그 포인터만 보관한다.
 * 객체는 이동하지 않는다(unique_ptr로 고정해 쓴다).
 */
class LoggingSession {
public:
    /**
     * @param[in] level            전역 최소 로그 레벨. 없으면 LogManager 기본값을 쓴다.
     * @param[in] forceInfoAtLeast true면 레벨이 Info보다 높을 때 Info로 올린다
     *                             (벤치마크 리포트가 INFO로 나가야 하는 경우).
     */
    explicit LoggingSession(std::optional<core::log::LogLevel> level, bool forceInfoAtLeast = false);

    LoggingSession(const LoggingSession&) = delete;
    LoggingSession& operator=(const LoggingSession&) = delete;
    LoggingSession(LoggingSession&&) = delete;
    LoggingSession& operator=(LoggingSession&&) = delete;

    /// @brief 파일 sink가 열렸는지 반환한다.
    [[nodiscard]]
    bool fileSinkOpen() const noexcept;

    /// @brief 파일 sink의 경로를 반환한다.
    [[nodiscard]]
    std::string fileSinkPath() const;

private:
    ConsoleLogSink consoleSink_{};
    FileLogSink fileSink_{FileLogSink::defaultPath()};
    std::array<core::log::LogSink*, 2> sinks_{&consoleSink_, &fileSink_};
    core::log::LogManager manager_{sinks_};
};

} // namespace nxt::app
