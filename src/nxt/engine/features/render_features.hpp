#pragma once

#include <cstdint>
#include <nxt/renderer/frame/frame_context.hpp>
#include <string>

namespace nxt::engine {

/**
 * @brief 투영 방식이다 (3-D3). Orthographic은 --view 2d이다.
 */
enum class ProjectionMode : std::uint8_t {
    Perspective,  ///< 원근 투영이다.
    Orthographic, ///< 정사영 투영이다 (2D 비교용).
};

/**
 * @brief 측정 스위치 묶음이다. (3-D0-1).
 *
 * CLI·벤치마크 로그·엔진이 같은 정의를 쓰기 위한 단일 출처이다.
 */
struct RenderFeatures {
    /// @brief 프러스텀 컬링을 켤지 여부이다.
    bool culling = true;

    /// @brief 깊이 테스트·쓰기를 켤지 여부이다 (3-C2).
    bool depthEnabled = true;

    /// @brief 배치(모델) 변환을 적용할지 여부이다 (3-C4).
    bool transformEnabled = true;

    /// @brief 프레임마다 카메라 행렬을 다시 계산할지 여부이다 (3-A4).
    bool cameraEnabled = true;

    /// @brief 원근 투영을 적용할지 여부이다 (3-B4). false면 단위 행렬이다.
    bool projectionEnabled = true;

    /// @brief 투영 방식이다 (3-D3). projectionEnabled가 false면 무시된다.
    ProjectionMode projectionMode = ProjectionMode::Perspective;

    /// @brief WASD·마우스·휠 입력으로 카메라를 제어할지 여부이다 (3-A5).
    bool cameraControl = false;

    /// @brief CPU 구간 계측(Profiler)을 켤지 여부이다.
    bool profiler = true;

    /**
     * @brief 씬 색을 transient offscreen에 그리고 카피 패스로 swapchain에 옮기는
     *        다중 패스 경로를 쓸지 여부이다 (4-A4). 끄면 swapchain에 직접 그린다.
     *        지원하지 않는 surface에서는 엔진이 끄고 직접 경로를 유지한다.
     */
    bool multipass = false;

    /// @brief 배경 스카이박스 방식이다 (4-A5, 5-D1). 2 키로 실행 중 전환한다.
    renderer::SkyboxMode skybox = renderer::SkyboxMode::Cubemap;

    /// @brief IBL 환경 광원을 재질과 배경에 반영할지 여부이다 (5-D1).
    bool ibl = true;

    /// @brief irradiance map 한 면의 해상도이다 (5-D5 해상도 스윕용).
    std::uint32_t iblIrradianceSize = 32;

    /// @brief pre-filtered map 밉 0 한 면의 해상도이다 (5-D5 해상도 스윕용).
    std::uint32_t iblPrefilterSize = 128;

    /// @brief pre-filtered map 밉 단계 수이다 (5-D5 해상도 스윕용).
    std::uint32_t iblPrefilterMipLevels = 5;

    /// @brief BRDF LUT 한 변의 해상도이다 (5-D5 해상도 스윕용).
    std::uint32_t iblBrdfLutSize = 512;

    /// @brief 기준면 그리드를 그릴지 여부이다 (4-A5). 1 키로 실행 중 전환한다.
    bool grid = true;

    /// @brief 환경 색상 프리셋이다 (4-A5). 3 키로 순환한다.
    renderer::EnvironmentPreset environmentPreset = renderer::EnvironmentPreset::Dark;

    /// @brief 그리드 minor 칸 한 변의 길이(미터)이다 (4-A5, --grid-scale).
    float gridScale = 1.0f;

    /// @brief 조명 토글이다.
    bool lighting{true};

    /// @brief 방향광 그림자 맵과 깊이 전용 패스를 켤지 여부이다. 기본값은 off이다.
    bool shadow = false;

    /// @brief 그림자 맵 한 변의 픽셀 수이다. 1024/2048/4096 중 하나이다.
    std::uint32_t shadowSize = 2048u;

    /// @brief 그림자 PCF 켤지 여부이다 (4-C2). 기본값은 on.
    bool shadowPcf = true;

    /// @brief visible 목록을 배치로 묶을지 여부이다. 기본값은 off이다.
    bool instancing = false;

    /// @brief per-object draw를 RHI drawMulti 번들로 기록할지 여부이다 (5-A3).
    bool multiDraw = false;

    /// @brief set 1과 push constant를 bindless 배열 경로로 쓸지 여부이다 (5-A4).
    ///        false면 per-texture descriptor set 경로로 비교한다.
    bool bindless = true;

    /// @brief per-object draw를 간접 버퍼 기반 drawIndirect 경로로 기록할지 여부이다 (5-B2).
    ///        기본값은 off이며 장치가 drawIndirect를 지원할 때만 켜진다.
    bool indirect = false;

    /// @brief 프러스텀 컬링과 간접 인수 작성을 GPU compute로 수행한다 (5-C4). 기본 off.
    bool gpuCull = false;

    /// @brief GPU 작성 결과를 CPU 경로와 비교하는 검증 모드이다 (5-C4). 기본 off.
    bool indirectVerify = false;

    /// @brief 구간별 다중 간접 draw와 오브젝트 레코드 storage buffer를 사용한다 (5-C5). 기본 off.
    bool multiIndirect = false;

    /// @brief 전용 compute 큐에서 비동기 compute를 쓸지 여부이다. 기본값 off.
    bool asyncCompute = false;

    /// @brief 전용 transfer 큐에서 업로드를 제출할지 여부이다. 기본값 off.
    bool transferQueue = false;

    /// @brief HDR bloom·tonemap 후처리를 켤지 여부이다. 기본값 on.
    bool postprocess = true;

    /// @brief 후처리 tonemap에 적용하는 노출값이다. 1.0이 중립이다.
    float exposure = 1.0f;

    /// @brief 입자 및 볼륨 갱신 compute 패스와 소비 그래픽스 패스를 켤지 여부이다 (6-A1, 6-A2).
    ///        기본값은 on이다. 기본 실행에서 입자 구름이 화면에 그려진다.
    bool compute = true;

    /// @brief 시뮬레이션할 입자 수이다 (6-A4). 기본값은 renderer의 kParticleCapacity와 같다.
    std::uint32_t particleCount = 1024u;

    /// @brief 정적 볼륨 텍스처를 레이 마칭 패스로 시각화할지 여부이다 (6-B2). 기본값은 on이다.
    bool volumetric = true;

    /// @brief 픽셀당 레이 마칭 스텝 수이다 (6-B2). 품질·성능 트레이드오프 파라미터이다.
    std::uint32_t rayMarchSteps = 64u;

    /// @brief 정적 볼륨 텍스처의 한 변 복셀 수이다 (6-B4). 해상도 스윕 파라미터이다.
    std::uint32_t volumeSize = 32u;

    /// @brief 볼륨 전송 함수(tf) 프리셋이다 (6-B3). 시작값이고 실행 중 4 키가 순환한다.
    renderer::VolumeTransferPreset transferPreset = renderer::VolumeTransferPreset::BlueRed;

    /// @brief 과학 데이터셋 입력 경로를 사용할지 여부이다 (6-C1). 기본값은 off이다.
    bool data = false;

    /// @brief UI 어댑터와 UI 패스를 켤지 여부이다 (7-A0). 기본값은 off이다.
    bool ui = false;
};

/**
 * @brief 측정 스위치를 한 줄 설정으로 바꾼다 (3-D0-1).
 *
 * @param[in] features 측정 스위치 묶음.
 * @return 로그·캡처 JSON에 그대로 쓰는 한 줄 설명이다.
 */
[[nodiscard]]
std::string describeRenderFeatures(const RenderFeatures& features);

} // namespace nxt::engine
