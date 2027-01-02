#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief offscreen 색 부착물에 쓸 형식을 고른다.
 *
 * dzn은 B8G8R8A8_SRGB 일반 이미지를 render pass 색 부착물로 쓰면 디바이스를
 * 잃는다(docs/issues/0002). swapchain이 BGRA여도 offscreen은 같은 U/SRGB
 * 성질을 유지하는 RGBA를 써서 그 형식을 피한다. swapchain이 이미 RGBA면 그대로 쓴다.
 */
[[nodiscard]]
constexpr rhi::Format offscreenColorFormatFor(rhi::Format swapchainFormat) noexcept {
    switch (swapchainFormat) {
        case rhi::Format::B8G8R8A8Srgb:
            return rhi::Format::R8G8B8A8Srgb;
        case rhi::Format::B8G8R8A8Unorm:
            return rhi::Format::R8G8B8A8Unorm;
        default:
            return swapchainFormat;
    }
}

/// @brief Renderer가 그리는 부착물과 패스 대상 설정이다.
struct RendererTargetDesc {
    /// @brief 색 부착물의 형식. 보통 swapchain.format()이다.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식. FrameLoop::kDepthFormat이다.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief 깊이 테스트·쓰기를 켤지 여부. false면 draw 순서가 앞뒤를 정한다.
    bool depthEnabled{false};

    /// @brief 씬 색을 transient offscreen에 그리고 카피 패스로 swapchain에 옮기는 경로를 쓸지 여부이다.
    bool offscreenEnabled{false};
};

/// @brief Renderer가 선택하는 렌더링 기능과 큐 경로 설정이다.
struct RendererFeatureDesc {
    /// @brief 인스턴스 업로드 슬롯을 미리 준비할지 여부이다 (4-D2).
    bool instancingEnabled{false};

    /// @brief set 1과 push constant를 bindless 배열 경로로 쓸지 여부이다 (5-A4).
    bool bindless{true};

    /// @brief per-object draw를 간접 버퍼 기반 drawIndirect 경로로 기록할지 여부이다 (5-B2).
    bool indirect{false};

    /// @brief 전용 compute 큐를 업로드·비동기 작업에 쓸지 여부이다 (5-C2).
    bool asyncCompute{false};

    /// @brief 전용 transfer 큐를 업로드 경로에 쓸지 여부이다 (5-C2).
    bool transferQueue{false};

    /// @brief 프러스텀 컬링과 간접 인수 작성을 GPU compute로 수행한다 (5-C4).
    bool gpuCull{false};

    /// @brief GPU 작성 결과와 CPU 경로를 비교 검증한다 (5-C4).
    bool indirectVerify{false};

    /// @brief 구간별 다중 간접 draw와 오브젝트 레코드 storage buffer를 사용한다 (5-C5).
    bool multiIndirect{false};

    /// @brief 입자 및 볼륨 갱신 compute 패스를 켤지 여부이다. 기본값은 off이다.
    bool compute{false};

    /// @brief 시뮬레이션할 입자 수이다 (6-A4). 기본값은 particle_volume_pass.hpp의 kParticleCapacity와 같다.
    std::uint32_t particleCount{1024u};

    /// @brief 정적 볼륨 텍스처를 레이 마칭 패스로 시각화할지 여부이다 (6-B2). 기본값은 on이다.
    bool volumetric{true};

    /// @brief 픽셀당 레이 마칭 스텝 수이다 (6-B2). 품질과 성능을 트레이드오프한다.
    std::uint32_t rayMarchSteps{64u};

    /// @brief 정적 볼륨 텍스처의 한 변 복셀 수이다 (6-B4). 해상도 스윕과 메모리 비교에 쓴다.
    std::uint32_t volumeSize{32u};
};

/// @brief 패스와 업로더가 소비하는 셰이더 SPIR-V 묶음이다.
struct RendererShaderSet {
    /// @brief GPU 간접 인수 작성용 compute 셰이더 SPIR-V 워드 배열이다 (5-B3).
    std::span<const std::uint32_t> indirectCompute;

    /// @brief 후처리 gain compute 패스의 SPIR-V 워드 배열이다 (5-C3).
    std::span<const std::uint32_t> postProcessCompute;

    /// @brief GPU 컬링·간접 인수 compute 셰이더 SPIR-V 워드 배열이다 (5-C4).
    std::span<const std::uint32_t> indirectCullCompute;

    /// @brief IBL irradiance 큐브맵 적분 compute 셰이더 SPIR-V 워드 배열이다 (5-D3).
    std::span<const std::uint32_t> iblIrradianceCompute;

    /// @brief IBL pre-filtered 큐브맵 적분 compute 셰이더 SPIR-V 워드 배열이다 (5-D3).
    std::span<const std::uint32_t> iblPrefilterCompute;

    /// @brief IBL BRDF LUT 적분 compute 셰이더 SPIR-V 워드 배열이다 (5-D3).
    std::span<const std::uint32_t> iblBrdfCompute;

    /// @brief 입자 위치 및 속도 갱신 compute 셰이더 SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> particleUpdateCompute;

    /// @brief 볼륨 밀도 갱신 compute 셰이더 SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> volumeUpdateCompute;

    /// @brief compute가 갱신한 입자 위치를 읽는 vertex SPIR-V 워드 배열이다 (6-A2).
    std::span<const std::uint32_t> particleRenderVertex;

    /// @brief compute가 갱신한 볼륨 밀도를 읽는 fragment SPIR-V 워드 배열이다 (6-A2).
    std::span<const std::uint32_t> particleRenderFragment;

    /// @brief 씬 패스 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> sceneVertex;

    /// @brief 씬 패스 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> sceneFragment;

    /// @brief 인스턴스 드로우용 버텍스 단계 SPIR-V 워드 배열이다 (4-D3).
    std::span<const std::uint32_t> sceneInstancedVertex;

    /// @brief bindless 다중 간접 draw용 버텍스 셰이더이다 (5-C5).
    std::span<const std::uint32_t> sceneIndirectVertex;

    /// @brief bindless 다중 간접 draw용 프래그먼트 셰이더이다 (5-C5).
    std::span<const std::uint32_t> sceneIndirectFragment;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 버텍스 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureVertex;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 프래그먼트 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureFragment;

    /// @brief bindless=false일 때 쓰는 per-texture 인스턴스 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureInstancedVertex;

    /// @brief bindless=false 다중 간접 draw용 버텍스 셰이더이다 (5-C5).
    std::span<const std::uint32_t> perTextureIndirectVertex;

    /// @brief bindless=false 다중 간접 draw용 프래그먼트 셰이더이다 (5-C5).
    std::span<const std::uint32_t> perTextureIndirectFragment;

    /// @brief 스카이 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyVertex;

    /// @brief 스카이 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyFragment;

    /// @brief pre-filtered cubemap 스카이 프래그먼트 SPIR-V 워드 배열이다 (5-D1).
    std::span<const std::uint32_t> skyCubemapFragment;

    /// @brief 그리드 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridVertex;

    /// @brief 그리드 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridFragment;

    /// @brief 그림자 깊이 패스 버텍스 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowVertex;

    /// @brief 그림자 깊이 패스 프래그먼트 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowFragment;

    /// @brief postprocess fullscreen triangle vertex 셰이더 SPIR-V 워드 배열이다 (5-D4).
    std::span<const std::uint32_t> postProcessVertex;

    /// @brief bloom bright 추출 fragment 셰이더 SPIR-V 워드 배열이다 (5-D4).
    std::span<const std::uint32_t> bloomExtractFragment;

    /// @brief bloom separable blur fragment 셰이더 SPIR-V 워드 배열이다 (5-D4).
    std::span<const std::uint32_t> bloomBlurFragment;

    /// @brief ACES tonemap·bloom 합성 fragment 셰이더 SPIR-V 워드 배열이다 (5-D4).
    std::span<const std::uint32_t> tonemapFragment;

    /// @brief 볼륨 텍스처 샘플링 검증 compute 셰이더 SPIR-V 워드 배열이다 (6-B1).
    std::span<const std::uint32_t> volumeSampleCompute;

    /// @brief 볼륨 레이 마칭 fragment 셰이더 SPIR-V 워드 배열이다 (6-B2).
    ///        vertex 단계는 postProcessVertex의 fullscreen triangle를 재사용한다.
    std::span<const std::uint32_t> volumeRayMarchFragment;

    /// @brief UI 버텍스 셰이더 SPIR-V 워드 배열이다 (7-A0).
    std::span<const std::uint32_t> uiVertex;

    /// @brief UI 프래그먼트 셰이더 SPIR-V 워드 배열이다 (7-A0).
    std::span<const std::uint32_t> uiFragment;
};

/// @brief 방향광 그림자 맵 설정이다.
struct RendererShadowDesc {
    /// @brief 그림자 깊이 패스를 켤지 여부이다 (4-C1).
    bool enabled{false};

    /// @brief 그림자 맵 한 변의 픽셀 수이다 (4-C1).
    std::uint32_t size{2048u};

    /// @brief 그림자 3×3 PCF를 켤지 여부이다 (4-C2).
    bool pcfEnabled{true};
};

/// @brief IBLProbe의 환경 맵 해상도·밉·샘플 설정이다 (5-D1).
struct RendererIblDesc {
    /// @brief IBL 환경광을 켤지 여부이다. false면 0 데이터를 바인딩한다.
    bool enabled{false};

    /// @brief irradiance map 한 면의 해상도이다.
    std::uint32_t irradianceSize{32};

    /// @brief pre-filtered map 밉 0 한 면의 해상도이다.
    std::uint32_t prefilterSize{128};

    /// @brief pre-filtered map 밉 단계 수이다.
    std::uint32_t prefilterMipLevels{5};

    /// @brief BRDF LUT 한 변의 해상도이다.
    std::uint32_t brdfLutSize{512};

    /// @brief irradiance 적분 샘플 수이다.
    std::uint32_t irradianceSamples{64};

    /// @brief prefilter 적분 샘플 수이다.
    std::uint32_t prefilterSamples{64};

    /// @brief BRDF LUT 적분 샘플 수이다.
    std::uint32_t brdfSamples{64};
};

/// @brief 후처리(HDR·bloom·tonemap) 설정이다
struct RendererPostProcessDesc {
    /// @brief 후처리를 켤지 여부이다. false면 기존 출력 경로를 그대로 사용한다.
    bool enabled{false};

    /// @brief tonemap 앞에 곱하는 노출값이다. 1.0이 중립이다.
    float exposure{1.0f};
};

/**
 * @brief 렌더러 생성 설정이다.
 *
 * 설정을 대상·기능·셰이더·그림자·IBL 단위로 묶어 Renderer 생성자 호출부와
 * Renderer 내부가 같은 의미 단위를 공유하게 한다.
 */
struct RendererDesc {
    RendererTargetDesc target{};
    RendererFeatureDesc features{};
    RendererShaderSet shaders{};
    RendererShadowDesc shadow{};
    RendererIblDesc ibl{};
    RendererPostProcessDesc postProcess{};
    bool uiEnabled{false};
};

} // namespace nxt::renderer
