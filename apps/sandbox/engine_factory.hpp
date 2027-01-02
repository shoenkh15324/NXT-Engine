#pragma once

#include "options.hpp"

#include <cstdint>
#include <filesystem>
#include <nxt/engine/engine.hpp>
#include <nxt/ui/ui_backend.hpp>
#include <optional>
#include <vector>

namespace nxt::sandbox {

/// @brief 엔진이 파이프라인을 만들 때 읽는 셰이더 워드 묶음이다.
struct ShaderSet {
    std::vector<std::uint32_t> vertex;
    std::vector<std::uint32_t> fragment;
    std::vector<std::uint32_t> instancedVertex;
    std::vector<std::uint32_t> indirectVertex;
    std::vector<std::uint32_t> indirectFragment;
    std::vector<std::uint32_t> perTextureVertex;
    std::vector<std::uint32_t> perTextureFragment;
    std::vector<std::uint32_t> perTextureInstancedVertex;
    std::vector<std::uint32_t> perTextureIndirectVertex;
    std::vector<std::uint32_t> perTextureIndirectFragment;
    std::vector<std::uint32_t> skyVertex;
    std::vector<std::uint32_t> skyFragment;
    std::vector<std::uint32_t> skyCubemapFragment;
    std::vector<std::uint32_t> gridVertex;
    std::vector<std::uint32_t> gridFragment;
    std::vector<std::uint32_t> shadowVertex;
    std::vector<std::uint32_t> shadowFragment;
    std::vector<std::uint32_t> indirectCompute;
    std::vector<std::uint32_t> postProcessCompute;
    std::vector<std::uint32_t> indirectCullCompute;
    std::vector<std::uint32_t> iblIrradianceCompute;
    std::vector<std::uint32_t> iblPrefilterCompute;
    std::vector<std::uint32_t> iblBrdfCompute;
    std::vector<std::uint32_t> particleUpdateCompute;
    std::vector<std::uint32_t> volumeUpdateCompute;
    std::vector<std::uint32_t> particleRenderVertex;
    std::vector<std::uint32_t> particleRenderFragment;
    std::vector<std::uint32_t> postProcessVertex;
    std::vector<std::uint32_t> bloomExtractFragment;
    std::vector<std::uint32_t> bloomBlurFragment;
    std::vector<std::uint32_t> tonemapFragment;
    std::vector<std::uint32_t> volumeSampleCompute;
    std::vector<std::uint32_t> volumeRayMarchFragment;
    std::vector<std::uint32_t> uiVertex;
    std::vector<std::uint32_t> uiFragment;
};

/**
 * @brief 실행 파일 옆 shaders/의 SPIR-V를 모두 읽는다.
 *
 * GPU 객체를 만들기 전에 읽으므로, 실패하면 자원을 정리하지 않고 바로 끝낼 수 있다.
 *
 * @param[in] shaderDir .spv가 있는 디렉터리.
 * @return 하나라도 읽지 못하면 std::nullopt이다.
 */
[[nodiscard]]
std::optional<ShaderSet> loadEngineShaders(const std::filesystem::path& shaderDir);

/**
 * @brief 옵션에서 엔진 기술을 만든다.
 *
 * 데모·스트레스 기본 콘텐츠 기준과 cameraControl을 옵션에 반영한다 (인자).
 * 셰이더 배열은 엔진 생성(generate)이 끝나면 버려도 된다.
 *
 * @param[in,out] options      콘텐츠 기준과 cameraControl을 여기에 반영한다.
 * @param[in]     shaders      읽어 둔 셰이더 묶음.
 * @return 엔진 기술자.
 */
[[nodiscard]]
engine::EngineDesc makeEngineDesc(Options& options, const ShaderSet& shaders, ui::UiBackend* uiBackend);

} // namespace nxt::sandbox
