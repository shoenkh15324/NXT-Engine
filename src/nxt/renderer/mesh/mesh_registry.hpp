#pragma once

#include <nxt/core/handle/handle_manager.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/mesh/mesh_handle.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <optional>
#include <vector>

namespace nxt::renderer {

/**
 * @brief GPU Mesh 하나와 그 draw 범위이다.
 *
 * @note GpuMesh가 이동 전용이므로 이 구조체도 이동 전용이다.
 */
struct GpuMeshEntry {
    GpuMesh mesh;
    MeshDrawRange draw;
};

/**
 * @brief 레지스트리가 소유한 GPU 메시 수와 device-local 바이트 수이다.
 *
 * clear() 뒤 두 값이 모두 0이면 GPU 버퍼 소유자가 남지 않았다는 뜻이다.
 */
struct MeshRegistryStats {
    std::size_t count{0};
    std::uint64_t gpuBytes{0};
};

/**
 * @brief GPU Mesh 핸들과 draw 범위를 소유한다.
 *
 * WorldObject는 핸들만 들고, 실제 버퍼와 범위는 이 레지스트리가 소유한다.
 * 핸들은 세대를 가지므로 해제 후 이전 핸들은 find()에서 null이 된다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 * @note 파괴는 GPU 사용이 끝난 뒤 device.waitIdle() 다음에 한다.
 */
class MeshRegistry {
public:
    MeshRegistry() = default;
    ~MeshRegistry() = default;

    MeshRegistry(const MeshRegistry&) = delete;
    MeshRegistry& operator=(const MeshRegistry&) = delete;

    /**
     * @brief GPU Mesh를 등록하고 핸들을 반환한다.
     *
     * 핸들 슬롯이 고갈되면 넘겨받은 mesh의 버퍼를 즉시 파괴하고 무효 핸들을
     * 반환한다. 소유권을 넘겼는데 조용히 버리면 GPU 버퍼가 새기 때문이다.
     *
     * @return 등록에 성공하면 유효 핸들, 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    MeshHandle add(const rhi::Device& device, GpuMesh mesh, MeshDrawRange draw);

    /// @brief 핸들이 가리키는 항목을 반환한다. 없으면 nullptr.
    [[nodiscard]]
    const GpuMeshEntry* find(MeshHandle handle) const noexcept;

    /// @brief 핸들이 가리키는 GPU Mesh를 해제하고 슬롯을 반납한다.
    bool remove(const rhi::Device& device, MeshHandle handle) noexcept;

    /**
     * @brief 핸들을 무효화하고 GPU Mesh를 파괴하지 않고 꺼내 반환한다.
     *
     * 신규 draw 참조를 즉시 차단한다. 실제 버퍼 파괴는 호출자가
     * ResourceDeletion으로 마지막 GPU 사용 뒤로 미룬다 (2-C4).
     *
     * @return 꺼낸 GPU Mesh. 핸들이 없거나 이미 detach됐으면 nullopt.
     */
    [[nodiscard]]
    std::optional<GpuMesh> detach(MeshHandle handle) noexcept;

    /**
     * @brief 모든 GPU Mesh를 해제한다.
     *
     * GPU가 더 이상 이 버퍼를 읽지 않는 시점에 부른다.
     */
    void clear(const rhi::Device& device) noexcept;

    /// @brief 현재 소유한 GPU 메시 수와 바이트 수를 반환한다.
    [[nodiscard]]
    MeshRegistryStats stats() const noexcept {
        return MeshRegistryStats{count_, gpuBytes_};
    }

private:
    /// @brief 세대 핸들을 발급·검증한다.
    handle::HandleManager<GpuMeshTag> handles_;

    /// @brief handle.index()와 같은 인덱스에 놓이는 항목이다.
    std::vector<std::optional<GpuMeshEntry>> entries_;

    /// @brief stats()가 돌려주는 보유량이다. add/remove/clear에서만 바뀐다.
    std::size_t count_{0};
    std::uint64_t gpuBytes_{0};
};

} // namespace nxt::renderer
