#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/world/world.hpp>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

// 로그 sink는 OS마다 다르다. Sandbox는 어느 OS에서 빌드해도 같은 코드를 쓰고,
// 실제 sink 타입만 여기서 고른다.
#if defined(_WIN32)
    #include <nxt/platform/backends/windows/log_sink/win32_console_log_sink.hpp>
    #include <nxt/platform/backends/windows/log_sink/win32_file_log_sink.hpp>
namespace app_log = ::nxt::platform::win32::log;
using ConsoleLogSink = app_log::Win32ConsoleLogSink;
using FileLogSink = app_log::Win32FileLogSink;
#elif defined(__linux__)
    #include <nxt/platform/backends/linux/log_sink/posix_console_log_sink.hpp>
    #include <nxt/platform/backends/linux/log_sink/posix_file_log_sink.hpp>
namespace app_log = ::nxt::platform::posix::log;
using ConsoleLogSink = app_log::PosixConsoleLogSink;
using FileLogSink = app_log::PosixFileLogSink;
#else
    #error "sandbox: no log sink for this platform"
#endif

// CMake가 Debug/Release 등을 알려 주지 않으면(단일 구성 제너레이터에서
// CMAKE_BUILD_TYPE이 비어 있는 경우) 배너가 컴파일되지 않으므로 기본값을 둔다.
#ifndef NXT_BUILD_TYPE
    #define NXT_BUILD_TYPE "Unspecified"
#endif

namespace {

namespace engine = ::nxt::engine;
namespace math = ::nxt::math;
namespace renderer = ::nxt::renderer;
namespace assets = ::nxt::assets;
namespace gltf = ::nxt::assets::gltf;

/// @brief --objects를 주지 않았을 때의 기본 오브젝트 수이다.
constexpr std::uint32_t kDefaultObjectCount = 100'000;

/// @brief 명령행 옵션이다.
struct CommandLineOptions {
    /// @brief 만들 오브젝트 수이다.
    std::uint32_t objectCount = kDefaultObjectCount;

    /// @brief 프러스텀 컬링을 켤지 여부이다.
    bool culling = true;

    /// @brief CPU 구간 계측(Profiler)을 켤지 여부이다.
    bool profiler = true;

    /// @brief 컬링 잡을 실행할 worker 수이다. 0이면 하드웨어 코어 수를 쓴다.
    std::uint32_t workerCount = 0;

    /**
     * @brief 로그 최소 레벨이다.
     *
     * 비어 있으면 LogManager::defaultLevel()을 쓴다. Release/RelWithDebInfo의 기본값은
     * Error라 기준선 측정에 필요한 frame 요약이 사라진다. 그때 --log-level info로 올린다.
     */
    std::optional<nxt::core::log::LogLevel> logLevel;

    /// @brief 화면 제시 방식이다. 기준선 측정에서 vsync를 끄려면 immediate를 쓴다.
    nxt::graphics::rhi::PresentMode presentMode = nxt::graphics::rhi::PresentMode::Fifo;

    /// @brief 벤치마크 모드로 실행할지 여부이다. true면 정해진 프레임만 돌고 종료한다.
    bool benchmark = false;

    /// @brief 벤치마크에서 측정할 프레임 수이다.
    std::uint32_t benchmarkFrames = 600;

    /// @brief 벤치마크에서 측정 전에 버릴 프레임 수이다.
    std::uint32_t benchmarkWarmup = 60;

    /// @brief --frames를 명시했는지 여부이다. --benchmark 없이 오면 오류로 처리한다.
    bool framesSpecified = false;

    /// @brief --warmup을 명시했는지 여부이다. --benchmark 없이 오면 오류로 처리한다.
    bool warmupSpecified = false;

    /// @brief glTF 경로의 기준 디렉터리이다.
    std::filesystem::path contentRoot{"content"};

    /// @brief 업로드해 그릴 glTF 경로이다. 비어 있으면 단위 삼각형 월드를 그린다.
    std::string meshPath;
};

/**
 * @brief 제시 방식을 로그에 쓸 이름으로 바꾼다.
 *
 * @param[in] mode 제시 방식.
 * @return 짧은 이름. 로그에서 설정을 구분하는 데만 쓴다.
 */
[[nodiscard]]
const char* presentModeName(nxt::graphics::rhi::PresentMode mode) noexcept {
    using nxt::graphics::rhi::PresentMode;
    switch (mode) {
        case PresentMode::Fifo:
            return "fifo";
        case PresentMode::FifoRelaxed:
            return "fifo-relaxed";
        case PresentMode::Mailbox:
            return "mailbox";
        case PresentMode::Immediate:
            return "immediate";
    }
    return "unknown";
}

/**
 * @brief "1 이상의 십진수" 인자를 읽는다.
 *
 * from_chars는 부호를 받아들이므로 "-1"이 아주 큰 값으로 감싸인다. 빈 문자열과
 * '-'로 시작하는 값을 함께 걸러 1 이상의 십진수만 통과시킨다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
bool parsePositiveCount(std::string_view text, const char* option, std::uint32_t& value) {
    std::uint32_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid = text.empty() || (text.front() == '-') || (error != std::errc{}) ||
                         (end != text.data() + text.size()) || (parsed == 0);
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

/**
 * @brief "0 이상의 십진수" 인자를 읽는다.
 *
 * `--warmup 0`은 유효하다 — 워밍업 없이 바로 측정하는 설정이다. 그 외 규칙은
 * parsePositiveCount()와 같다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
bool parseNonNegativeCount(std::string_view text, const char* option, std::uint32_t& value) {
    std::uint32_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid =
        text.empty() || (text.front() == '-') || (error != std::errc{}) || (end != text.data() + text.size());
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

/**
 * @brief 명령행에서 --objects N · --workers N · --culling on|off · --profiler on|off ·
 *        --benchmark · --frames N · --warmup N · --log-level LEVEL · --present MODE를 읽는다.
 *
 * 잘못된 값이나 모르는 인자는 오류로 처리해, 벤치마크가 조용히 다른 설정으로
 * 도는 일을 막는다.
 *
 * @param[in]  argc    인자 수.
 * @param[in]  argv    인자 배열.
 * @param[out] options 읽은 값. 인자가 없으면 기본값이다.
 * @return 파싱에 성공하면 true.
 */
bool parseArguments(int argc, char* argv[], CommandLineOptions& options) {
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument{argv[index]};

        if (argument == "--objects") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--objects requires a value\n");
                return false;
            }

            if (!parsePositiveCount(argv[++index], "--objects", options.objectCount)) {
                return false;
            }
            continue;
        }

        if (argument == "--workers") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--workers requires a value\n");
                return false;
            }

            if (!parsePositiveCount(argv[++index], "--workers", options.workerCount)) {
                return false;
            }
            continue;
        }

        if (argument == "--culling") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--culling requires on|off\n");
                return false;
            }

            const std::string_view text{argv[++index]};
            if (text == "on") {
                options.culling = true;
            } else if (text == "off") {
                options.culling = false;
            } else {
                std::fprintf(stderr, "invalid --culling: %.*s\n", static_cast<int>(text.size()), text.data());
                return false;
            }
            continue;
        }

        if (argument == "--profiler") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--profiler requires on|off\n");
                return false;
            }

            const std::string_view text{argv[++index]};
            if (text == "on") {
                options.profiler = true;
            } else if (text == "off") {
                options.profiler = false;
            } else {
                std::fprintf(stderr, "invalid --profiler: %.*s\n", static_cast<int>(text.size()), text.data());
                return false;
            }
            continue;
        }

        if (argument == "--benchmark") {
            options.benchmark = true;
            continue;
        }

        if (argument == "--frames") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--frames requires a value\n");
                return false;
            }

            if (!parsePositiveCount(argv[++index], "--frames", options.benchmarkFrames)) {
                return false;
            }
            options.framesSpecified = true;
            continue;
        }

        if (argument == "--warmup") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--warmup requires a value\n");
                return false;
            }

            if (!parseNonNegativeCount(argv[++index], "--warmup", options.benchmarkWarmup)) {
                return false;
            }
            options.warmupSpecified = true;
            continue;
        }

        if (argument == "--log-level") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--log-level requires trace|debug|info|warn|error|fatal\n");
                return false;
            }

            const std::string_view text{argv[++index]};
            if (text == "trace") {
                options.logLevel = nxt::core::log::LogLevel::Trace;
            } else if (text == "debug") {
                options.logLevel = nxt::core::log::LogLevel::Debug;
            } else if (text == "info") {
                options.logLevel = nxt::core::log::LogLevel::Info;
            } else if (text == "warn") {
                options.logLevel = nxt::core::log::LogLevel::Warn;
            } else if (text == "error") {
                options.logLevel = nxt::core::log::LogLevel::Error;
            } else if (text == "fatal") {
                options.logLevel = nxt::core::log::LogLevel::Fatal;
            } else {
                std::fprintf(stderr, "invalid --log-level: %.*s\n", static_cast<int>(text.size()), text.data());
                return false;
            }
            continue;
        }

        if (argument == "--present") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--present requires fifo|mailbox|immediate\n");
                return false;
            }

            const std::string_view text{argv[++index]};
            using nxt::graphics::rhi::PresentMode;
            if (text == "fifo") {
                options.presentMode = PresentMode::Fifo;
            } else if (text == "mailbox") {
                options.presentMode = PresentMode::Mailbox;
            } else if (text == "immediate") {
                options.presentMode = PresentMode::Immediate;
            } else {
                std::fprintf(stderr, "invalid --present: %.*s\n", static_cast<int>(text.size()), text.data());
                return false;
            }
            continue;
        }

        if (argument == "--content") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--content requires a directory\n");
                return false;
            }
            options.contentRoot = argv[++index];
            continue;
        }

        if (argument == "--mesh") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--mesh requires a glTF path\n");
                return false;
            }
            options.meshPath = argv[++index];
            if (options.meshPath.empty()) {
                std::fprintf(stderr, "--mesh requires a non-empty path\n");
                return false;
            }
            continue;
        }

        std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(argument.size()), argument.data());
        return false;
    }

    // --frames/--warmup은 벤치마크 모드에서만 의미가 있다. 일반 실행에서 조용히
    // 무시하면 "설정을 줬는데 적용되지 않았다"는 재현성 문제가 생긴다.
    if (!options.benchmark && (options.framesSpecified || options.warmupSpecified)) {
        std::fprintf(stderr, "--frames and --warmup require --benchmark\n");
        return false;
    }

    return true;
}

/**
 * @brief SPIR-V 파일을 32비트 워드 배열로 읽는다.
 *
 * createShader()는 std::span<const std::uint32_t>를 받으므로 바이트 배열이 아니라 워드
 * 단위로 읽는다. 파일 크기가 4의 배수가 아니면 SPIR-V가 아니므로 실패로 본다.
 *
 * @param[in] path 읽을 .spv 파일 경로.
 * @return 읽은 워드 배열. 실패하면 비어 있다.
 */
std::vector<std::uint32_t> loadSpirv(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file) {
        NXT_LOG_ERROR(Renderer, Passes, "shader open failed: {}", path.string());
        return {};
    }

    const std::streamsize byteSize = file.tellg();
    if ((byteSize <= 0) || ((byteSize % static_cast<std::streamsize>(sizeof(std::uint32_t))) != 0)) {
        NXT_LOG_ERROR(Renderer, Passes, "shader size is not a multiple of 4: {}", path.string());
        return {};
    }

    std::vector<std::uint32_t> words(static_cast<std::size_t>(byteSize) / sizeof(std::uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(words.data()), byteSize);
    if (!file) {
        NXT_LOG_ERROR(Renderer, Passes, "shader read failed: {}", path.string());
        return {};
    }

    NXT_LOG_INFO(Renderer, Passes, "shader loaded: {} ({} words)", path.filename().string(), words.size());
    return words;
}

/**
 * 시작 배너를 표준 출력에 직접 쓴다.
 *
 * 배너는 로그가 아니라 앱의 첫 화면이다. LogSink을 거치면 로그 포맷이 붙어
 * 배너로 인식하기 어렵고, 이 시점에는 로깅 레벨 정책도 아직 정해지지 않았다.
 */
void printBanner() {
    std::puts("============================================================");
    std::printf("NXT Engine\n");
    std::printf("Build Date : %s %s\n", __DATE__, __TIME__);
    std::printf("Version    : %s\n", NXT_VERSION_STRING);
    std::printf("Build Type : %s\n", NXT_BUILD_TYPE);
    std::printf("Platform   : %s\n", NXT_PLATFORM_NAME);
#if defined(_MSC_VER)
    std::printf("Compiler   : MSVC %d.%02d\n", _MSC_VER / 100, _MSC_VER % 100);
#elif defined(__clang__)
    std::printf("Compiler   : Clang %d.%02d\n", __clang_major__, __clang_minor__);
#else
    std::printf("Compiler   : unknown\n");
#endif
    std::puts("============================================================");
}

/**
 * @brief 고정된 그리드에 오브젝트 N개를 만든다.
 *
 * 각 오브젝트는 단위 삼각형 하나와 변환·색만 가진다. 그리드는 clip 공간의
 * [-1.25, 1.25] 범위에 놓아 가장자리 오브젝트가 화면 밖으로 나가게 한다.
 * 1-A4에서 프러스텀 컬링을 붙였을 때 컬링 효과가 0이 되지 않게 하기 위해서다.
 *
 * @param[in,out] world       채울 월드.
 * @param[in]     objectCount 만들 오브젝트 수. 1 이상이어야 한다.
 *
 * @note 같은 objectCount에서 항상 같은 순서와 같은 변환이 나온다. 벤치마크의
 *       재현성은 이 고정 배치에 의존한다.
 */
void buildWorld(renderer::World& world, std::uint32_t objectCount) {
    constexpr math::Aabb kUnitTriangleBounds{
        .min = {-0.5f, -0.5f, 0.0f},
        .max = {0.5f, 0.5f, 0.0f},
    };

    const auto columns = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<float>(objectCount))));
    const float spacing = 2.5f / static_cast<float>(columns);
    const float triangleScale = spacing * 0.9f;
    const float colorDivisor = static_cast<float>(std::max(columns - 1u, 1u));

    for (std::uint32_t index = 0; index < objectCount; ++index) {
        const std::uint32_t column = index % columns;
        const std::uint32_t row = index / columns;

        const float x = -1.25f + ((static_cast<float>(column) + 0.5f) * spacing);
        const float y = -1.25f + ((static_cast<float>(row) + 0.5f) * spacing);

        const math::Mat4 transform = math::translation(math::Vec3{x, y, 0.5}) * math::scale(triangleScale);

        world.add(renderer::WorldObject{
            .transform = transform,
            .bounds = math::transformed(kUnitTriangleBounds, transform),
            .color = {0.25f + (0.75f * static_cast<float>(column) / colorDivisor),
                      0.25f + (0.75f * static_cast<float>(row) / colorDivisor), 0.55f},
        });
    }
}

} // namespace

int main(int argc, char* argv[]) {
    CommandLineOptions options;
    if (!parseArguments(argc, argv, options)) {
        return 1;
    }

    printBanner();

    // 터미널과 파일에 동시에 기록한다. 둘 다 같은 레코드를 받는다.
    ConsoleLogSink consoleSink;
    FileLogSink fileSink(FileLogSink::defaultPath());

    nxt::core::log::LogSink* sinks[] = {&consoleSink, &fileSink};
    nxt::core::log::LogManager manager(sinks);

    // Release/RelWithDebInfo의 기본 레벨은 Error라 frame 요약이 남지 않는다. 기준선
    // 측정처럼 INFO가 필요하면 --log-level info로 올린다.
    if (options.logLevel) {
        manager.setLevel(*options.logLevel);
    }

    // 벤치마크 리포트는 INFO로 나간다. 사용자가 더 조용한 레벨을 골라도 리포트가
    // 사라지면 1-D1의 "적용된 설정을 리포트 헤더에 찍는다" 계약이 깨진다.
    if (options.benchmark && (!options.logLevel || (*options.logLevel > nxt::core::log::LogLevel::Info))) {
        manager.setLevel(nxt::core::log::LogLevel::Info);
    }

    nxt::core::log::setLogManager(manager);

    NXT_LOG_INFO(Engine, None, "Initializing NXT Engine");

    // Sink 안에서는 로그를 남길 수 없다. LogManager가 sink를 부르는 동안 mutex를
    // 잡고 있어서, sink가 다시 로그를 남기면 같은 mutex를 두 번 잠근다. 그래서
    // "파일이 열렸는가"를 여기서 대신 확인한다. 로그 파일이 비었을 때
    // "sink가 안 열렸다"와 "기록할 게 없었다"를 구분할 수 있어야 한다.
    NXT_LOG_INFO(Core, Diagnostics, "file sink open : {} ({})", fileSink.isOpen(), fileSink.defaultPath().string());

    // CMake가 실행 디렉터리 옆 shaders/로 복사한 SPIR-V를 읽는다. GPU 객체를 만들기
    // 전에 읽으므로, 실패하면 자원을 정리하지 않고 바로 끝낼 수 있다.
    const std::filesystem::path shaderDir{NXT_SHADER_DIR};
    const std::vector<std::uint32_t> vertexShader = loadSpirv(shaderDir / "triangle.vert.spv");
    const std::vector<std::uint32_t> fragmentShader = loadSpirv(shaderDir / "triangle.frag.spv");
    if (vertexShader.empty() || fragmentShader.empty()) {
        NXT_LOG_ERROR(Engine, None, "shader load failed: {}", shaderDir.string());
        return 1;
    }

    // 창 · instance · device · swapchain · 렌더러 · 프레임 루프를 엔진이 조립하고
    // 소유한다. 앱은 셰이더와 창 설정만 넘긴다. 셰이더 배열은 create()가 끝나면
    // 버려도 된다 — 파이프라인을 만드는 동안만 읽는다.
    auto engineInstance = engine::Engine::create(engine::EngineDesc{
        .appName = "NXT Sandbox",
        .window = {.title = "NXT Sandbox"},
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .culling = options.culling,
        .workerCount = options.workerCount,
        .presentMode = options.presentMode,
        .profiler = options.profiler,
    });
    if (!engineInstance) {
        return 1;
    }

    if (!options.meshPath.empty()) {
        const gltf::GltfLoadResult loaded = gltf::loadGltfFile(options.contentRoot, options.meshPath);
        if (!loaded.ok()) {
            NXT_LOG_ERROR(Assets, Loaders, "mesh load failed: error={} path={} detail={}",
                          static_cast<int>(loaded.error), options.meshPath, loaded.detail);
            return 1;
        }

        NXT_LOG_INFO(Assets, Loaders, "mesh loaded: vertices={} indices={} indexed={}", loaded.mesh.vertexCount(),
                     loaded.mesh.indexCount(), loaded.mesh.indexed());

        const bool uploaded = engineInstance->uploadMesh(renderer::MeshUploadData{
            .vertices = std::as_bytes(std::span{loaded.mesh.vertices}),
            .vertexStride = static_cast<std::uint32_t>(sizeof(assets::CpuVertex)),
            .indices = loaded.mesh.indices,
        });
        if (!uploaded) {
            NXT_LOG_ERROR(Assets, Loaders, "mesh upload failed: path={}", options.meshPath);
            return 1;
        }
    }

    // 벤치마크 헤더는 측정 전에 적용된 설정을 그대로 남긴다. 이 줄과 결과 줄만
    // 있으면 나중에 같은 조건을 재현할 수 있다. workers는 자동(0)이 아니라 실제
    // 만들어진 수를 찍는다.
    if (options.benchmark) {
        NXT_LOG_INFO(Engine, None,
                     "benchmark: settings objects={} frames={} warmup={} workers={} culling={} profiler={} "
                     "present={} build={}",
                     options.objectCount, options.benchmarkFrames, options.benchmarkWarmup,
                     engineInstance->workerCount(), options.culling ? "on" : "off", options.profiler ? "on" : "off",
                     presentModeName(options.presentMode), NXT_BUILD_TYPE);
    }

    // 앱은 지속 상태인 World만 채운다. GPU 버퍼·파이프라인·프레임 루프는 엔진이
    // 소유하고, 렌더러는 매 프레임 World를 참조로 받는다.
    if (options.meshPath.empty()) {
        buildWorld(engineInstance->world(), options.objectCount);
        NXT_LOG_INFO(Renderer, World, "world built: objects={} culling={} present={} profiler={}",
                     engineInstance->world().objectCount(), options.culling ? "on" : "off",
                     presentModeName(options.presentMode), options.profiler ? "on" : "off");
    } else {
        NXT_LOG_INFO(Renderer, World, "world skipped: --mesh draws the uploaded mesh only");
    }

    // 창이 닫힐 때까지 이벤트 · 프레임 · 리사이즈 · fps 로그를 엔진이 처리한다.
    // 벤치마크 모드는 정해진 프레임만 돌고 스스로 종료한다.
    if (options.benchmark) {
        engineInstance->runBenchmark(options.benchmarkWarmup, options.benchmarkFrames);
    } else {
        engineInstance->run();
    }

    return 0;
}
