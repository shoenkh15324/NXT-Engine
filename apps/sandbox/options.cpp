#include "options.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <system_error>

namespace nxt::sandbox {

namespace {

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
 * @brief on|off 인자를 읽는다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
bool parseOnOff(std::string_view text, const char* option, bool& value) {
    if (text == "on") {
        value = true;
        return true;
    }
    if (text == "off") {
        value = false;
        return true;
    }

    std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
    return false;
}

/**
 * @brief 부호 있는 실수 인자를 읽는다.
 *
 * 카메라 이동처럼 음수·소수 성분이 필요한 옵션에 쓴다. 빈 문자열, 남는 문자,
 * nan·inf는 거부한다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
bool parseFloat(std::string_view text, const char* option, float& value) {
    float parsed = 0.0f;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid = (error != std::errc{}) || (end != text.data() + text.size()) || !std::isfinite(parsed);
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

/**
 * @brief 0보다 큰 유한 실수 인자를 읽는다.
 *
 * 속도·감도처럼 0이나 음수가 의미 없는 옵션에 쓴다.
 */
bool parsePositiveFloat(std::string_view text, const char* option, float& value) {
    float parsed = 0.0f;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid =
        (error != std::errc{}) || (end != text.data() + text.size()) || !std::isfinite(parsed) || !(parsed > 0.0f);
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

} // namespace

bool parseArguments(int argc, char* argv[], Options& options) {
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
            options.objectsSpecified = true;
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

        if (argument == "--load-workers") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--load-workers requires a value\n");
                return false;
            }
            if (!parsePositiveCount(argv[++index], "--load-workers", options.loadWorkerCount)) {
                return false;
            }
            continue;
        }

        if (argument == "--culling") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--culling requires on|off\n");
                return false;
            }
            if (!parseOnOff(argv[++index], "--culling", options.culling)) {
                return false;
            }
            continue;
        }

        if (argument == "--depth") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--depth requires on|off\n");
                return false;
            }
            if (!parseOnOff(argv[++index], "--depth", options.depthEnabled)) {
                return false;
            }
            continue;
        }

        if (argument == "--transform") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--transform requires on|off\n");
                return false;
            }
            if (!parseOnOff(argv[++index], "--transform", options.transformEnabled)) {
                return false;
            }
            options.transformSpecified = true;
            continue;
        }

        if (argument == "--profiler") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--profiler requires on|off\n");
                return false;
            }
            if (!parseOnOff(argv[++index], "--profiler", options.profiler)) {
                return false;
            }
            continue;
        }

        if (argument == "--camera-move") {
            if ((index + 3) >= argc) {
                std::fprintf(stderr, "--camera-move requires DX DY DZ\n");
                return false;
            }

            math::Vec3 offset;
            if (!parseFloat(argv[++index], "--camera-move", offset.x) ||
                !parseFloat(argv[++index], "--camera-move", offset.y) ||
                !parseFloat(argv[++index], "--camera-move", offset.z)) {
                return false;
            }
            options.cameraMove = offset;
            options.cameraMoveSpecified = true;
            continue;
        }

        if (argument == "--camera") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--camera requires on|off\n");
                return false;
            }
            if (!parseOnOff(argv[++index], "--camera", options.cameraEnabled)) {
                return false;
            }
            continue;
        }

        if (argument == "--camera-motion") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--camera-motion requires none|move|rotate|zoom\n");
                return false;
            }

            const std::string_view motion{argv[++index]};
            if (motion == "none") {
                options.cameraMotion = CameraMotion::None;
            } else if (motion == "move") {
                options.cameraMotion = CameraMotion::Move;
            } else if (motion == "rotate") {
                options.cameraMotion = CameraMotion::Rotate;
            } else if (motion == "zoom") {
                options.cameraMotion = CameraMotion::Zoom;
            } else {
                std::fprintf(stderr, "invalid --camera-motion: %.*s\n", static_cast<int>(motion.size()), motion.data());
                return false;
            }
            options.cameraMotionSpecified = true;
            continue;
        }

        if (argument == "--camera-speed") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--camera-speed requires a value\n");
                return false;
            }
            if (!parsePositiveFloat(argv[++index], "--camera-speed", options.cameraSpeed)) {
                return false;
            }
            options.cameraSpeedSpecified = true;
            continue;
        }

        if (argument == "--camera-sensitivity") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--camera-sensitivity requires a value\n");
                return false;
            }
            if (!parsePositiveFloat(argv[++index], "--camera-sensitivity", options.cameraSensitivity)) {
                return false;
            }
            options.cameraSensitivitySpecified = true;
            continue;
        }

        if (argument == "--projection") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--projection requires on|off\n");
                return false;
            }
            if (!parseOnOff(argv[++index], "--projection", options.projectionEnabled)) {
                return false;
            }
            continue;
        }

        if (argument == "--fov") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--fov requires an angle in degrees\n");
                return false;
            }

            float degrees = 0.0f;
            if (!parsePositiveFloat(argv[++index], "--fov", degrees)) {
                return false;
            }
            options.fovYRadians = degrees * (renderer::kPiRadians / 180.0f);
            options.fovSpecified = true;
            continue;
        }

        if (argument == "--near") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--near requires a value\n");
                return false;
            }
            if (!parsePositiveFloat(argv[++index], "--near", options.nearPlane)) {
                return false;
            }
            options.nearSpecified = true;
            continue;
        }

        if (argument == "--far") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--far requires a value\n");
                return false;
            }
            if (!parsePositiveFloat(argv[++index], "--far", options.farPlane)) {
                return false;
            }
            options.farSpecified = true;
            continue;
        }

        if (argument == "--benchmark") {
            options.benchmark = true;
            continue;
        }

        if (argument == "--stress") {
            options.stress = true;
            continue;
        }

        if (argument == "--transition-at") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--transition-at requires a value\n");
                return false;
            }
            if (!parseNonNegativeCount(argv[++index], "--transition-at", options.transitionAt)) {
                return false;
            }
            options.transitionSpecified = true;
            continue;
        }

        if (argument == "--transitions") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--transitions requires a value\n");
                return false;
            }
            if (!parsePositiveCount(argv[++index], "--transitions", options.stressTransitions)) {
                return false;
            }
            options.transitionsSpecified = true;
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
                options.logLevel = core::log::LogLevel::Trace;
            } else if (text == "debug") {
                options.logLevel = core::log::LogLevel::Debug;
            } else if (text == "info") {
                options.logLevel = core::log::LogLevel::Info;
            } else if (text == "warn") {
                options.logLevel = core::log::LogLevel::Warn;
            } else if (text == "error") {
                options.logLevel = core::log::LogLevel::Error;
            } else if (text == "fatal") {
                options.logLevel = core::log::LogLevel::Fatal;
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
            using graphics::rhi::PresentMode;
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
            options.contentSpecified = true;
            continue;
        }

        if (argument == "--mesh") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--mesh requires a glTF path\n");
                return false;
            }
            options.meshPaths.emplace_back(argv[++index]);
            if (options.meshPaths.back().empty()) {
                std::fprintf(stderr, "--mesh requires a non-empty path\n");
                return false;
            }
            continue;
        }

        if (argument == "--texture") {
            if ((index + 1) >= argc) {
                std::fprintf(stderr, "--texture requires a glTF path\n");
                return false;
            }
            options.texturePaths.emplace_back(argv[++index]);
            if (options.texturePaths.back().empty()) {
                std::fprintf(stderr, "--texture requires a non-empty path\n");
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

    // 카메라 동작은 측정 프레임에서만 주입된다. 일반 실행에서 조용히 무시하면
    // "설정을 줬는데 적용되지 않았다"는 재현성 문제가 생긴다.
    if (!options.benchmark && options.cameraMotionSpecified) {
        std::fprintf(stderr, "--camera-motion requires --benchmark\n");
        return false;
    }

    // 행렬을 다시 계산하지 않는 실행에서는 움직일 카메라가 프레임 경로에 없다.
    if (!options.cameraEnabled && (options.cameraMotion != CameraMotion::None)) {
        std::fprintf(stderr, "--camera-motion requires --camera on\n");
        return false;
    }

    // 생성 시점 행렬을 재사용하므로 run() 전 이동도 반영되지 않는다.
    if (!options.cameraEnabled && options.cameraMoveSpecified) {
        std::fprintf(stderr, "--camera-move requires --camera on\n");
        return false;
    }

    // 3-A5: 입력 컨트롤러는 카메라 행렬을 매 프레임 다시 계산하는 실행에서만 돈다.
    if (!options.cameraEnabled && (options.cameraSpeedSpecified || options.cameraSensitivitySpecified)) {
        std::fprintf(stderr, "--camera-speed and --camera-sensitivity require --camera on\n");
        return false;
    }

    // 3-B4: FOV·near·far는 프레임마다 투영을 다시 계산하는 경로에만 반영된다.
    // --camera off는 생성 시점 투영을 캐시하므로 값을 줘도 화면에 적용되지 않는다.
    if (!options.cameraEnabled && (options.fovSpecified || options.nearSpecified || options.farSpecified)) {
        std::fprintf(stderr, "--fov, --near, and --far require --camera on\n");
        return false;
    }

    // 벤치마크·스트레스는 키보드·마우스를 주입하지 않는다. 받은 값을 쓰지 않으면
    // 재현성 문제가 생기므로 조용히 무시하지 않고 거부한다.
    if ((options.benchmark || options.stress) && (options.cameraSpeedSpecified || options.cameraSensitivitySpecified)) {
        std::fprintf(stderr, "--camera-speed and --camera-sensitivity require an interactive run\n");
        return false;
    }

    // 전환과 카메라 동작을 같은 프레임에 겹치면 어느 쪽 비용인지 나눌 수 없다.
    if (options.transitionSpecified && (options.cameraMotion != CameraMotion::None)) {
        std::fprintf(stderr, "--transition-at cannot be combined with --camera-motion\n");
        return false;
    }

    if (!options.stress && options.transitionsSpecified) {
        std::fprintf(stderr, "--transitions requires --stress\n");
        return false;
    }

    // 전환 주입은 측정 프레임 번호를 쓰므로 벤치마크 모드에서만 의미가 있다.
    if (!options.benchmark && options.transitionSpecified) {
        std::fprintf(stderr, "--transition-at requires --benchmark\n");
        return false;
    }

    if (options.transitionSpecified && (options.transitionAt >= options.benchmarkFrames)) {
        std::fprintf(stderr, "--transition-at must be less than --frames (%u >= %u)\n", options.transitionAt,
                     options.benchmarkFrames);
        return false;
    }

    // 모드를 섞으면 어떤 월드를 먼저 만들지 모호해진다. 스트레스는 자기가 씬을
    // 만들고 전환하므로 다른 월드 옵션과 함께 쓸 수 없다.
    if (options.stress &&
        (!options.meshPaths.empty() || options.objectsSpecified || options.benchmark || options.transitionSpecified ||
         options.cameraMoveSpecified || !options.cameraEnabled || options.cameraMotionSpecified ||
         options.fovSpecified || options.nearSpecified || options.farSpecified || options.transformSpecified)) {
        std::fprintf(stderr, "--stress cannot be combined with --mesh, --texture, --objects, --benchmark, "
                             "--transition-at, --camera-move, --camera, --camera-motion, --fov, --near, --far, "
                             "or --transform\n");
        return false;
    }

    // 카메라 이동은 World 공간 오브젝트에만 적용된다. Phase 1 clip 공간 회귀
    // 월드에서는 화면 결과가 바뀌지 않으므로 조용히 무시하지 않고 거부한다.
    if (options.objectsSpecified && options.cameraMoveSpecified) {
        std::fprintf(stderr, "--camera-move requires --mesh or the default demo scene\n");
        return false;
    }

    // 3-B4: FOV·near·far도 World 공간 오브젝트에만 반영된다. clip 공간 회귀
    // 월드는 투영 행렬을 쓰지 않으므로 값을 줘도 화면이 바뀌지 않는다.
    if (options.objectsSpecified && (options.fovSpecified || options.nearSpecified || options.farSpecified)) {
        std::fprintf(stderr, "--fov, --near, and --far require --mesh or the default demo scene\n");
        return false;
    }

    // 3-C4: --transform은 World 공간 배치 변환을 끄는 측정 스위치이다. clip 공간
    // 회귀 월드는 SceneObject::transform으로 clip 좌표를 만들므로 대상이 아니다.
    if (options.objectsSpecified && options.transformSpecified) {
        std::fprintf(stderr, "--transform requires --mesh or the default demo scene\n");
        return false;
    }

    return true;
}

const char* presentModeName(graphics::rhi::PresentMode mode) noexcept {
    using graphics::rhi::PresentMode;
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

const char* cameraMotionName(CameraMotion motion) noexcept {
    switch (motion) {
        case CameraMotion::None:
            return "none";
        case CameraMotion::Move:
            return "move";
        case CameraMotion::Rotate:
            return "rotate";
        case CameraMotion::Zoom:
            return "zoom";
    }
    return "unknown";
}

} // namespace nxt::sandbox
