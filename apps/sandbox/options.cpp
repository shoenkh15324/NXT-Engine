#include "options.hpp"

#include "cli/argument_parser.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <nxt/assets/dataset/data_parameter.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/passes/volumetric/volumetric_ray_march_pass.hpp>
#include <nxt/renderer/texture/volume_texture.hpp>
#include <string_view>
#include <vector>

namespace nxt::sandbox {

namespace cli = ::nxt::app::cli;

namespace {

[[nodiscard]]
std::string_view trimText(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) {
        text.remove_prefix(1u);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t'))) {
        text.remove_suffix(1u);
    }
    return text;
}

/// @brief CLI 텍스트 하나를 중립 파라미터 경로로 검증·저장한다 (6-C5).
[[nodiscard]]
bool setDataParameterFromText(Options& options, std::string_view key, std::string_view text) {
    const assets::dataset::DataParameterDescriptor* descriptor =
        assets::dataset::findDataParameterDescriptorByKey(key);
    if (descriptor == nullptr) {
        std::fprintf(stderr, "unknown data parameter: %.*s\n", static_cast<int>(key.size()), key.data());
        return false;
    }
    assets::dataset::DataParameterValue value{};
    assets::dataset::DataParameterError error =
        assets::dataset::parseDataParameterValue(*descriptor, text, value);
    if (!error.ok()) {
        std::fprintf(stderr, "invalid data parameter %.*s: %.*s (%s)\n", static_cast<int>(descriptor->key.size()),
                     descriptor->key.data(), static_cast<int>(text.size()), text.data(),
                     assets::dataset::toString(error.code).data());
        return false;
    }
    error = options.dataParameters.set(descriptor->id, value);
    if (!error.ok()) {
        std::fprintf(stderr, "rejected data parameter %.*s: %s\n", static_cast<int>(descriptor->key.size()),
                     descriptor->key.data(), assets::dataset::toString(error.code).data());
        return false;
    }
    switch (descriptor->id) {
        case assets::dataset::DataParameterId::VolumeSize:
            options.volumeSizeSpecified = true;
            break;
        case assets::dataset::DataParameterId::RayMarchSteps:
            options.rayMarchStepsSpecified = true;
            break;
        case assets::dataset::DataParameterId::TransferFunctionPreset:
            options.transferSpecified = true;
            break;
        default:
            break;
    }
    return true;
}

/// @brief 중립 파라미터 상태를 기존 RenderFeatures 표시 필드와 동기화한다 (6-C5).
[[nodiscard]]
bool syncDataParameterFeatures(Options& options) {
    assets::dataset::DataParameterValue value{};
    if (options.dataParameters.get(assets::dataset::DataParameterId::VolumeSize, value).ok()) {
        const auto* size = std::get_if<std::int64_t>(&value);
        if ((size != nullptr) && (*size >= 0) &&
            (*size <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))) {
            options.features.volumeSize = static_cast<std::uint32_t>(*size);
        }
    }
    if (options.dataParameters.get(assets::dataset::DataParameterId::RayMarchSteps, value).ok()) {
        const auto* steps = std::get_if<std::int64_t>(&value);
        if ((steps != nullptr) && (*steps >= 0) &&
            (*steps <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))) {
            options.features.rayMarchSteps = static_cast<std::uint32_t>(*steps);
        }
    }
    if (options.dataParameters.get(assets::dataset::DataParameterId::TransferFunctionPreset, value).ok()) {
        const auto* name = std::get_if<std::string>(&value);
        if (name != nullptr) {
            const std::optional<renderer::TransferFunctionPreset> preset =
                renderer::transferFunctionPresetFromName(*name);
            if (preset.has_value()) {
                options.features.transferPreset = *preset;
            }
        }
    }
    return true;
}

/// @brief 파싱이 끝난 뒤 옵션 조합이 서로 맞는지 검증한다.
bool validateOptions(const Options& options) {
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

    // 4-B4: --materials는 기본 데모 월드의 재질 수만 바꾼다.
    if (options.materialCount != 0 && (options.stress || (resolveSceneKind(options) != SceneKind::Demo))) {
        std::fprintf(stderr, "--materials requires the default demo scene\n");
        return false;
    }

    // 서로 다른 월드를 동시에 고르면 어느 쪽을 만들지 모호하다.
    const std::size_t worldSelections = (!options.meshPaths.empty() ? 1u : 0u) + (options.objectsSpecified ? 1u : 0u) +
                                        (options.instancesSpecified ? 1u : 0u);
    if (worldSelections > 1u) {
        std::fprintf(stderr, "--mesh, --objects, and --instances are mutually exclusive\n");
        return false;
    }

    // 6-C1: --data on은 데이터셋 파일 경로가 있어야 의미가 있고, 경로는 켤 때만 쓴다.
    if (options.features.data && options.dataPath.empty()) {
        std::fprintf(stderr, "--data on requires --data-path\n");
        return false;
    }
    if (!options.features.data && !options.dataPath.empty()) {
        std::fprintf(stderr, "--data-path requires --data on\n");
        return false;
    }
    if (!options.features.ui && !options.uiFontPath.empty()) {
        std::fprintf(stderr, "--ui-font requires --ui on\n");
        return false;
    }

    // 모드를 섞으면 어떤 월드를 먼저 만들지 모호해진다. 스트레스는 자기가 씬을
    // 만들고 전환하므로 다른 월드 옵션과 함께 쓸 수 없다.
    if (options.stress &&
        (!options.meshPaths.empty() || options.objectsSpecified || options.instancesSpecified || options.benchmark ||
         options.transitionSpecified || options.cameraMoveSpecified || !options.features.cameraEnabled ||
         options.cameraMotionSpecified || options.fovSpecified || options.nearSpecified || options.farSpecified ||
         options.transformSpecified || options.sceneKind.has_value() || options.cameraEyeSpecified ||
         options.cameraTargetSpecified || options.cameraUpSpecified)) {
        std::fprintf(stderr, "--stress cannot be combined with --mesh, --texture, --objects, --instances, --benchmark, "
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
        const bool meshSelected = !options.meshPaths.empty();
        const bool objectsSelected = options.objectsSpecified;
        const bool instancesSelected = options.instancesSpecified;
        bool mismatch = false;
        switch (*options.sceneKind) {
            case SceneKind::Demo:
                mismatch = meshSelected || objectsSelected || instancesSelected;
                break;
            case SceneKind::Mesh:
                mismatch = !meshSelected || objectsSelected || instancesSelected;
                break;
            case SceneKind::Objects:
                mismatch = !objectsSelected || meshSelected || instancesSelected;
                break;
            case SceneKind::ShadowFixture:
                mismatch = meshSelected || objectsSelected || instancesSelected;
                break;
            case SceneKind::Instances:
                mismatch = meshSelected || objectsSelected;
                break;
        }
        if (mismatch) {
            std::fprintf(stderr, "--scene does not match --objects/--mesh/--instances selection\n");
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

    // 5-A0: --feature-report는 장치 기능 JSON을 쓰고 종료한다. 다른 실행
    // 모드·장면·캡처 옵션과 섞으면 일부 설정이 조용히 무시되므로 거부한다.
    if (!options.featureReportPath.empty() &&
        (options.benchmark || options.stress || !options.meshPaths.empty() || options.objectsSpecified ||
         options.instancesSpecified || options.sceneKind.has_value() || options.materialCount != 0 ||
         options.captureFrame.has_value() || !options.capturePath.empty() || !options.captureJsonPath.empty() ||
         options.frameHash || options.transitionSpecified || options.cameraMotionSpecified ||
         options.cameraMoveSpecified || options.cameraEyeSpecified || options.cameraTargetSpecified ||
         options.cameraUpSpecified || options.transformSpecified || options.features.data ||
         !options.dataPath.empty())) {
        std::fprintf(stderr,
                     "--feature-report cannot be combined with benchmark, stress, scene, capture, or data options\n");
        return false;
    }

    // 4-C1: 그림자 패스는 World 공간 캐스터가 필요하다. clip 공간 회귀 월드는 대상이 아니다.
    // 기본값으로 켜진 그림자는 clip 월드에서 자동으로 끄고, 명시적 on만 거부한다.
    if (options.features.shadow && options.objectsSpecified) {
        std::fprintf(stderr, "--shadow requires --mesh or the default demo scene\n");
        return false;
    }

    // 6-B2: 스텝 수는 레이 마칭 패스가 켜져 있을 때만 화면에 반영된다.
    // 꺼진 채로 값을 주면 조용히 무시되므로 재현성 문제를 막기 위해 거부한다.
    if (!options.features.volumetric && options.rayMarchStepsSpecified) {
        std::fprintf(stderr, "--ray-march-steps requires --volumetric on\n");
        return false;
    }

    // 6-B3: 전송 함수 프리셋도 레이 마칭 패스가 켜져 있을 때만 화면에 반영된다.
    if (!options.features.volumetric && options.transferSpecified) {
        std::fprintf(stderr, "--tf requires --volumetric on\n");
        return false;
    }

    // 6-B4: 볼륨 해상도도 레이 마칭 패스가 켜져 있을 때만 화면 품질에 반영된다.
    if (!options.features.volumetric && options.volumeSizeSpecified) {
        std::fprintf(stderr, "--volume-size requires --volumetric on\n");
        return false;
    }
    if (!options.features.volumetric && options.tfUploadBytesSpecified) {
        std::fprintf(stderr, "--tf-upload-bytes requires --volumetric on\n");
        return false;
    }

    return true;
}

} // namespace

bool parseArguments(int argc, char* argv[], Options& options) {
    // 3-D0-1: 옵션 표가 파싱 규칙의 단일 출처이다. 각 행이 값의 개수와 변환을
    // 들고 있고, 본문은 표를 순서대로 적용하기만 한다. 조합 검사는 표 뒤에 둔다.
    const auto featureOnOff = [](const char* name, bool engine::RenderFeatures::* field) {
        return [name, field](Options& options, const std::vector<std::string_view>& values) {
            return cli::parseOnOff(values[0], name, options.features.*field);
        };
    };

    const auto countOpt = [](const char* name, std::uint32_t Options::* field, bool Options::* specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            std::uint32_t parsed = 0;
            if (!cli::parsePositiveCount(values[0], name, parsed)) {
                return false;
            }
            options.*field = parsed;
            if (specified != nullptr) {
                options.*specified = true;
            }
            return true;
        };
    };

    const auto nonNegOpt = [](const char* name, std::uint32_t Options::* field, bool Options::* specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            std::uint32_t parsed = 0;
            if (!cli::parseNonNegativeCount(values[0], name, parsed)) {
                return false;
            }
            options.*field = parsed;
            if (specified != nullptr) {
                options.*specified = true;
            }
            return true;
        };
    };

    const auto floatOpt = [](const char* name, float Options::* field, bool Options::* specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            float parsed = 0.0f;
            if (!cli::parsePositiveFloat(values[0], name, parsed)) {
                return false;
            }
            options.*field = parsed;
            if (specified != nullptr) {
                options.*specified = true;
            }
            return true;
        };
    };

    const auto vec3Opt = [](const char* name, math::Vec3 Options::* field, bool Options::* specified) {
        return [name, field, specified](Options& options, const std::vector<std::string_view>& values) {
            math::Vec3 value;
            if (!cli::parseFloat(values[0], name, value.x) || !cli::parseFloat(values[1], name, value.y) ||
                !cli::parseFloat(values[2], name, value.z)) {
                return false;
            }
            options.*field = value;
            options.*specified = true;
            return true;
        };
    };

    const auto flagOpt = [](bool Options::* field) {
        return [field](Options& options, const std::vector<std::string_view>&) {
            options.*field = true;
            return true;
        };
    };

    const std::vector<cli::ArgumentSpec<Options>> kSpecs{
        {"--objects", 1, countOpt("--objects", &Options::objectCount, &Options::objectsSpecified)},
        {"--instances", 1, countOpt("--instances", &Options::instanceCount, &Options::instancesSpecified)},
        {"--materials", 1, countOpt("--materials", &Options::materialCount, nullptr)},
        {"--workers", 1, countOpt("--workers", &Options::workerCount, nullptr)},
        {"--load-workers", 1, countOpt("--load-workers", &Options::loadWorkerCount, nullptr)},
        {"--upload-bytes", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint64_t parsed = 0;
             if (!cli::parseUnsigned64(values[0], "--upload-bytes", parsed)) {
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
             } else if (text == "shadow-fixture") {
                 options.sceneKind = SceneKind::ShadowFixture;
             } else if (text == "instances") {
                 options.sceneKind = SceneKind::Instances;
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
        {"--lighting", 1, featureOnOff("--lighting", &engine::RenderFeatures::lighting)},
        {"--shadow", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (!cli::parseOnOff(values[0], "--shadow", options.features.shadow)) {
                 return false;
             }
             options.shadowSpecified = true;
             return true;
         }},
        {"--shadow-size", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--shadow-size", parsed)) {
                 return false;
             }
             if ((parsed != 1024u) && (parsed != 2048u) && (parsed != 4096u)) {
                 std::fprintf(stderr, "invalid --shadow-size: %u (expected 1024, 2048, or 4096)\n", parsed);
                 return false;
             }
             options.features.shadowSize = parsed;
             return true;
         }},
        {"--shadow-pcf", 1, featureOnOff("--shadow-pcf", &engine::RenderFeatures::shadowPcf)},
        {"--instancing", 1, featureOnOff("--instancing", &engine::RenderFeatures::instancing)},
        {"--multidraw", 1, featureOnOff("--multidraw", &engine::RenderFeatures::multiDraw)},
        {"--bindless", 1, featureOnOff("--bindless", &engine::RenderFeatures::bindless)},
        {"--indirect", 1, featureOnOff("--indirect", &engine::RenderFeatures::indirect)},
        {"--gpu-cull", 1, featureOnOff("--gpu-cull", &engine::RenderFeatures::gpuCull)},
        {"--multi-indirect", 1, featureOnOff("--multi-indirect", &engine::RenderFeatures::multiIndirect)},
        {"--indirect-verify", 1, featureOnOff("--indirect-verify", &engine::RenderFeatures::indirectVerify)},
        {"--compute", 1, featureOnOff("--compute", &engine::RenderFeatures::compute)},
        {"--particles", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--particles", parsed)) {
                 return false;
             }
             options.features.particleCount = parsed;
             return true;
         }},
        {"--volumetric", 1, featureOnOff("--volumetric", &engine::RenderFeatures::volumetric)},
        {"--ray-march-steps", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--ray-march-steps", parsed)) {
                 return false;
             }
             return setDataParameterFromText(options, "nxt.volume.rayMarchSteps", values[0]);
         }},
        {"--volume-size", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--volume-size", parsed)) {
                 return false;
             }
             return setDataParameterFromText(options, "nxt.volume.resolution", values[0]);
         }},
        {"--data", 1, featureOnOff("--data", &engine::RenderFeatures::data)},
        {"--ui", 1, featureOnOff("--ui", &engine::RenderFeatures::ui)},
        {"--ui-font", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--ui-font requires a non-empty path\n");
                 return false;
             }
             options.uiFontPath.assign(values[0]);
             return true;
         }},
        {"--data-path", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--data-path requires a non-empty path\n");
                 return false;
             }
             options.dataPath = values[0];
             return true;
         }},
        {"--data-param", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
             const std::size_t equals = text.find('=');
             if ((equals == std::string_view::npos) || (equals == 0u)) {
                 std::fprintf(stderr, "--data-param expects KEY=VALUE\n");
                 return false;
             }
             const std::string_view key = trimText(text.substr(0u, equals));
             const std::string_view value = trimText(text.substr(equals + 1u));
             if (key.empty() || value.empty()) {
                 std::fprintf(stderr, "--data-param expects KEY=VALUE\n");
                 return false;
             }
             return setDataParameterFromText(options, key, value);
         }},
        {"--tf", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
             if (!setDataParameterFromText(options, "nxt.tf.preset", text)) {
                 std::fprintf(stderr,
                              "invalid --tf: %.*s (expected texel, blue-red, blackbody, grayscale, bone, "
                              "soft-tissue, or air)\n",
                              static_cast<int>(text.size()), text.data());
                 return false;
             }
             return true;
         }},
        {"--tf-upload-bytes", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint64_t parsed = 0;
             if (!cli::parseUnsigned64(values[0], "--tf-upload-bytes", parsed)) {
                 return false;
             }
             if (parsed < renderer::kVolumeTransferTexelBytes) {
                 std::fprintf(stderr, "--tf-upload-bytes must be at least %u\n",
                              renderer::kVolumeTransferTexelBytes);
                 return false;
             }
             options.tfUploadBytesPerFrame = parsed;
             options.tfUploadBytesSpecified = true;
             return true;
         }},
        {"--async-compute", 1, featureOnOff("--async-compute", &engine::RenderFeatures::asyncCompute)},
        {"--transfer-queue", 1, featureOnOff("--transfer-queue", &engine::RenderFeatures::transferQueue)},
        {"--postprocess", 1, featureOnOff("--postprocess", &engine::RenderFeatures::postprocess)},
        {"--exposure", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             float parsed = 0.0f;
             if (!cli::parsePositiveFloat(values[0], "--exposure", parsed)) {
                 return false;
             }
             options.features.exposure = parsed;
             return true;
         }},
        {"--ibl", 1, featureOnOff("--ibl", &engine::RenderFeatures::ibl)},
        {"--ibl-irradiance-size", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--ibl-irradiance-size", parsed)) {
                 return false;
             }
             options.features.iblIrradianceSize = parsed;
             return true;
         }},
        {"--ibl-prefilter-size", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--ibl-prefilter-size", parsed)) {
                 return false;
             }
             options.features.iblPrefilterSize = parsed;
             return true;
         }},
        {"--ibl-prefilter-mips", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--ibl-prefilter-mips", parsed)) {
                 return false;
             }
             options.features.iblPrefilterMipLevels = parsed;
             return true;
         }},
        {"--ibl-brdf-size", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             std::uint32_t parsed = 0;
             if (!cli::parsePositiveCount(values[0], "--ibl-brdf-size", parsed)) {
                 return false;
             }
             options.features.iblBrdfLutSize = parsed;
             return true;
         }},
        {"--skybox", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             const std::string_view text = values[0];
             if ((text == "procedural") || (text == "on")) {
                 options.features.skybox = renderer::SkyboxMode::Procedural;
             } else if (text == "cubemap") {
                 options.features.skybox = renderer::SkyboxMode::Cubemap;
             } else if (text == "off") {
                 options.features.skybox = renderer::SkyboxMode::Off;
             } else {
                 std::fprintf(stderr, "invalid --skybox: %.*s (expected procedural, cubemap, or off)\n",
                              static_cast<int>(text.size()), text.data());
                 return false;
             }
             return true;
         }},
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
             if (!cli::parsePositiveFloat(values[0], "--grid-scale", parsed)) {
                 return false;
             }
             options.features.gridScale = parsed;
             return true;
         }},
        {"--transform", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (!cli::parseOnOff(values[0], "--transform", options.features.transformEnabled)) {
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
             if (!cli::parsePositiveFloat(values[0], "--fov", degrees)) {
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
             if (!cli::parseNonNegativeCount(values[0], "--capture-frame", parsed)) {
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
        {"--feature-report", 1,
         [](Options& options, const std::vector<std::string_view>& values) {
             if (values[0].empty()) {
                 std::fprintf(stderr, "--feature-report requires a non-empty path\n");
                 return false;
             }
             options.featureReportPath = values[0];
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

    if (!cli::parseArgumentsWithSpecs(argc, argv, options, kSpecs)) {
        return false;
    }
    if (!syncDataParameterFeatures(options)) {
        return false;
    }

    // 기본 그림자는 World 공간 월드에만 의미가 있다. clip 공간 회귀 월드에서는
    // 명시하지 않은 경우 자동으로 끄고, 명시한 on은 validateOptions가 거부한다.
    if (options.objectsSpecified && !options.shadowSpecified) {
        options.features.shadow = false;
    }

    return validateOptions(options);
}

SceneKind resolveSceneKind(const Options& options) noexcept {
    if (options.sceneKind.has_value()) {
        return *options.sceneKind;
    }
    if (!options.meshPaths.empty()) {
        return SceneKind::Mesh;
    }
    if (options.objectsSpecified) {
        return SceneKind::Objects;
    }
    if (options.instancesSpecified) {
        return SceneKind::Instances;
    }
    return SceneKind::Demo;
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

const char* sceneKindName(SceneKind kind) noexcept {
    switch (kind) {
        case SceneKind::Demo:
            return "demo";
        case SceneKind::Mesh:
            return "mesh";
        case SceneKind::Objects:
            return "objects";
        case SceneKind::ShadowFixture:
            return "shadow-fixture";
        case SceneKind::Instances:
            return "instances";
    }
    return "unknown";
}

} // namespace nxt::sandbox
