#include "app_runner.hpp"
#include "camera_setup.hpp"
#include "capture.hpp"
#include "engine_factory.hpp"
#include "logging.hpp"
#include "options.hpp"
#include "scene.hpp"
#include "stress.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <vector>

int main(int argc, char* argv[]) {
    nxt::sandbox::Options options;
    if (!nxt::sandbox::parseArguments(argc, argv, options)) {
        return 1;
    }

    nxt::app::printBanner();

    // 터미널과 파일에 동시에 기록한다. 둘 다 같은 레코드를 받는다.
    // 벤치마크 리포트는 INFO로 나간다. 사용자가 더 조용한 레벨을 골라도 리포트가
    // 사라지면 1-D1의 "적용된 설정을 리포트 찍는다" 계약이 깨진다.
    const auto logging = std::make_unique<nxt::app::LoggingSession>(options.logLevel, options.benchmark);

    NXT_LOG_INFO(Engine, None, "Initializing NXT Engine");

    // Sink 안에서는 로그를 남길 수 없다. LogManager가 sink를 부르는 동안 mutex를
    // 잡고 있어서, sink가 다시 로그를 남기면 같은 mutex를 두 번 잠근다. 그래서
    // "파일이 열렸는가"를 여기서 대신 확인한다. 로그 파일이 비었을 때
    // "sink가 안 열렸다"와 "기록할 게 없었다"를 구분할 수 있어야 한다.
    NXT_LOG_INFO(Core, Diagnostics, "file sink open : {} ({})", logging->fileSinkOpen(), logging->fileSinkPath());

    // 셰이더는 GPU 객체를 만들기 전에 읽으므로, 실패하면 자원을 정리하지 않고 끝낸다.
    const std::filesystem::path shaderDir{NXT_SHADER_DIR};
    const auto shaders = nxt::sandbox::loadEngineShaders(shaderDir);
    if (!shaders.has_value()) {
        return 1;
    }

    // 인자 없이 실행하면 3D 데모(정육면체·정사면체·구)를 보여 준다. --mesh가 있으면
    // 그 목록을, --objects가 있으면 Phase 1의 clip 공간 10만 삼각형 회귀 월드를 만든다.
    const bool demoMode = options.meshPaths.empty() && !options.objectsSpecified;
    const nxt::engine::EngineDesc desc = nxt::sandbox::makeEngineDesc(options, *shaders);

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

    if (!nxt::sandbox::applyCameraOptions(*engineInstance, options)) {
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
    } else if (options.sceneKind.has_value() && *options.sceneKind == nxt::sandbox::SceneKind::ShadowFixture) {
        // 4-C2: shadow-fixture는 절차적 메시이므로 content 파일이 없지만,
        // 재현성을 위해 "shadow-fixture" 문자열을 해시 입력으로 사용
        fixtureFiles.push_back("shadow-fixture");
    } else if (!options.objectsSpecified) {
        for (const std::string& entry : nxt::sandbox::demoContentPaths()) {
            fixtureFiles.push_back(options.contentRoot / entry);
        }
    }
    const std::uint64_t fixtureHash = nxt::app::hashFiles(fixtureFiles);
    NXT_LOG_INFO(Engine, None, "fixture hash: {:016x} files={}", fixtureHash, fixtureFiles.size());

    // --transition-at은 switchScene()이 실제로 자원을 해제해야 비용을 잴 수 있다.
    // 전환 벤치마크에서만 씬 소유로 요청하고, 그 외 실행은 기존 App 소유를 유지한다.
    const nxt::assets::AssetOwnership sceneOwnership =
        options.transitionSpecified ? nxt::assets::AssetOwnership::Scene : nxt::assets::AssetOwnership::App;

    if (!nxt::sandbox::applyCameraMove(*engineInstance, options)) {
        return 1;
    }
    nxt::sandbox::logCameraSettings(options);

    if (demoMode) {
        if (options.sceneKind.has_value() && *options.sceneKind == nxt::sandbox::SceneKind::ShadowFixture) {
            if (!nxt::sandbox::buildShadowFixtureWorld(*engineInstance)) {
                return 1;
            }
        } else {
            if (!nxt::sandbox::buildDemoWorld(*engineInstance, sceneOwnership, options.materialCount)) {
                return 1;
            }
        }
    } else if (!options.meshPaths.empty()) {
        if (!nxt::sandbox::buildMeshWorld(*engineInstance, options.contentRoot, options.meshPaths, options.texturePaths,
                                          sceneOwnership)) {
            return 1;
        }
    }

    if (options.objectsSpecified) {
        nxt::sandbox::buildBenchmarkWorld(*engineInstance, options.objectCount);
        NXT_LOG_INFO(Renderer, World, "world built: objects={} culling={} present={} profiler={}",
                     engineInstance->world().objectCount(), options.features.culling ? "on" : "off",
                     nxt::sandbox::presentModeName(options.presentMode), options.features.profiler ? "on" : "off");
    }

    const nxt::sandbox::RunContext context{*engineInstance, options, demoMode, fixtureHash};
    return options.benchmark ? nxt::sandbox::runBenchmarkMode(context) : nxt::sandbox::runInteractiveMode(context);
}
