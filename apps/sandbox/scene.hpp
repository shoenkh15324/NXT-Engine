#pragma once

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

/// @brief 기본 데모 씬이 요청하는 메시 수이다. 벤치마크 헤더가 쓴다.
inline constexpr std::size_t kDemoMeshCount = 3;

/// @brief 기본 데모 씬이 읽는 파일 목록이다.
[[nodiscard]]
std::vector<std::string> demoContentPaths();

/**
 * @brief 기본 실행에서 보여 주는 Phase 2 데모 씬을 만든다.
 *
 * content/demo의 쿼드 세 개를 서로 다른 위치와 크기로 배치한다. 앞의 두 개는
 * PNG·JPEG base color 텍스처를 쓰고, 마지막은 텍스처 없이 baseColorFactor만
 * 쓴다. 메시와 텍스처는 모두 비동기로 요청되므로, 프레임이 시작되면 업로드
 * 예산 안에서 차례로 나타난다.
 *
 * @param[in,out] engine    비동기 요청을 받고 논리 씬을 채울 엔진.
 * @param[in]     ownership 요청 소유권이다. 전환 벤치마크는 Scene을 넘겨
 *                          switchScene()이 실제로 해제하게 한다.
 * @return 모든 요청이 수락되면 true.
 */
[[nodiscard]]
bool buildDemoWorld(engine::Engine& engine, assets::AssetOwnership ownership = assets::AssetOwnership::App);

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

} // namespace nxt::sandbox
