#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nxt::engine {
class Engine;
}

namespace nxt::renderer {
class World;
}

namespace nxt::sandbox {

/**
 * @brief 고정된 그리드에 단위 삼각형 오브젝트 N개를 만든다.
 *
 * Phase 1의 10만 삼각형 회귀 모드이다. 각 오브젝트는 clip 공간 변환을 가지며
 * 카메라 view/projection을 적용하지 않는다.
 *
 * @param[in,out] world       채울 월드.
 * @param[in]     objectCount 만들 오브젝트 수. 1 이상이어야 한다.
 */
void buildBenchmarkWorld(renderer::World& world, std::uint32_t objectCount);

/**
 * @brief glTF 메시들을 비동기로 요청하고 World 공간 오브젝트로 배치한다.
 *
 * 각 메시는 고정 카메라 앞의 서로 다른 위치·깊이에 놓인다. texturePaths가 있으면
 * 같은 인덱스의 glTF base color 이미지를 비동기로 요청해 그 메시에 붙인다.
 * 반환된 예약 핸들은 업로드 완료 전까지 1x1 흰색 fallback으로 그려지고,
 * 텍스처가 없거나 실패한 메시는 baseColorFactor 단색으로 그린다.
 *
 * @param[in,out] engine       비동기 요청을 받고 World를 채울 엔진.
 * @param[in]     contentRoot  glTF 경로의 기준 디렉터리.
 * @param[in]     meshPaths    요청할 glTF 경로들. 비어 있지 않아야 한다.
 * @param[in]     texturePaths 같은 인덱스에 붙일 텍스처 glTF 경로들. 더 짧아도 된다.
 * @return 모든 메시 요청이 수락되면 true.
 */
[[nodiscard]]
bool buildMeshWorld(engine::Engine& engine, const std::filesystem::path& contentRoot,
                    const std::vector<std::string>& meshPaths, const std::vector<std::string>& texturePaths);

} // namespace nxt::sandbox
