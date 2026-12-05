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
 * @brief glTF 메시들을 업로드하고 World 공간 오브젝트로 배치한다.
 *
 * 각 메시는 고정 카메라 앞의 서로 다른 위치·깊이에 놓인다. 세 번째부터는
 * 화면 밖에 두어 컬링 on/off의 화면 결과를 비교할 수 있게 한다.
 *
 * @param[in,out] engine      GPU Mesh를 만들고 World를 받을 엔진.
 * @param[in]     contentRoot glTF 경로의 기준 디렉터리.
 * @param[in]     meshPaths   업로드할 glTF 경로들. 비어 있지 않아야 한다.
 * @return 모두 업로드·배치에 성공하면 true.
 */
[[nodiscard]]
bool buildMeshWorld(engine::Engine& engine, const std::filesystem::path& contentRoot,
                    const std::vector<std::string>& meshPaths);

} // namespace nxt::sandbox
