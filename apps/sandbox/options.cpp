#include "options.hpp"
#include <nxt/renderer/frame_context.hpp>

#include <charconv>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string_view>
#include <system_error>
#include <vector>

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
 * @brief 부호 없는 64비트 십진수 인자를 읽는다.
 *
 * 업로드 예산처럼 32비트보다 클 수 있는 값에 쓴다.
 */
bool parseUnsigned64(std::string_view text, const char* option, std::uint64_t& value) {
    std::uint64_t parsed = 0;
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
    // 3-D0-1: 옵션 표가 파싱 규칙의 단일 출처이다. 각 행이 값의 개수와 변환을
    // 들고 있고, 본문은 표를 순서대로 적용하기만 한다. 조합 검사는 표 뒤에 둔다.
    using Handler = std::function<bool(Options&, const std::vector<std::string_view>&)>;

    const auto featureOnOff = [](const char* name, bool engine::RenderFeatures::*field) {
        return [name, field](Options& options, const std::vector<std::string_view>& values) {
            return parseOnOff(values[0], name, options.features.*field);
        };
    };

    const auto countOpt = [](const char* name, std::uint32_t Options::*field, bool Options::*specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            std::uint32_t parsed = 0;
            if (!parsePositiveCount(values[0], name, parsed)) {
                return false;
            }
            options.*field = parsed;
            if (specified != nullptr) {
                options.*specified = true;
            }
            return true;
        };
    };

    const auto nonNegOpt = [](const char* name, std::uint32_t Options::*field, bool Options::*specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            std::uint32_t parsed = 0;
            if (!parseNonNegativeCount(values[0], name, parsed)) {
                return false;
            }
            options.*field = parsed;
            if (specified != nullptr) {
                options.*specified = true;
            }
            return true;
        };
    };

    const auto floatOpt = [](const char* name, float Options::*field, bool Options::*specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            float parsed = 0.0f;
            if (!parsePositiveFloat(values[0], name, parsed)) {
                return false;
            }
            options.*field = parsed;
            if (specified != nullptr) {
                options.*specified = true;
            }
            return true;
        };
    };

    const auto vec3Opt = [](const char* name, math::Vec3 Options::*field, bool Options::*specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            math::Vec3 value;
            if (!parseFloat(values[0], name, value.x) || !parseFloat(values[1], name, value.y) ||
                !parseFloat(values[2], name, value.z)) {
                return false;
            }
            options.*field = value;
            options.*specified = true;
            return true;
        };
    };

    const auto flagOpt = [](bool Options::*field) {
        return [field](Options& options, const std::vector<std::string_view>&) {
            options.*field = true;
            return true;
        };
    };

    struct Spec {
        const char* name;
        int arity;
        Handler apply;
    };

    const Spec kSpecs[] = {
        {"--objects", 1, countOpt("--objects", &Options::objectCount, &Options::objectsSpecified)},
        {"--workers", 1, countOpt("--workers", &Options::workerCount, nullptr)},
        {"--load-workers", 1, countOpt("--load-workers", &Options::loadWorkerCount, nullptr)},
        {"--upload-bytes", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint64_t parsed = 0;
             if (!parseUnsigned64(values[0], "--upload-bytes", parsed)) {
                 return false;
             }
             options.uploadBytesPerFrame = parsed;
             return true;
         }},
        {"--scene", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
             if (text == "demo") {
                 options.sceneKind = SceneKind::Demo;
             } else if (text == "mesh") {
                 options.sceneKind = SceneKind::Mesh;
             } else if (text == "objects") {
                 options.sceneKind = SceneKind::Objects;
             } else {
                 std::fprintf(stderr, "invalid --scene: %.*s\n", static_cast<int>(text.size()), text.data());
                 return false;
             }
             return true;
         }},
        {"--frames", 1, countOpt("--frames", &Options::benchmarkFrames, &Options::framesSpecified)},
        {"--transitions", 1, countOpt("--transitions", &Options::stressTransitions, &Options::transitionsSpecified)},
        {"--warmup", 1, nonNegOpt("--warmup", &Options::benchmarkWarmup, &Options::warmupSpecified)},
        {"--transition-at", 1, nonNegOpt("--transition-at", &Options::transitionAt, &Options::transitionSpecified)},
        {"--culling", 1, featureOnOff("--culling", &engine::RenderFeatures::culling)},
        {"--depth", 1, featureOnOff("--depth", &engine::RenderFeatures::depthEnabled)},
        {"--camera", 1, featureOnOff("--camera", &engine::RenderFeatures::cameraEnabled)},
        {"--projection", 1, featureOnOff("--projection", &engine::RenderFeatures::projectionEnabled)},
        {"--view", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
             if (text == "2d") {
                 options.features.projectionMode = engine::ProjectionMode::Orthographic;
             } else if (text == "3d") {
                 options.features.projectionMode = engine::ProjectionMode::Perspective;
             } else {
                 std::fprintf(stderr, "invalid --view: %.*s\n", static_cast<int>(text.size()), text.data());
                 return false;
             }
             return true;
         }},
        {"--profiler", 1, featureOnOff("--profiler", &engine::RenderFeatures::profiler)},
        {"--multipass", 1, featureOnOff("--multipass", &engine::RenderFeatures::multipass)},
        {"--skybox", 1, featureOnOff("--skybox", &engine::RenderFeatures::skybox)},
        {"--grid", 1, featureOnOff("--grid", &engine::RenderFeatures::grid)},
        {"--env", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
             if (text == "dark") {
                 options.features.environmentPreset = renderer::EnvironmentPreset::Dark;
             } else if (text == "neutral") {
                 options.features.environmentPreset = renderer::EnvironmentPreset::Neutral;
             } else if (text == "scientific") {
                 options.features.environmentPreset = renderer::EnvironmentPreset::Scientific;
             } else {
                 std::fprintf(stderr, "invalid --env: %.*s\n", static_cast<int>(text.size()), text.data());
                 return false;
             }
             return true;
         }},
        {"--grid-scale", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             float parsed = 0.0f;
             if (!parsePositiveFloat(values[0], "--grid-scale", parsed)) {
                 return false;
             }
             options.features.gridScale = parsed;
             return true;
         }},
        {"--transform", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (!parseOnOff(values[0], "--transform", options.features.transformEnabled)) {
                 return false;
             }
             options.transformSpecified = true;
             return true;
         }},
        {"--camera-move", 3, vec3Opt("--camera-move", &Options::cameraMove, &Options::cameraMoveSpecified)},
        {"--camera-eye", 3, vec3Opt("--camera-eye", &Options::cameraEye, &Options::cameraEyeSpecified)},
        {"--camera-target", 3, vec3Opt("--camera-target", &Options::cameraTarget, &Options::cameraTargetSpecified)},
        {"--camera-up", 3, vec3Opt("--camera-up", &Options::cameraUp, &Options::cameraUpSpecified)},
        {"--camera-speed", 1, floatOpt("--camera-speed", &Options::cameraSpeed, &Options::cameraSpeedSpecified)},
        {"--camera-sensitivity", 1,
         floatOpt("--camera-sensitivity", &Options::cameraSensitivity, &Options::cameraSensitivitySpecified)},
        {"--near", 1, floatOpt("--near", &Options::nearPlane, &Options::nearSpecified)},
        {"--far", 1, floatOpt("--far", &Options::farPlane, &Options::farSpecified)},
        {"--fov", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             float degrees = 0.0f;
             if (!parsePositiveFloat(values[0], "--fov", degrees)) {
                 return false;
             }
             options.fovYRadians = degrees * (renderer::kPiRadians / 180.0f);
             options.fovSpecified = true;
             return true;
         }},
        {"--camera-motion", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view motion = values[0];
             if (motion == "none") {
                 options.cameraMotion = CameraMotion::None;
             } else if (motion == "move") {
                 options.cameraMotion = CameraMotion::Move;
             } else if (motion == "rotate") {
                 options.cameraMotion = CameraMotion::Rotate;
             } else if (motion == "zoom") {
                 options.cameraMotion = CameraMotion::Zoom;
             } else {
                 std::fprintf(stderr, "invalid --camera-motion: %.*s\n", static_cast<int>(motion.size()),
                              motion.data());
                 return false;
             }
             options.cameraMotionSpecified = true;
             return true;
         }},
        {"--benchmark", 0, flagOpt(&Options::benchmark)},
        {"--stress", 0, flagOpt(&Options::stress)},
        {"--frame-hash", 0, flagOpt(&Options::frameHash)},
        {"--capture-frame", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!parseNonNegativeCount(values[0], "--capture-frame", parsed)) {
                 return false;
             }
             options.captureFrame = parsed;
             return true;
         }},
        {"--capture", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--capture requires a non-empty path\n");
                 return false;
             }
             options.capturePath = values[0];
             return true;
         }},
        {"--capture-json", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--capture-json requires a non-empty path\n");
                 return false;
             }
             options.captureJsonPath = values[0];
             return true;
         }},
        {"--report-json", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--report-json requires a non-empty path\n");
                 return false;
             }
             options.reportPath = values[0];
             return true;
         }},
        {"--log-level", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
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
             return true;
         }},
        {"--present", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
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
             return true;
         }},
        {"--content", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             options.contentRoot = values[0];
             options.contentSpecified = true;
             return true;
         }},
        {"--mesh", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--mesh requires a non-empty path\n");
                 return false;
             }
             options.meshPaths.emplace_back(values[0]);
             return true;
         }},
        {"--texture", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--texture requires a non-empty path\n");
                 return false;
             }
             options.texturePaths.emplace_back(values[0]);
             return true;
         }},
    };

    for (int index = 1; index < argc; ++index) {
        const std::string_view argument{argv[index]};
        const Spec* found = nullptr;
        for (const Spec& spec : kSpecs) {
            if (argument == spec.name) {
                found = &spec;
                break;
            }
        }
        if (found == nullptr) {
            std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(argument.size()), argument.data());
            return false;
        }
        if ((index + found->arity) >= argc) {
            std::fprintf(stderr, "%s requires a value\n", found->name);
            return false;
        }
        std::vector<std::string_view> values;
        for (int offset = 1; offset <= found->arity; ++offset) {
            values.emplace_back(argv[index + offset]);
        }
        index += found->arity;
        if (!found->apply(options, values)) {
            return false;
        }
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
    if (!options.features.cameraEnabled && (options.cameraMotion != CameraMotion::None)) {
        std::fprintf(stderr, "--camera-motion requires --camera on\n");
        return false;
    }

    // 생성 시점 행렬을 재사용하므로 run() 전 이동도 반영되지 않는다.
    if (!options.features.cameraEnabled && options.cameraMoveSpecified) {
        std::fprintf(stderr, "--camera-move requires --camera on\n");
        return false;
    }

    // 3-A5: 입력 컨트롤러는 카메라 행렬을 매 프레임 다시 계산하는 실행에서만 돈다.
    if (!options.features.cameraEnabled && (options.cameraSpeedSpecified || options.cameraSensitivitySpecified)) {
        std::fprintf(stderr, "--camera-speed and --camera-sensitivity require --camera on\n");
        return false;
    }

    // 3-B4: FOV·near·far는 프레임마다 투영을 다시 계산하는 경로에만 반영된다.
    // --camera off는 생성 시점 투영을 캐시하므로 값을 줘도 화면에 적용되지 않는다.
    if (!options.features.cameraEnabled && (options.fovSpecified || options.nearSpecified || options.farSpecified)) {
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
         options.cameraMoveSpecified || !options.features.cameraEnabled || options.cameraMotionSpecified ||
         options.fovSpecified || options.nearSpecified || options.farSpecified || options.transformSpecified ||
         options.sceneKind.has_value() || options.cameraEyeSpecified || options.cameraTargetSpecified ||
         options.cameraUpSpecified)) {
        std::fprintf(stderr, "--stress cannot be combined with --mesh, --texture, --objects, --benchmark, "
                             "--transition-at, --camera-move, --camera, --camera-motion, --fov, --near, --far, "
                             "--scene, --camera-eye/target/up, or --transform\n");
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

    // 3-D0-2: 캡처 프레임은 벤치마크 구간 안에 있어야 한다.
    if (options.captureFrame.has_value() && options.benchmark &&
        (*options.captureFrame >= options.benchmarkWarmup + options.benchmarkFrames)) {
        std::fprintf(stderr, "--capture-frame must be less than warmup+frames\n");
        return false;
    }

    // 3-D1: --scene은 실제 월드 선택과 어긋나면 거부한다.
    if (options.sceneKind.has_value()) {
        const bool isObjects = options.objectsSpecified;
        const bool isMesh = !options.meshPaths.empty();
        const bool mismatch = ((*options.sceneKind == SceneKind::Objects) != isObjects) ||
                              ((*options.sceneKind == SceneKind::Mesh) != isMesh) ||
                              ((*options.sceneKind == SceneKind::Demo) && (isObjects || isMesh));
        if (mismatch) {
            std::fprintf(stderr, "--scene does not match --objects/--mesh selection\n");
            return false;
        }
    }

    // 3-D1: 절대 카메라는 상대 이동과 겹칠 수 없다.
    const bool absoluteCamera =
        options.cameraEyeSpecified || options.cameraTargetSpecified || options.cameraUpSpecified;
    if (absoluteCamera && options.cameraMoveSpecified) {
        std::fprintf(stderr, "--camera-eye/--camera-target/--camera-up cannot be combined with --camera-move\n");
        return false;
    }
    if (absoluteCamera && !options.features.cameraEnabled) {
        std::fprintf(stderr, "--camera-eye/--camera-target/--camera-up require --camera on\n");
        return false;
    }
    if (absoluteCamera && options.objectsSpecified) {
        std::fprintf(stderr, "--camera-eye/--camera-target/--camera-up require --mesh or the default demo scene\n");
        return false;
    }

    // 3-D3: 정사영은 투영이 켜져 있고 World 공간 월드에서만 의미가 있다.
    if ((options.features.projectionMode == engine::ProjectionMode::Orthographic) &&
        !options.features.projectionEnabled) {
        std::fprintf(stderr, "--view 2d requires --projection on\n");
        return false;
    }
    if ((options.features.projectionMode == engine::ProjectionMode::Orthographic) && options.objectsSpecified) {
        std::fprintf(stderr, "--view 2d requires --mesh or the default demo scene\n");
        return false;
    }

    // 3-D2: 전체 리포트는 벤치마크 실행에서만 쓴다.
    if (!options.reportPath.empty() && !options.benchmark) {
        std::fprintf(stderr, "--report-json requires --benchmark\n");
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
