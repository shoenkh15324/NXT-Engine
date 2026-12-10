#include "logging.hpp"
#include "options.hpp"
#include "scene.hpp"
#include "shader_loader.hpp"
#include "stress.hpp"

#include <filesystem>
#include <functional>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/renderer/camera.hpp>
#include <string>
#include <vector>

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
    if (vertexShader.empty() || fragmentShader.empty()) {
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
    const nxt::engine::EngineDesc desc{
        .appName = "NXT Sandbox",
        .window = {.title = "NXT Sandbox"},
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .culling = options.culling,
        .workerCount = options.workerCount,
        .contentRoot = options.contentRoot,
        .loadWorkerCount = options.loadWorkerCount,
        .presentMode = options.presentMode,
        .profiler = options.profiler,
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
                     "loadWorkers={} transitionAt={} culling={} profiler={} present={} build={}",
                     objectCount, meshCount, options.contentRoot.string(), options.benchmarkFrames,
                     options.benchmarkWarmup, engineInstance->workerCount(), options.loadWorkerCount, transitionAt,
                     options.culling ? "on" : "off", options.profiler ? "on" : "off",
                     nxt::sandbox::presentModeName(options.presentMode), NXT_BUILD_TYPE);
    }

    if (options.objectsSpecified) {
        nxt::sandbox::buildBenchmarkWorld(*engineInstance, options.objectCount);
        NXT_LOG_INFO(Renderer, World, "world built: objects={} culling={} present={} profiler={}",
                     engineInstance->world().objectCount(), options.culling ? "on" : "off",
                     nxt::sandbox::presentModeName(options.presentMode), options.profiler ? "on" : "off");
    }

    // 창이 닫힐 때까지 이벤트 · 프레임 · 리사이즈 · fps 로그를 엔진이 처리한다.
    // 벤치마크 모드는 정해진 프레임만 돌고 스스로 종료한다.
    if (options.benchmark) {
        // 2-D: 측정 K번째 프레임 뒤에 현재 씬을 내리고 같은 콘텐츠를 다시 요청한다.
        // 전환 자체와 이후 로딩·업로드가 측정 표본에 들어간다.
        std::function<void(std::size_t)> injectTransition;
        if (options.transitionSpecified) {
            injectTransition = [&](std::size_t measuredFrame) {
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
        }

        engineInstance->runBenchmark(options.benchmarkWarmup, options.benchmarkFrames, injectTransition);
    } else {
        engineInstance->run();
    }

    return 0;
}
