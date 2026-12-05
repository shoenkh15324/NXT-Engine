#pragma once

// 로그 sink는 OS마다 다르다. Sandbox는 어느 OS에서 빌드해도 같은 코드를 쓰고,
// 실제 sink 타입만 여기서 고른다.
#if defined(_WIN32)
    #include <nxt/platform/backends/windows/log_sink/win32_console_log_sink.hpp>
    #include <nxt/platform/backends/windows/log_sink/win32_file_log_sink.hpp>
namespace nxt::sandbox {
using ConsoleLogSink = ::nxt::platform::win32::log::Win32ConsoleLogSink;
using FileLogSink = ::nxt::platform::win32::log::Win32FileLogSink;
}
#elif defined(__linux__)
    #include <nxt/platform/backends/linux/log_sink/posix_console_log_sink.hpp>
    #include <nxt/platform/backends/linux/log_sink/posix_file_log_sink.hpp>
namespace nxt::sandbox {
using ConsoleLogSink = ::nxt::platform::posix::log::PosixConsoleLogSink;
using FileLogSink = ::nxt::platform::posix::log::PosixFileLogSink;
}
#else
    #error "sandbox: no log sink for this platform"
#endif

namespace nxt::sandbox {

/// @brief 시작 배너를 표준 출력에 직접 쓴다.
void printBanner();

} // namespace nxt::sandbox
