#pragma once

#include "options.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nxt/assets/types/asset_type.hpp>
#include <string>
#include <vector>

namespace nxt::engine {
class Engine;
}

namespace nxt::sandbox {

/// @brief 기본 데모 씬이 요청하는 콘텐츠 메시 수이다.
inline constexpr std::size_t kDemoMeshCount = 4;

/// @brief --materials를 주지 않은 기본 데모의 오브젝트 수이다. (바닥면 제외)
inline constexpr std::size_t kDefaultDemoObjectCount = 8;

/// @brief --materials를 주지 않은 기본 데모의 재질 수이다.
inline constexpr std::size_t kDefaultDemoMaterialCount = kDemoMeshCount;

/// @brief --materials 측정에서 재질 수와 무관하게 유지하는 오브젝트 수 하한이다.
///        5-A4의 재질 1/8/64 비교가 같은 콘텐츠·카메라를 쓰도록 64로 둔다.
inline constexpr std::size_t kDemoMaterialSceneObjects = 64;

/// @brief 기본 데모 씬이 읽는 파일 목록이다.
[[nodiscard]]
std::vector<std::string> demoContentPaths();

/**
 * @brief --materials 값에 따른 기본 데모 오브젝트 수를 반환한다 (4-B4).
 *
 * 0이면 기본 데모(`kDefaultDemoObjectCount`)를 쓴다. 1 이상이면 같은 콘텐츠
 * 배치를 순환해 오브젝트 수를 64 이상으로 고정하고, 재질 수만 바꿔 비교한다.
 * 5-A4의 1/8/64 재질 비교는 모두 64 오브젝트로 같은 배치를 쓴다.
 */
[[nodiscard]]
std::size_t demoObjectCount(std::uint32_t materialCount) noexcept;

/// @brief --materials 값에 따른 실제 재질 수를 반환한다. 0이면 기본 4개다.
[[nodiscard]]
std::size_t demoMaterialCount(std::uint32_t materialCount) noexcept;

/**
 * @brief 기본 실행에서 보여 주는 3D 데모 씬을 만든다.
 *
 * 나무 상자·금속 구·붐박스·아보카도 메시를 여러 행으로 배치하고, 그림자를
 * 받도록 절차적 바닥면을 추가한다. 메시와 텍스처는 모두 비동기로 요청되므로
 * 프레임이 시작되면 업로드 예산 안에서 차례로 나타난다.
 *
 * @param[in,out] engine        비동기 요청을 받고 논리 씬을 채울 엔진.
 * @param[in]     ownership     요청 소유권이다. 전환 벤치마크는 Scene을 넘겨
 *                              switchScene()이 실제로 해제하게 한다.
 * @param[in]     materialCount 4-B4 측정용 재질 수이다. 0이면 기본 오브젝트·
 *                              4개 재질 기본 데모를 만든다.
 * @return 모든 요청이 수락되면 true.
 */
[[nodiscard]]
bool buildDemoWorld(engine::Engine& engine, assets::AssetOwnership ownership = assets::AssetOwnership::App,
                    std::uint32_t materialCount = 0);

/**
 * @brief 고정된 그리드에 단위 삼각형 오브젝트 N개를 만든다.
 *
 * Phase 1의 10만 삼각형 회귀 모드이다. 각 오브젝트는 clip 공간 변환을 가지며
 * 카메라 view/projection을 적용하지 않는다. --objects로 명시했을 때만 쓴다.
 *
 * @param[in,out] engine      논리 씬에 오브젝트를 추가할 엔진.
 * @param[in]     objectCount 만들 오브젝트 수. 1 이상이어야 한다.
 */
void buildBenchmarkWorld(engine::Engine& engine, std::uint32_t objectCount);

/**
 * @brief glTF 메시들을 비동기로 요청하고 World 공간 오브젝트로 배치한다.
 *
 * 각 메시는 고정 카메라 앞의 서로 다른 위치·깊이에 놓인다. texturePaths가 있으면
 * 같은 인덱스의 glTF base color 이미지를 비동기로 요청해 그 메시에 붙인다.
 * 업로드 완료 전에는 1x1 흰색 fallback으로 그려지고, 텍스처가 없거나 실패한
 * 메시는 baseColorFactor 단색으로 그린다.
 *
 * @param[in,out] engine       비동기 요청을 받고 씬을 채울 엔진.
 * @param[in]     contentRoot  glTF 경로의 기준 디렉터리.
 * @param[in]     meshPaths    요청할 glTF 경로들. 비어 있지 않아야 한다.
 * @param[in]     texturePaths 같은 인덱스에 붙일 텍스처 glTF 경로들. 더 짧아도 된다.
 * @param[in]     ownership    요청 소유권이다. 전환 벤치마크는 Scene을 넘겨
 *                             switchScene()이 실제로 해제하게 한다.
 * @return 모든 메시 요청이 수락되면 true.
 */
[[nodiscard]]
bool buildMeshWorld(engine::Engine& engine, const std::filesystem::path& contentRoot,
                    const std::vector<std::string>& meshPaths, const std::vector<std::string>& texturePaths,
                    assets::AssetOwnership ownership = assets::AssetOwnership::App);

/**
 * @brief 4-C2 그림자 바이어스 검증용 절차적 씬을 만든다.
 *
 * 절차적 평면·박스 메시를 업로드하고 World 공간에 바닥(8×8m), 상자, 얇은 수직 판,
 * 추가 상자를 배치한다. 광원은 고도 45도·방위각 30도의 비스듬한 방향광이다.
 * 바닥과 얇은 판의 넓은 면이 acne를, 상자·판의 모서리가 peter-panning을 드러낸다.
 *
 * @param[in,out] engine 기하와 방향광을 넣을 엔진.
 * @return 메시 업로드와 씬 구성이 모두 수락되면 true.
 */
[[nodiscard]]
bool buildShadowFixtureWorld(engine::Engine& engine);

/**
 * @brief World 공간에서 같은 메시를 대량 배치하는 4-D2 인스턴스 월드를 만든다.
 *
 * 절차적 큐브 메시 하나를 GPU에 올리고, 카메라 앞 그리드에 instanceCount개의
 * World 공간 오브젝트를 배치한다. 모두 같은 메시·재질 키를 써서 배치 목록이
 * 소수 배치로 묶이고 인스턴스 버퍼 업로드 경로를 측정할 수 있다.
 *
 * @param[in,out] engine        메시를 만들고 월드 오브젝트를 채울 엔진.
 * @param[in]     instanceCount 배치할 인스턴스 수. 1 이상이어야 한다.
 * @return 메시 생성과 월드 구성이 모두 수락되면 true.
 */
[[nodiscard]]
bool buildInstancedWorld(engine::Engine& engine, std::uint32_t instanceCount);

/**
 * @brief 해석된 씬 종류에 맞는 월드를 만든다.
 *
 * main의 초기 구성과 벤치마크 전환 재구성이 같은 분기를 공유한다.
 *
 * @param[in,out] engine      월드를 채울 엔진.
 * @param[in]     options     씬 선택과 개수 옵션.
 * @param[in]     sceneKind   resolveSceneKind() 결과.
 * @param[in]     ownership   비동기 자산 요청 소유권.
 * @return 모든 구성이 수락되면 true.
 */
[[nodiscard]]
bool buildSceneWorld(engine::Engine& engine, const Options& options, SceneKind sceneKind,
                     assets::AssetOwnership ownership);

} // namespace nxt::sandbox
