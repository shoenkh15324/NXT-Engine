#include "app_runner.hpp"
#include "camera_setup.hpp"
#include "capture.hpp"
#include "engine_factory.hpp"
#include "feature_report.hpp"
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
#include <nxt/ui/ui_backend.hpp>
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

    // 인자 없이 실행하면 3D 데모 씬을 보여 준다. --mesh·--objects·--instances·
    // --scene 선택은 모두 resolveSceneKind()가 하나의 씬 종류로 해석한다.
    const nxt::sandbox::SceneKind sceneKind = nxt::sandbox::resolveSceneKind(options);
    std::unique_ptr<nxt::ui::UiBackend> uiBackend;
    if (options.features.ui) {
        uiBackend = nxt::ui::createDefaultUiBackend();
        if (!uiBackend) {
            NXT_LOG_ERROR(Engine, None, "UI requested but UI backend is unavailable in this build");
            return 1;
        }
    }
    const nxt::engine::EngineDesc desc = nxt::sandbox::makeEngineDesc(options, *shaders, uiBackend.get());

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

        if (ok) {
            auto engineInstance = nxt::engine::Engine::create(desc);
            if (!engineInstance) {
                return 1;
            }
            ok = nxt::sandbox::runFrameLifetimeStress(*engineInstance, options);
        }

        NXT_LOG_INFO(Engine, None, "stress: result status={}", ok ? "pass" : "fail");
        return ok ? 0 : 1;
    }

    auto engineInstance = nxt::engine::Engine::create(desc);
    if (!engineInstance) {
        return 1;
    }

    if (!options.featureReportPath.empty()) {
        if (!nxt::sandbox::writeFeatureReportJson(options.featureReportPath, engineInstance->deviceFeatures())) {
            NXT_LOG_ERROR(Engine, None, "feature report write failed: {}", options.featureReportPath.string());
            return 1;
        }
        return 0;
    }

    if (!nxt::sandbox::applyCameraOptions(*engineInstance, options)) {
        return 1;
    }

    // 3-D0-2: 캡처 예약은 제시 프레임 번호로 한다.
    if (options.captureFrame.has_value()) {
        engineInstance->requestCaptureAt(*options.captureFrame);
    }

    std::vector<std::filesystem::path> fixtureFiles;
    switch (sceneKind) {
        case nxt::sandbox::SceneKind::Mesh:
            for (const std::string& mesh : options.meshPaths) {
                fixtureFiles.push_back(options.contentRoot / mesh);
            }
            for (const std::string& texture : options.texturePaths) {
                fixtureFiles.push_back(options.contentRoot / texture);
            }
            break;
        case nxt::sandbox::SceneKind::Demo:
            for (const std::string& entry : nxt::sandbox::demoContentPaths()) {
                fixtureFiles.push_back(options.contentRoot / entry);
            }
            break;
        case nxt::sandbox::SceneKind::ShadowFixture:
            // 4-C2: shadow-fixture는 절차적 메시이므로 content 파일이 없지만,
            // 재현성을 위해 "shadow-fixture" 문자열을 해시 입력으로 사용한다.
            fixtureFiles.emplace_back("shadow-fixture");
            break;
        case nxt::sandbox::SceneKind::Instances:
            // 4-D2: 절차적 큐브를 배치하는 월드임을 해시 입력으로 구분한다.
            fixtureFiles.emplace_back("instances");
            break;
        case nxt::sandbox::SceneKind::Objects:
            break;
    }
    if (!options.dataPath.empty()) {
        // 6-C1: 같은 데이터셋 파일일 때 fixtureHash가 같도록 경로의 바이트도 섞는다.
        fixtureFiles.push_back(options.dataPath);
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

    if (!nxt::sandbox::buildSceneWorld(*engineInstance, options, sceneKind, sceneOwnership)) {
        return 1;
    }

    nxt::assets::dataset::DatasetId datasetId;
    if (options.features.data) {
        datasetId = engineInstance->requestDataset(options.dataPath.string());
        if (!datasetId.valid()) {
            NXT_LOG_ERROR(Engine, None, "dataset request rejected: path={}", options.dataPath.string());
            return 1;
        }
        NXT_LOG_INFO(Engine, None, "dataset request: id={} path={}", datasetId.value, options.dataPath.string());
    }

    const nxt::sandbox::RunContext context{*engineInstance, options, sceneKind, fixtureHash, datasetId};
    return options.benchmark ? nxt::sandbox::runBenchmarkMode(context) : nxt::sandbox::runInteractiveMode(context);
}
