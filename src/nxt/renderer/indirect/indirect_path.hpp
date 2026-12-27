#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/indirect/indirect_buffer.hpp>

namespace nxt::renderer {

class FrameContext;
class MeshRegistry;

/// @brief 간접 경로의 버퍼·업로더·제출 뷰를 한데 묶은 통계이다.
struct IndirectPathStats {
    IndirectBufferStats drawBuffer{};
    IndirectBufferStats indexedDrawBuffer{};
    IndirectGpuUploadStats drawUpload{};
    IndirectGpuUploadStats indexedUpload{};
};

/**
 * @brief CPU 컬링 결과를 간접 draw 인수 버퍼와 GPU 미러로 옮기는 경로이다 (5-B2).
 *
 * 두 종류(비인덱스·인덱스)의 CPU 인수 배열과 GPU 업로더를 소유한다. record()가
 * const인 렌더러에서 프레임마다 갱신하므로 상태는 mutable이다.
 */
class IndirectDrawPath final {
public:
    IndirectDrawPath(const rhi::Device& device, bool enabled);
    ~IndirectDrawPath();

    IndirectDrawPath(const IndirectDrawPath&) = delete;
    IndirectDrawPath& operator=(const IndirectDrawPath&) = delete;
    IndirectDrawPath(IndirectDrawPath&&) = delete;
    IndirectDrawPath& operator=(IndirectDrawPath&&) = delete;

    /// @brief 이번 프레임 drawList에서 인수를 만들어 CPU/GPU 버퍼에 올린다.
    void prepare(const FrameContext& context, const MeshRegistry& meshes) const;

    /// @brief 이번 프레임 간접 경로를 실제로 기록할 수 있는지 반환한다.
    [[nodiscard]]
    bool ready() const noexcept {
        return ready_;
    }

    [[nodiscard]]
    IndirectGpuView drawView() const noexcept {
        return drawView_;
    }

    [[nodiscard]]
    IndirectGpuView indexedDrawView() const noexcept {
        return indexedDrawView_;
    }

    [[nodiscard]]
    const IndirectBuffer& drawBuffer() const noexcept {
        return drawBuffer_;
    }

    [[nodiscard]]
    const IndirectBuffer& indexedDrawBuffer() const noexcept {
        return indexedDrawBuffer_;
    }

    [[nodiscard]]
    IndirectPathStats stats() const noexcept;

    /// @brief 시작 시점의 간접 버퍼 계약 상태를 로그에 남긴다.
    void logStartup() const;

    /// @brief GPU 버퍼·CPU 슬롯 스토리지를 해제하고 통계를 로그한다. 여러 번 불러도 안전하다.
    void destroy() noexcept;

private:
    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};
    mutable IndirectBuffer drawBuffer_;
    mutable IndirectBuffer indexedDrawBuffer_;
    mutable IndirectBufferUploader drawUploader_;
    mutable IndirectBufferUploader indexedDrawUploader_;
    mutable IndirectGpuView drawView_{};
    mutable IndirectGpuView indexedDrawView_{};
    mutable bool ready_{false};
    mutable bool pathLogged_{false};
};

} // namespace nxt::renderer
