#include "engine_factory.hpp"

#include <nxt/core/diagnostics/log.hpp>
#include <shader_loader.hpp>

namespace nxt::sandbox {

std::optional<ShaderSet> loadEngineShaders(const std::filesystem::path& shaderDir) {
    ShaderSet shaders;
    shaders.vertex = app::loadSpirv(shaderDir / "scene.vert.spv");
    shaders.fragment = app::loadSpirv(shaderDir / "scene.frag.spv");
    shaders.instancedVertex = app::loadSpirv(shaderDir / "scene_instanced.vert.spv");
    shaders.indirectVertex = app::loadSpirv(shaderDir / "scene_indirect.vert.spv");
    shaders.indirectFragment = app::loadSpirv(shaderDir / "scene_indirect.frag.spv");
    shaders.perTextureVertex = app::loadSpirv(shaderDir / "scene_pertexture.vert.spv");
    shaders.perTextureFragment = app::loadSpirv(shaderDir / "scene_pertexture.frag.spv");
    shaders.perTextureInstancedVertex = app::loadSpirv(shaderDir / "scene_pertexture_instanced.vert.spv");
    shaders.perTextureIndirectVertex = app::loadSpirv(shaderDir / "scene_pertexture_indirect.vert.spv");
    shaders.perTextureIndirectFragment = app::loadSpirv(shaderDir / "scene_pertexture_indirect.frag.spv");
    shaders.skyVertex = app::loadSpirv(shaderDir / "sky.vert.spv");
    shaders.skyFragment = app::loadSpirv(shaderDir / "sky.frag.spv");
    shaders.skyCubemapFragment = app::loadSpirv(shaderDir / "sky_cubemap.frag.spv");
    shaders.gridVertex = app::loadSpirv(shaderDir / "grid.vert.spv");
    shaders.gridFragment = app::loadSpirv(shaderDir / "grid.frag.spv");
    shaders.shadowVertex = app::loadSpirv(shaderDir / "shadow.vert.spv");
    shaders.shadowFragment = app::loadSpirv(shaderDir / "shadow.frag.spv");
    shaders.indirectCompute = app::loadSpirv(shaderDir / "indirect_compact.comp.spv");
    shaders.postProcessCompute = app::loadSpirv(shaderDir / "postprocess_gain.comp.spv");
    shaders.indirectCullCompute = app::loadSpirv(shaderDir / "indirect_cull.comp.spv");
    shaders.iblIrradianceCompute = app::loadSpirv(shaderDir / "ibl_irradiance.comp.spv");
    shaders.iblPrefilterCompute = app::loadSpirv(shaderDir / "ibl_prefilter.comp.spv");
    shaders.iblBrdfCompute = app::loadSpirv(shaderDir / "ibl_brdf.comp.spv");
    shaders.postProcessVertex = app::loadSpirv(shaderDir / "postprocess.vert.spv");
    shaders.bloomExtractFragment = app::loadSpirv(shaderDir / "bloom_extract.frag.spv");
    shaders.bloomBlurFragment = app::loadSpirv(shaderDir / "bloom_blur.frag.spv");
    shaders.tonemapFragment = app::loadSpirv(shaderDir / "tonemap.frag.spv");
    shaders.particleUpdateCompute = app::loadSpirv(shaderDir / "particle_update.comp.spv");
    shaders.volumeUpdateCompute = app::loadSpirv(shaderDir / "volume_update.comp.spv");
    shaders.particleRenderVertex = app::loadSpirv(shaderDir / "particle_volume.vert.spv");
    shaders.particleRenderFragment = app::loadSpirv(shaderDir / "particle_volume.frag.spv");
    shaders.volumeSampleCompute = app::loadSpirv(shaderDir / "volume_sample.comp.spv");
    shaders.volumeRayMarchFragment = app::loadSpirv(shaderDir / "volume_ray_march.frag.spv");
    shaders.uiVertex = app::loadSpirv(shaderDir / "ui.vert.spv");
    shaders.uiFragment = app::loadSpirv(shaderDir / "ui.frag.spv");

    if (shaders.vertex.empty() || shaders.fragment.empty() || shaders.instancedVertex.empty() ||
        shaders.indirectVertex.empty() || shaders.indirectFragment.empty() || shaders.perTextureVertex.empty() ||
        shaders.perTextureFragment.empty() || shaders.perTextureInstancedVertex.empty() ||
        shaders.perTextureIndirectVertex.empty() || shaders.perTextureIndirectFragment.empty() ||
        shaders.skyVertex.empty() || shaders.skyFragment.empty() || shaders.skyCubemapFragment.empty() ||
        shaders.gridVertex.empty() || shaders.gridFragment.empty() || shaders.shadowVertex.empty() ||
        shaders.shadowFragment.empty() || shaders.indirectCompute.empty() || shaders.postProcessCompute.empty() ||
        shaders.indirectCullCompute.empty() || shaders.iblIrradianceCompute.empty() ||
        shaders.iblPrefilterCompute.empty() || shaders.iblBrdfCompute.empty() ||
        shaders.particleUpdateCompute.empty() || shaders.volumeUpdateCompute.empty() ||
        shaders.particleRenderVertex.empty() || shaders.particleRenderFragment.empty() ||
        shaders.postProcessVertex.empty() || shaders.bloomExtractFragment.empty() ||
        shaders.bloomBlurFragment.empty() || shaders.tonemapFragment.empty() ||
        shaders.volumeSampleCompute.empty() || shaders.volumeRayMarchFragment.empty() ||
        shaders.uiVertex.empty() || shaders.uiFragment.empty()) {
        NXT_LOG_ERROR(Engine, None, "shader load failed: {}", shaderDir.string());
        return std::nullopt;
    }
    return shaders;
}

engine::EngineDesc makeEngineDesc(Options& options, const ShaderSet& shaders, ui::UiBackend* uiBackend) {
    // 인자 없이 실행하면 3D 데모(앱 콘텐츠)를 보여 준다. --mesh가 있으면 그 목록을,
    // --objects가 있으면 Phase 1의 clip 공간 10만 삼각형 회귀 월드를 만든다.
    // 앱 데모는 저장소 content/, 스트레스 회귀는 테스트용 tests/fixtures를 쓴다.
    if ((resolveSceneKind(options) == SceneKind::Demo) && !options.contentSpecified) {
        options.contentRoot = NXT_CONTENT_DIR;
    }
    if (options.stress && !options.contentSpecified) {
        options.contentRoot = NXT_FIXTURES_DIR;
    }

    // 창 · instance · device · swapchain · 렌더러 · 프레임 루프를 엔진이 조립하고
    // 소유한다. 앱은 셰이더와 창 설정만 넘긴다. 셰이더 배열은 create()가 끝나면
    // 버려도 된다 — 파이프라인을 만드는 동안만 읽는다.
    // cameraControl은 앱이 계산해 features에 넣는다 (3-D0-1).
    options.features.cameraControl = !options.benchmark && !options.stress && options.features.cameraEnabled;

    return engine::EngineDesc{
        .appName = "NXT Sandbox",
        .window = {.title = "NXT Sandbox"},
        .vertexShader = shaders.vertex,
        .fragmentShader = shaders.fragment,
        .instancedVertexShader = shaders.instancedVertex,
        .indirectVertexShader = shaders.indirectVertex,
        .indirectFragmentShader = shaders.indirectFragment,
        .perTextureVertexShader = shaders.perTextureVertex,
        .perTextureFragmentShader = shaders.perTextureFragment,
        .perTextureInstancedVertexShader = shaders.perTextureInstancedVertex,
        .perTextureIndirectVertexShader = shaders.perTextureIndirectVertex,
        .perTextureIndirectFragmentShader = shaders.perTextureIndirectFragment,
        .skyVertexShader = shaders.skyVertex,
        .skyFragmentShader = shaders.skyFragment,
        .skyCubemapFragmentShader = shaders.skyCubemapFragment,
        .gridVertexShader = shaders.gridVertex,
        .gridFragmentShader = shaders.gridFragment,
        .shadowVertexShader = shaders.shadowVertex,
        .shadowFragmentShader = shaders.shadowFragment,
        .indirectComputeShader = shaders.indirectCompute,
        .postProcessComputeShader = shaders.postProcessCompute,
        .indirectCullComputeShader = shaders.indirectCullCompute,
        .iblIrradianceComputeShader = shaders.iblIrradianceCompute,
        .iblPrefilterComputeShader = shaders.iblPrefilterCompute,
        .iblBrdfComputeShader = shaders.iblBrdfCompute,
        .particleUpdateComputeShader = shaders.particleUpdateCompute,
        .volumeUpdateComputeShader = shaders.volumeUpdateCompute,
        .particleRenderVertexShader = shaders.particleRenderVertex,
        .particleRenderFragmentShader = shaders.particleRenderFragment,
        .postProcessVertexShader = shaders.postProcessVertex,
        .bloomExtractFragmentShader = shaders.bloomExtractFragment,
        .bloomBlurFragmentShader = shaders.bloomBlurFragment,
        .tonemapFragmentShader = shaders.tonemapFragment,
        .volumeSampleComputeShader = shaders.volumeSampleCompute,
        .volumeRayMarchFragmentShader = shaders.volumeRayMarchFragment,
        .uiVertexShader = shaders.uiVertex,
        .uiFragmentShader = shaders.uiFragment,
        .workerCount = options.workerCount,
        .contentRoot = options.contentRoot,
        .loadWorkerCount = options.loadWorkerCount,
        .presentMode = options.presentMode,
        .cameraMoveSpeed = options.cameraSpeed,
        .cameraLookSensitivity = options.cameraSensitivity,
        .features = options.features,
        .uploadBytesPerFrame = options.uploadBytesPerFrame,
        .tfUploadBytesPerFrame = options.tfUploadBytesPerFrame,
        .dataParameters = options.dataParameters,
        .uiBackend = uiBackend,
        .uiFontPath = options.uiFontPath,
    };
}

} // namespace nxt::sandbox
