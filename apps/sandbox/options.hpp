#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nxt/assets/dataset/data_parameter.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/camera/camera_controller.hpp>
#include <nxt/renderer/camera/projection.hpp>
#include <optional>
#include <string>
#include <vector>

namespace nxt::sandbox {

/// @brief --objects를 주지 않았을 때의 기본 오브젝트 수이다.
inline constexpr std::uint32_t kDefaultObjectCount = 100'000;

/// @brief 벤치마크 측정 프레임마다 적용할 카메라 동작이다 (3-A4).
enum class CameraMotion : std::uint8_t {
    None,   ///< 카메라를 그대로 둔다.
    Move,   ///< Camera::move()를 매 프레임 적용한다.
    Rotate, ///< Camera::rotate()를 매 프레임 적용한다.
    Zoom,   ///< Camera::zoom()을 매 프레임 적용한다.
};

/// @brief --scene으로 고른 월드 종류이다.
enum class SceneKind : std::uint8_t {
    Demo,          ///< 기본 데모 씬이다.
    Mesh,          ///< --mesh 월드이다.
    Objects,       ///< --objects 클립 공간 월드이다.
    ShadowFixture, ///< 4-C2: 그림자 바이어스 검증용 절차적 씬 (바닥·상자·얇은 판·비스듬한 광원)
    Instances,     ///< 4-D2: World 공간 같은 메시 대량 배치(인스턴스 업로드) 월드이다.
};

/// @brief 샌드박스 명령행 옵션이다.
struct Options {
    /// @brief 만들 오브젝트 수이다. --objects를 줬을 때만 Phase 1 모드로 쓴다.
    std::uint32_t objectCount = kDefaultObjectCount;

    /// @brief --scene instances 월드에 배치할 인스턴스 수이다.
    std::uint32_t instanceCount = kDefaultObjectCount;

    /// @brief --instances를 명시했는지 여부이다.
    bool instancesSpecified = false;

    /// @brief --materials로 바꾼 기본 데모 재질 수이다 (4-B4). 0이면 기존 4개 오브젝트 기본 데모다.
    std::uint32_t materialCount = 0;

    /// @brief 샌드박스 기본 측정 스위치이다 (3-D0-1).
    ///        기본 실행이 최신 렌더 기능(멀티패스·그림자·인스턴싱)을 쓰도록 켠다.
    engine::RenderFeatures features{
        .multipass = true,
        .shadow = true,
        .instancing = true,
    };

    /// @brief --capture-frame으로 준 캡처 제시 프레임 번호이다
    std::optional<std::size_t> captureFrame{};

    /// @brief --capture로 준 PPM 출력 경로이다.
    std::filesystem::path capturePath{};

    /// @brief --capture-json으로 준 캡처 정보 JSON 경로이다.
    std::filesystem::path captureJsonPath{};

    /// @brief --report-json으로 준 벤치마크 전체 리포트 경로이다.
    std::filesystem::path reportPath{};

    /// @brief --feature-report로 준 장치 기능 판정 JSON 경로이다.
    std::filesystem::path featureReportPath{};

    /// @brief --frame-hash로 준 해시만 출력할지 여부이다.
    bool frameHash = false;

    /// @brief --objects를 명시했는지 여부이다. false면 3D 데모 씬을 만든다.
    bool objectsSpecified = false;

    /// @brief --transform을 명시했는지 여부이다.
    bool transformSpecified = false;

    /// @brief --shadow를 명시했는지 여부이다. clip 공간 월드의 기본 그림자 비활성과 구분한다.
    bool shadowSpecified = false;

    /// @brief --ray-march-steps를 명시했는지 여부이다 (6-B2). --volumetric off 조합 검사에 쓴다.
    bool rayMarchStepsSpecified = false;

    /// @brief --tf를 명시했는지 여부이다 (6-B3). --volumetric off 조합 검사에 쓴다.
    bool transferSpecified = false;

    /// @brief --volume-size를 명시했는지 여부이다 (6-B4). --volumetric off 조합 검사에 쓴다.
    bool volumeSizeSpecified = false;

    /// @brief --tf-upload-bytes로 준 프레임당 TF LUT 업로드 예산이다 (6-C3). 0이면 기본값이다.
    std::uint64_t tfUploadBytesPerFrame = 0;

    /// @brief --tf-upload-bytes를 명시했는지 여부이다 (6-C3). --volumetric off 조합 검사에 쓴다.
    bool tfUploadBytesSpecified = false;

    /// @brief --camera-move로 준 월드 축 이동량이다.
    math::Vec3 cameraMove{};

    /// @brief --camera-move를 명시했는지 여부이다.
    bool cameraMoveSpecified = false;

    /// @brief --camera-eye로 준 절대 카메라 위치이다 (3-D1).
    math::Vec3 cameraEye = renderer::kDefaultCameraParameters.eye;

    /// @brief --camera-eye를 명시했는지 여부이다.
    bool cameraEyeSpecified = false;

    /// @brief --camera-target으로 준 절대 카메라 시선점이다 (3-D1).
    math::Vec3 cameraTarget = renderer::kDefaultCameraParameters.target;

    /// @brief --camera-target을 명시했는지 여부이다.
    bool cameraTargetSpecified = false;

    /// @brief --camera-up으로 준 절대 카메라 위쪽 벡터이다 (3-D1).
    math::Vec3 cameraUp = renderer::kDefaultCameraParameters.up;

    /// @brief --camera-up을 명시했는지 여부이다.
    bool cameraUpSpecified = false;

    /// @brief --scene으로 준 월드 종류이다 (3-D1). 비어 있으면 선택에서 유추한다.
    std::optional<SceneKind> sceneKind{};

    /// @brief --upload-bytes로 준 프레임당 업로드 예산이다 (3-D1). 0이면 기본값(16MiB)이다.
    std::uint64_t uploadBytesPerFrame = 0;

    /// @brief --camera-motion으로 준 측정 프레임별 카메라 동작이다 (3-A4).
    CameraMotion cameraMotion = CameraMotion::None;

    /// @brief --camera-motion을 명시했는지 여부이다.
    bool cameraMotionSpecified = false;

    /// @brief --camera-speed로 준 WASD 이동 속도이다 (3-A5). 월드 단위/초.
    float cameraSpeed = renderer::CameraController::kDefaultMoveSpeed;

    /// @brief --camera-speed를 명시했는지 여부이다.
    bool cameraSpeedSpecified = false;

    /// @brief --camera-sensitivity로 준 마우스 회전 감도이다 (3-A5). 라디안/논리 픽셀.
    float cameraSensitivity = renderer::CameraController::kDefaultLookSensitivity;

    /// @brief --camera-sensitivity를 명시했는지 여부이다.
    bool cameraSensitivitySpecified = false;

    /// @brief --fov로 준 세로 시야각이다 (3-B4). 라디안.
    float fovYRadians = renderer::kDefaultProjectionParameters.fovYRadians;

    /// @brief --fov를 명시했는지 여부이다.
    bool fovSpecified = false;

    /// @brief --near로 준 가까운 평면 거리이다 (3-B4).
    float nearPlane = renderer::kDefaultProjectionParameters.nearPlane;

    /// @brief --near를 명시했는지 여부이다.
    bool nearSpecified = false;

    /// @brief --far로 준 먼 평면 거리이다 (3-B4).
    float farPlane = renderer::kDefaultProjectionParameters.farPlane;

    /// @brief --far를 명시했는지 여부이다.
    bool farSpecified = false;

    /// @brief 컬링 잡을 실행할 worker 수이다. 0이면 하드웨어 코어 수를 쓴다.
    std::uint32_t workerCount = 0;

    /// @brief 로딩 전용 worker 수이다. --load-workers로 1/N 비교를 한다 (2-D).
    std::uint32_t loadWorkerCount = 1;

    /**
     * @brief 로그 최소 레벨이다.
     *
     * 비어 있으면 LogManager::defaultLevel()을 쓴다. Release/RelWithDebInfo의 기본값은
     * Error라 기준선 측정에 필요한 frame 요약이 사라진다. 그때 --log-level info로 올린다.
     */
    std::optional<core::log::LogLevel> logLevel;

    /// @brief 화면 제시 방식이다. 기준선 측정에서 vsync를 끄려면 immediate를 쓴다.
    graphics::rhi::PresentMode presentMode = graphics::rhi::PresentMode::Fifo;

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

    /// @brief 벤치마크 측정 구간에서 씬 전환을 주입할 0부터 세는 프레임 번호이다 (2-D).
    std::uint32_t transitionAt = 0;

    /// @brief --transition-at을 명시했는지 여부이다. --benchmark 없이 오면 오류로 처리한다.
    bool transitionSpecified = false;

    /// @brief glTF 경로의 기준 디렉터리이다.
    std::filesystem::path contentRoot{"content"};

    /// @brief --content를 명시했는지 여부이다. 기본 데모는 fixture 디렉터리를 쓴다.
    bool contentSpecified = false;

    /// @brief --data-path로 준 데이터셋 파일 경로이다 (6-C1).
    std::filesystem::path dataPath{};

    /// @brief --ui-font로 준 UI 한글 폰트 경로이다. 비어 있으면 기본 폰트를 쓴다 (7-A0).
    std::string uiFontPath{};

    /// @brief CLI가 검증·적용할 중립 데이터·시각화 파라미터 상태이다 (6-C5).
    assets::dataset::DataParameterState dataParameters{};

    /// @brief 전환·종료 스트레스 모드로 실행할지 여부이다 (2-C5).
    bool stress = false;

    /// @brief 스트레스에서 반복할 씬 전환 수이다.
    std::uint32_t stressTransitions = 100;

    /// @brief --transitions를 명시했는지 여부이다. --stress 없이 오면 오류로 처리한다.
    bool transitionsSpecified = false;

    /// @brief 업로드해 그릴 glTF 경로들이다. 비어 있으면 기본 데모 씬을 그린다.
    std::vector<std::string> meshPaths;

    /**
     * @brief --texture로 준 glTF 경로들이다.
     *
     * meshPaths와 같은 인덱스끼리 짝을 이룬다. 개수가 적으면 남는 메시는
     * baseColorFactor 단색으로 그린다.
     */
    std::vector<std::string> texturePaths;
};

/**
 * @brief 실제로 만들 월드 종류를 반환한다.
 *
 * --scene을 명시했으면 그 값을 쓰고, 아니면 --mesh·--objects·--instances 선택에서
 * 유추한다. 명시 값은 파싱 단계에서 실제 선택과 일치하는지 검증한다.
 */
[[nodiscard]]
SceneKind resolveSceneKind(const Options& options) noexcept;

/**
 * @brief 명령행 인자를 읽는다.
 *
 * 잘못된 값이나 모르는 인자는 오류로 처리해, 벤치마크가 조용히 다른 설정으로
 * 도는 일을 막는다.
 *
 * @param[in]  argc    인자 수.
 * @param[in]  argv    인자 배열.
 * @param[out] options 읽은 값. 인자가 없으면 기본값이다.
 * @return 파싱에 성공하면 true.
 */
[[nodiscard]]
bool parseArguments(int argc, char* argv[], Options& options);

/**
 * @brief 제시 방식을 로그에 쓸 이름으로 바꾼다.
 *
 * @param[in] mode 제시 방식.
 * @return 짧은 이름. 로그에서 설정을 구분하는 데만 쓴다.
 */
[[nodiscard]]
const char* presentModeName(graphics::rhi::PresentMode mode) noexcept;

/**
 * @brief 카메라 동작을 로그에 쓸 이름으로 바꾼다.
 *
 * @param[in] motion 카메라 동작.
 * @return 짧은 이름. 로그에서 설정을 구분하는 데만 쓴다.
 */
[[nodiscard]]
const char* cameraMotionName(CameraMotion motion) noexcept;

/**
 * @brief 씬 종류를 로그·리포트에 쓸 이름으로 바꾼다.
 */
[[nodiscard]]
const char* sceneKindName(SceneKind kind) noexcept;

} // namespace nxt::sandbox
