#pragma once

#include <deque>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <nxt/core/handle/handle_manager.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace nxt::assets {

/**
 * @brief 살아 있는 요청과 CPU 메시가 차지하는 양이다.
 *
 * 종료 시 모든 값이 0이면 AssetManager가 결과·경로 소유권을 남기지 않았다는 뜻이다.
 */
struct AssetManagerStats {
    std::size_t liveRequests{0};
    std::size_t cpuReady{0};
    std::uint64_t cpuBytes{0};
};

/**
 * @brief CPU 메시 요청과 결과를 슬롯·세대 핸들로 소유한다.
 *
 * 요청은 `Queued -> Loading -> CpuReady` 또는 `Failed`로만 진행한다.
 * CpuReady는 CPU 데이터가 준비됐다는 뜻이며, GPU 업로드·draw 가능 상태는
 * renderer/world가 별도로 관리한다. 이 클래스에는 GPU 상태를 두지 않는다.
 *
 * resolve()가 돌려주는 포인터는 unload() 또는 슬롯 재사용 전까지 유효하다.
 * 슬롯은 std::deque에 있어 새 요청 추가로 기존 포인터가 재할당되지 않는다.
 *
 * @note Thread safety: thread-safe하지 않다. 소유 스레드에서만 호출한다.
 *       worker의 완료는 2-A6에서 이벤트로 전달하고, 소유 스레드가
 *       complete()/fail()을 호출한다.
 */
class AssetManager {
public:
    /**
     * @brief 새 CPU 메시 요청을 Queued 상태로 등록한다.
     *
     * 슬롯이 고갈되면 invalid 핸들을 반환한다.
     * 경로 검증은 로더(2-A3)의 책임이다.
     *
     * @param[in] path `content/` 기준 상대 경로.
     */
    [[nodiscard]]
    MeshHandle request(std::string path);

    /// @brief Queued 요청을 Loading으로 옮긴다. 상태가 맞지 않으면 false.
    [[nodiscard]]
    bool beginLoad(MeshHandle handle) noexcept;

    /**
     * @brief Loading 요청을 CpuReady로 완료하고 CPU 메시 소유권을 넘겨받는다.
     *
     * Loading이 아니거나 핸들이 stale이면 메시를 받지 않고 false를 반환한다.
     */
    [[nodiscard]]
    bool complete(MeshHandle handle, CpuMesh mesh);

    /// @brief Queued/Loading 요청을 Failed로 끝낸다. None 오류는 거부한다.
    [[nodiscard]]
    bool fail(MeshHandle handle, gltf::GltfError error) noexcept;

    /**
     * @brief 요청을 해제하고 세대를 올린다.
     *
     * 이후 같은 핸들의 resolve/state/complete/unload는 모두 거부된다.
     * 슬롯은 다음 request()에서 새 세대로 재사용될 수 있다.
     */
    [[nodiscard]]
    bool unload(MeshHandle handle) noexcept;

    /// @brief CpuReady인 요청의 CPU 메시를 반환한다. 아니면 nullptr.
    [[nodiscard]]
    const CpuMesh* resolve(MeshHandle handle) const noexcept;

    /// @brief 살아 있는 요청의 상태를 반환한다. stale 핸들이면 nullopt.
    [[nodiscard]]
    std::optional<AssetState> state(MeshHandle handle) const noexcept;

    /// @brief Failed 요청의 오류를 반환한다. 그 외에는 nullopt.
    [[nodiscard]]
    std::optional<gltf::GltfError> error(MeshHandle handle) const noexcept;

    /// @brief 살아 있는 요청의 경로를 반환한다. stale 핸들이면 빈 view.
    [[nodiscard]]
    std::string_view path(MeshHandle handle) const noexcept;

    /**
     * @brief 살아 있는 요청·CPU 메시 보유량을 반환한다.
     *
     * unload() 뒤에는 해당 요청의 몫이 즉시 빠진다. 종료 검증은 이 값이
     * 전부 0인지로 확인한다.
     */
    [[nodiscard]]
    AssetManagerStats stats() const noexcept {
        return AssetManagerStats{liveCount_, cpuReady_, cpuBytes_};
    }

private:
    struct Request {
        std::string path;
        AssetState state{AssetState::Queued};
        gltf::GltfError error{gltf::GltfError::None};
        CpuMesh mesh;
    };

    [[nodiscard]]
    Request* find(MeshHandle handle) noexcept;

    [[nodiscard]]
    const Request* find(MeshHandle handle) const noexcept;

    nxt::core::handle::HandleManager<MeshTag> handles_;

    /// 참조 안정성 때문에 deque를 쓴다. 자세한 이유는 클래스 주석 참고.
    std::deque<Request> requests_;

    /// @brief stats()가 돌려주는 보유량이다. request/complete/unload에서만 바뀐다.
    std::size_t liveCount_{0};
    std::size_t cpuReady_{0};
    std::uint64_t cpuBytes_{0};
};

} // namespace nxt::assets
