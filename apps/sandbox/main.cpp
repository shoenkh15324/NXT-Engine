#include "benchmark_report.hpp"
#include "capture.hpp"
#include "logging.hpp"
#include "options.hpp"
#include "scene.hpp"
#include "shader_loader.hpp"
#include "stress.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/renderer/camera/camera.hpp>
#include <string>
#include <vector>

namespace {

/// @brief 3-A4 카메라 측정에서 한 프레임에 적용하는 이동량이다. 월드 단위.
constexpr float kCameraMotionStep = 0.1f;

/// @brief 3-A4 카메라 측정에서 한 프레임에 적용하는 회전·FOV 변화량이다. 라디안.
constexpr float kCameraMotionDelta = 0.01f;

/// @brief 라디안을 도로 바꾸는 배율이다. 측정 로그를 사람이 읽기 쉽게 남긴다.
constexpr float kRadiansToDegrees = 180.0f / nxt::renderer::kPiRadians;

/**
 * @brief 측정 프레임마다 카메라를 조금 움직여 행렬이 매 프레임 바뀌게 한다.
 *
 * 부호를 매 프레임 뒤집어 두 상태를 오가게 한다. 한 방향으로 누적하면 씬이
 * 프러스텀 밖으로 나가 draw call 수가 달라져 프레임 비용 비교가 흐려진다.
 * 값은 3-A2 계약을 항상 통과하는 크기라 반환 오류는 무시한다.
 *
 * @param[in,out] camera        움직일 카메라.
 * @param[in]     motion        적용할 동작. None이면 아무것도 하지 않는다.
 * @param[in]     measuredFrame 0부터 세는 측정 프레임 번호. 부호를 정한다.
 */
void applyCameraMotion(nxt::renderer::Camera& camera, nxt::sandbox::CameraMotion motion, std::size_t measuredFrame) {
    const float sign = ((measuredFrame % 2) == 0) ? 1.0f : -1.0f;

    switch (motion) {
        case nxt::sandbox::CameraMotion::Move:
            (void)camera.move(nxt::math::Vec3{kCameraMotionStep * sign, 0.0f, 0.0f});
            break;
        case nxt::sandbox::CameraMotion::Rotate:
            (void)camera.rotate(kCameraMotionDelta * sign, 0.0f);
            break;
        case nxt::sandbox::CameraMotion::Zoom:
            (void)camera.zoom(kCameraMotionDelta * sign);
            break;
        case nxt::sandbox::CameraMotion::None:
            break;
    }
}

/**
 * @brief 3-B4 투영 파라미터와 3-D1 절대 카메라를 엔진 카메라에 적용한다.
 *
 * 지정된 값만 덮어쓰고 전체 카메라를 계약으로 검사한다. 하나라도 어기면
 * 카메라를 바꾸지 않고 false를 돌려주어, 잘못된 카메라로 프레임을 재는 일을 막는다.
 *
 * @param[in,out] engine  카메라를 가진 엔진.
 * @param[in]     options 명령행 옵션.
 * @return 적용·검증에 성공하면 true. 카메라 관련 지정이 없으면 아무것도 하지 않는다.
 */
bool applyCameraOptions(nxt::engine::Engine& engine, const nxt::sandbox::Options& options) {
    const bool anyCamera = options.fovSpecified || options.nearSpecified || options.farSpecified ||
                           options.cameraEyeSpecified || options.cameraTargetSpecified || options.cameraUpSpecified;
    nxt::renderer::Camera& camera = engine.camera();
    if (!anyCamera) {
        // 기본 카메라는 시선 높이가 기준면(y=0)과 같아 그리드가 한 줄로 눌린다.
        // 시작 자세를 평면 위로 올린다 (4-A5). eye를 지정하면 아래에서 덮어쓴다.
        camera.eye.y = 2.0f;
        return true;
    }

    if (options.cameraEyeSpecified) {
        camera.eye = options.cameraEye;
    } else {
        camera.eye.y = 2.0f;
    }
    if (options.cameraTargetSpecified) {
        camera.target = options.cameraTarget;
    }
    if (options.cameraUpSpecified) {
        camera.up = options.cameraUp;
    }
    if (options.fovSpecified) {
        camera.fovYRadians = options.fovYRadians;
    }
    if (options.nearSpecified) {
        camera.nearPlane = options.nearPlane;
    }
    if (options.farSpecified) {
        camera.farPlane = options.farPlane;
    }

    const nxt::renderer::CameraValidation validation = camera.validate();
    if (!validation.ok()) {
        NXT_LOG_ERROR(Renderer, None,
                      "camera rejected: error={} eye=({}, {}, {}) target=({}, {}, {}) fov={:.1f}deg near={} far={}",
                      static_cast<int>(validation.error), camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x,
                      camera.target.y, camera.target.z, camera.fovYRadians * kRadiansToDegrees, camera.nearPlane,
                      camera.farPlane);
        return false;
    }

    NXT_LOG_INFO(Renderer, None,
                 "camera applied: eye=({}, {}, {}) target=({}, {}, {}) up=({}, {}, {}) fov={:.1f}deg near={} far={}",
                 camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x, camera.target.y, camera.target.z,
                 camera.up.x, camera.up.y, camera.up.z, camera.fovYRadians * kRadiansToDegrees, camera.nearPlane,
                 camera.farPlane);
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    nxt::sandbox::Options options;
    if (!nxt::sandbox::parseArguments(argc, argv, options)) {
        return 1;
    }

    nxt::sandbox::printBanner();

    // 터미널과 파일에 동시에 기록한다. 둘 다 같은 레코드를 받는다.
    nxt::sandbox::ConsoleLogSink consoleSink;
    nxt::sandbox::FileLogSink fileSink(nxt::sandbox::FileLogSink::defaultPath());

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
    const std::vector<std::uint32_t> vertexShader = nxt::sandbox::loadSpirv(shaderDir / "triangle.vert.spv");
    const std::vector<std::uint32_t> fragmentShader = nxt::sandbox::loadSpirv(shaderDir / "triangle.frag.spv");
    const std::vector<std::uint32_t> skyVertexShader = nxt::sandbox::loadSpirv(shaderDir / "sky.vert.spv");
    const std::vector<std::uint32_t> skyFragmentShader = nxt::sandbox::loadSpirv(shaderDir / "sky.frag.spv");
    const std::vector<std::uint32_t> gridVertexShader = nxt::sandbox::loadSpirv(shaderDir / "grid.vert.spv");
    const std::vector<std::uint32_t> gridFragmentShader = nxt::sandbox::loadSpirv(shaderDir / "grid.frag.spv");
    if (vertexShader.empty() || fragmentShader.empty() || skyVertexShader.empty() || skyFragmentShader.empty() ||
        gridVertexShader.empty() || gridFragmentShader.empty()) {
        NXT_LOG_ERROR(Engine, None, "shader load failed: {}", shaderDir.string());
        return 1;
    }

    // 인자 없이 실행하면 Phase 2 데모(텍스처 쿼드)를 보여 준다. --mesh가 있으면
    // 그 목록을, --objects가 있으면 Phase 1의 clip 공간 10만 삼각형 회귀 월드를
    // 만든다. 데모·스트레스는 저장소의 테스트 fixture를 그대로 쓰므로 --content를
    // 주지 않았을 때만 fixture 디렉터리를 기준으로 삼는다.
    const bool demoMode = options.meshPaths.empty() && !options.objectsSpecified;
    if ((demoMode || options.stress) && !options.contentSpecified) {
        options.contentRoot = NXT_FIXTURES_DIR;
    }

    // 창 · instance · device · swapchain · 렌더러 · 프레임 루프를 엔진이 조립하고
    // 소유한다. 앱은 셰이더와 창 설정만 넘긴다. 셰이더 배열은 create()가 끝나면
    // 버려도 된다 — 파이프라인을 만드는 동안만 읽는다.
    // cameraControl은 앱이 계산해 features에 넣는다 (3-D0-1).
    options.features.cameraControl = !options.benchmark && !options.stress && options.features.cameraEnabled;

    const nxt::engine::EngineDesc desc{
        .appName = "NXT Sandbox",
        .window = {.title = "NXT Sandbox"},
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .skyVertexShader = skyVertexShader,
        .skyFragmentShader = skyFragmentShader,
        .gridVertexShader = gridVertexShader,
        .gridFragmentShader = gridFragmentShader,
        .workerCount = options.workerCount,
        .contentRoot = options.contentRoot,
        .loadWorkerCount = options.loadWorkerCount,
        .presentMode = options.presentMode,
        .cameraMoveSpeed = options.cameraSpeed,
        .cameraLookSensitivity = options.cameraSensitivity,
        .features = options.features,
        .uploadBytesPerFrame = options.uploadBytesPerFrame,
    };

    // 2-C5: 정상·손상 씬 100회 전환과 로딩·업로드·전환 시점 종료 주입.
    if (options.stress) {
        bool ok = true;
        {
            auto engineInstance = nxt::engine::Engine::create(desc);
            if (!engineInstance) {
                return 1;
            }
            ok = nxt::sandbox::runTransitionStress(*engineInstance, options);
        }

        if (ok) {
            ok = nxt::sandbox::runShutdownStress(desc);
        }

        NXT_LOG_INFO(Engine, None, "stress: result status={}", ok ? "pass" : "fail");
        return ok ? 0 : 1;
    }

    auto engineInstance = nxt::engine::Engine::create(desc);
    if (!engineInstance) {
        return 1;
    }

    if (!applyCameraOptions(*engineInstance, options)) {
        return 1;
    }

    // 3-D0-2: 캡처 예약은 제시 프레임 번호로 한다.
    if (options.captureFrame.has_value()) {
        engineInstance->requestCaptureAt(*options.captureFrame);
    }

    std::vector<std::filesystem::path> fixtureFiles;
    if (!options.meshPaths.empty()) {
        for (const std::string& mesh : options.meshPaths) {
            fixtureFiles.push_back(options.contentRoot / mesh);
        }
        for (const std::string& texture : options.texturePaths) {
            fixtureFiles.push_back(options.contentRoot / texture);
        }
    } else if (!options.objectsSpecified) {
        for (const std::string& entry : nxt::sandbox::demoContentPaths()) {
            fixtureFiles.push_back(options.contentRoot / entry);
        }
    }
    const std::uint64_t fixtureHash = nxt::sandbox::hashFiles(fixtureFiles);
    NXT_LOG_INFO(Engine, None, "fixture hash: {:016x} files={}", fixtureHash, fixtureFiles.size());

    // --transition-at은 switchScene()이 실제로 자원을 해제해야 비용을 잴 수 있다.
    // 전환 벤치마크에서만 씬 소유로 요청하고, 그 외 실행은 기존 App 소유를 유지한다.
    const nxt::assets::AssetOwnership sceneOwnership =
        options.transitionSpecified ? nxt::assets::AssetOwnership::Scene : nxt::assets::AssetOwnership::App;

    // 3-A2: --camera-move는 run() 전에 카메라를 월드 축으로 이동시킨다. eye와
    // target을 함께 옮기므로 씬과의 상대 배치는 유지되고, 다음 프레임의 뷰·투영
    // 행렬과 컬링 프러스텀이 새 위치로 계산된다.
    if (options.cameraMoveSpecified) {
        const nxt::renderer::CameraError moveError = engineInstance->camera().move(options.cameraMove);
        if (moveError != nxt::renderer::CameraError::None) {
            NXT_LOG_ERROR(Renderer, None, "camera move rejected: error={}", static_cast<int>(moveError));
            return 1;
        }

        const nxt::renderer::Camera& camera = engineInstance->camera();
        NXT_LOG_INFO(Renderer, None, "camera moved: eye=({}, {}, {}) target=({}, {}, {}) offset=({}, {}, {})",
                     camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x, camera.target.y, camera.target.z,
                     options.cameraMove.x, options.cameraMove.y, options.cameraMove.z);
    }

    // 3-A4: 측정 결과 옆에 어떤 카메라 정책으로 돌았는지 남긴다.
    // 3-B4: 투영 on/off와 FOV·near·far도 같은 줄에 남겨 재현 조건을 고정한다.
    NXT_LOG_INFO(Renderer, None, "camera: motion={} fov={:.1f}deg near={} far={} features={}",
                 nxt::sandbox::cameraMotionName(options.cameraMotion), options.fovYRadians * kRadiansToDegrees,
                 options.nearPlane, options.farPlane, nxt::engine::describeRenderFeatures(options.features));

    if (options.features.cameraControl) {
        NXT_LOG_INFO(Renderer, None,
                     "camera input: WASD move, mouse look, wheel zoom, C capture, Esc release "
                     "(speed={} units/s, sensitivity={} rad/px)",
                     options.cameraSpeed, options.cameraSensitivity);
    }

    if (demoMode) {
        if (!nxt::sandbox::buildDemoWorld(*engineInstance, sceneOwnership)) {
            return 1;
        }
    } else if (!options.meshPaths.empty()) {
        if (!nxt::sandbox::buildMeshWorld(*engineInstance, options.contentRoot, options.meshPaths, options.texturePaths,
                                          sceneOwnership)) {
            return 1;
        }
    }

    // 벤치마크 헤더는 측정 전에 적용된 설정을 그대로 남긴다. 이 줄과 결과 줄만
    // 있으면 나중에 같은 조건을 재현할 수 있다. workers는 자동(0)이 아니라 실제
    // 만들어진 수를 찍는다.
    if (options.benchmark) {
        const std::uint32_t objectCount = options.objectsSpecified ? options.objectCount : 0;
        const std::size_t meshCount = demoMode ? nxt::sandbox::kDemoMeshCount : options.meshPaths.size();
        const std::string transitionAt =
            options.transitionSpecified ? std::to_string(options.transitionAt) : std::string{"none"};
        NXT_LOG_INFO(Engine, None,
                     "benchmark: settings objects={} meshes={} content={} frames={} warmup={} workers={} "
                     "loadWorkers={} transitionAt={} motion={} fov={:.1f} near={} far={} "
                     "features={} present={} build={}",
                     objectCount, meshCount, options.contentRoot.string(), options.benchmarkFrames,
                     options.benchmarkWarmup, engineInstance->workerCount(), options.loadWorkerCount, transitionAt,
                     nxt::sandbox::cameraMotionName(options.cameraMotion), options.fovYRadians * kRadiansToDegrees,
                     options.nearPlane, options.farPlane, nxt::engine::describeRenderFeatures(options.features),
                     nxt::sandbox::presentModeName(options.presentMode), NXT_BUILD_TYPE);
    }

    if (options.objectsSpecified) {
        nxt::sandbox::buildBenchmarkWorld(*engineInstance, options.objectCount);
        NXT_LOG_INFO(Renderer, World, "world built: objects={} culling={} present={} profiler={}",
                     engineInstance->world().objectCount(), options.features.culling ? "on" : "off",
                     nxt::sandbox::presentModeName(options.presentMode), options.features.profiler ? "on" : "off");
    }

    int exitCode = 0;
    const bool captureRequested = options.captureFrame.has_value() || !options.capturePath.empty() ||
                                  !options.captureJsonPath.empty() || options.frameHash;

    const auto finishCapture = [&]() -> std::string {
        if (!captureRequested) {
            return {};
        }
        const auto captured = engineInstance->takeCapturedFrame();
        if (!captured) {
            NXT_LOG_ERROR(Engine, None, "frame capture missing: frame={}", options.captureFrame.value_or(0));
            return {};
        }
        const std::string frameHash = std::format("{:016x}", nxt::sandbox::hashCapturedFrame(*captured));
        NXT_LOG_INFO(Engine, None, "frame capture: hash={} size={}x{}", frameHash, captured->extent.width,
                     captured->extent.height);
        if (!options.capturePath.empty()) {
            (void)nxt::sandbox::writeCapturedFramePpm(*captured, options.capturePath);
        }
        if (!options.captureJsonPath.empty()) {
            (void)nxt::sandbox::writeCaptureInfoJson(options.captureJsonPath, options.features, fixtureHash, *captured);
        }
        return frameHash;
    };

    // 창이 닫힐 때까지 이벤트 · 프레임 · 리사이즈 · fps 로그를 엔진이 처리한다.
    // 벤치마크 모드는 정해진 프레임만 돌고 스스로 종료한다.
    if (options.benchmark) {
        // 3-A4: 측정 프레임마다 카메라 동작을 주입한다. 이동·회전·줌을 매 프레임
        // 적용해야 행렬 갱신 비용이 표본에 들어간다. 전환 주입과는 겹치지 않는다.
        // 주입 자체(카메라 변경 함수 호출)는 프레임 표본 밖에서 일어나므로 여기서
        // 따로 합산해 평균 비용을 남긴다.
        std::uint64_t cameraMotionNs = 0;
        std::uint64_t cameraMotionCalls = 0;
        std::function<void(std::size_t)> onMeasuredFrame;
        if (options.transitionSpecified) {
            // 2-D: 측정 K번째 프레임 뒤에 현재 씬을 내리고 같은 콘텐츠를 다시 요청한다.
            // 전환 자체와 이후 로딩·업로드가 측정 표본에 들어간다.
            onMeasuredFrame = [&](std::size_t measuredFrame) {
                if (measuredFrame != options.transitionAt) {
                    return;
                }

                const std::uint32_t generation = engineInstance->switchScene();
                bool rebuilt = false;
                if (demoMode) {
                    rebuilt = nxt::sandbox::buildDemoWorld(*engineInstance, nxt::assets::AssetOwnership::Scene);
                } else if (!options.meshPaths.empty()) {
                    rebuilt = nxt::sandbox::buildMeshWorld(*engineInstance, options.contentRoot, options.meshPaths,
                                                           options.texturePaths, nxt::assets::AssetOwnership::Scene);
                } else if (options.objectsSpecified) {
                    nxt::sandbox::buildBenchmarkWorld(*engineInstance, options.objectCount);
                    rebuilt = true;
                }

                NXT_LOG_INFO(Engine, None, "benchmark: transition injected measuredFrame={} generation={} rebuilt={}",
                             measuredFrame, generation, rebuilt ? "yes" : "no");
            };
        } else if (options.cameraMotion != nxt::sandbox::CameraMotion::None) {
            onMeasuredFrame = [&](std::size_t measuredFrame) {
                const auto start = std::chrono::steady_clock::now();
                applyCameraMotion(engineInstance->camera(), options.cameraMotion, measuredFrame);
                const auto elapsed = std::chrono::steady_clock::now() - start;
                cameraMotionNs +=
                    static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
                ++cameraMotionCalls;
            };
        }

        const nxt::engine::BenchmarkResult result =
            engineInstance->runBenchmark(options.benchmarkWarmup, options.benchmarkFrames, onMeasuredFrame);
        const std::string frameHash = finishCapture();

        // 3-D2: 창 닫힘·자산 실패·캡처 누락은 성공으로 보고하지 않는다.
        if (nxt::sandbox::benchmarkFailed(result) || (captureRequested && frameHash.empty())) {
            exitCode = 1;
        }
        if (!options.reportPath.empty() &&
            !nxt::sandbox::writeBenchmarkReportJson(
                options.reportPath, options, result, fixtureHash, frameHash, engineInstance->workerCount(),
                demoMode ? nxt::sandbox::kDemoMeshCount : options.meshPaths.size(), engineInstance->camera())) {
            NXT_LOG_ERROR(Engine, None, "benchmark report write failed: {}", options.reportPath.string());
            exitCode = 1;
        }

        if (cameraMotionCalls > 0) {
            const double averageUs =
                static_cast<double>(cameraMotionNs) / static_cast<double>(cameraMotionCalls) / 1000.0;
            NXT_LOG_INFO(Renderer, None, "camera motion cost: calls={} avg={:.3f}us", cameraMotionCalls, averageUs);
        }
    } else {
        engineInstance->run();
        const std::string frameHash = finishCapture();
        if (captureRequested && frameHash.empty()) {
            exitCode = 1;
        }
    }

    return exitCode;
}
