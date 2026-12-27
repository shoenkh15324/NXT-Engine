#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <optional>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

class AsyncUploadQueue;

/**
 * @brief 2-A가 GPU로 올리는 CPU 정점의 바이트 크기이다.
 *
 * assets::CpuVertex는 position(float3) + texCoord(float2) + normal(float3)이므로
 * 32바이트다. 2-A4는 position만, 2-B는 UV를, 4-B1은 normal을 읽는다.
 */
inline constexpr std::uint32_t kCpuVertexStride = 32;

/**
 * @brief GPU로 올릴 CPU 정점·인덱스 배열이다.
 *
 * assets에 의존하지 않도록 CpuMesh 대신 이 뷰를 받는다. 변환은 호출자가 한다.
 */
struct MeshUploadData {
    /// @brief 정점 배열의 바이트이다.
    std::span<const std::byte> vertices;

    /// @brief 정점 하나의 바이트 크기이다.
    std::uint32_t vertexStride = 0;

    /// @brief 인덱스 배열이다. 비어 있으면 비인덱스 draw로 그린다.
    std::span<const std::uint32_t> indices;
};

/// @brief 업로드 계획을 세울 때 발견한 오류이다.
enum class MeshUploadError : std::uint8_t {
    /// @brief 성공이다.
    None = 0,
    /// @brief 정점이 하나도 없다.
    EmptyVertices,
    /// @brief stride가 0이거나 4바이트 배수가 아니다.
    InvalidStride,
    /// @brief 정점 바이트 수가 stride의 배수가 아니다.
    VertexSizeMismatch,
    /// @brief 크기 계산이 64비트를 넘는다.
    SizeOverflow,
    /// @brief 한 번에 올릴 수 있는 바이트 상한을 넘는다.
    ByteLimitExceeded,
};
/// @brief 계산된 업로드 크기와 오프셋이다.
struct MeshUploadLayout {
    /// @brief 정점 영역의 바이트 수이다.
    std::uint64_t vertexBytes = 0;

    /// @brief 인덱스 영역의 바이트 수이다.
    std::uint64_t indexBytes = 0;

    /// @brief staging 안에서 인덱스가 시작하는 바이트 오프셋이다.
    std::uint64_t indexOffset = 0;

    /// @brief staging 전체 바이트 수이다.
    std::uint64_t stagingBytes = 0;

    /// @brief 정점 개수이다.
    std::uint32_t vertexCount = 0;

    /// @brief 인덱스 개수이다.
    std::uint32_t indexCount = 0;

    /// @brief 인덱스 버퍼를 만들지 여부이다.
    bool indexed = false;
};

/// @brief 업로드 계획의 결과이다.
struct MeshUploadPlan {
    /// @brief 오류 코드이다.
    MeshUploadError error = MeshUploadError::None;

    /// @brief 성공했을 때의 레이아웃이다.
    MeshUploadLayout layout;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == MeshUploadError::None;
    }
};

/**
 * @brief 업로드 크기·오프셋을 계산하고 예산을 검사한다.
 *
 * GPU를 건드리지 않으므로 단위 테스트에서 그대로 검증할 수 있다.
 *
 * @param[in] data      올릴 데이터.
 * @param[in] byteLimit 한 번에 올릴 수 있는 최대 바이트.
 * @return 계산 결과. 실패하면 error가 None이 아니다.
 */
[[nodiscard]]
MeshUploadPlan planMeshUpload(const MeshUploadData& data, std::uint64_t byteLimit);

/// @brief 2-A1 업로드 예산 중 이 업로드가 직접 쓰는 값이다.
struct UploadLimits {
    /// @brief 한 번의 업로드에서 staging -> GPU로 복사하는 최대 바이트이다.
    std::uint64_t bytesPerUpload = 16ull * 1024ull * 1024ull;

    /// @brief 한 프레임에 게시하는 최대 메시 수이다.
    std::uint32_t uploadsPerFrame = 4u;

    /// @brief fence 완료를 기다리는 최대 업로드 수이다.
    std::uint32_t inFlightUploads = 4u;
};

/**
 * @brief device-local 정점·인덱스 버퍼를 가진 GPU 메시이다.
 *
 * @note 복사하면 핸들이 중복 소유된다. 복사를 금지하고 이동만 허용한다.
 * @note 소멸자가 buffer를 해제하지 않는다. GPU 사용이 끝난 뒤 destroy()를
 *       명시적으로 부른다.
 */
struct GpuMesh {
    GpuMesh() = default;
    ~GpuMesh() = default;

    GpuMesh(const GpuMesh&) = delete;
    GpuMesh& operator=(const GpuMesh&) = delete;
    GpuMesh(GpuMesh&&) = default;
    GpuMesh& operator=(GpuMesh&&) = default;

    [[nodiscard]]
    bool valid() const noexcept {
        return vertexBuffer.buffer.valid() && (vertexCount > 0);
    }

    [[nodiscard]]
    bool indexed() const noexcept {
        return indexCount > 0;
    }

    /**
     * @brief 정점·인덱스 버퍼를 해제한다.
     *
     * GPU가 이 메시를 읽는 제출이 모두 끝난 뒤에 부른다.
     */
    void destroy(const rhi::Device& device) noexcept;

    rhi::BufferAllocation vertexBuffer;

    /// @brief 비인덱스 메시면 buffer가 invalid이다.
    rhi::BufferAllocation indexBuffer;

    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t vertexStride = 0;

    /// @brief device-local 버퍼가 차지하는 바이트 수이다. 소유량 로그·검증에 쓴다.
    std::uint64_t vertexBytes = 0;
    std::uint64_t indexBytes = 0;
};

/**
 * @brief staging -> device-local 복사를 수행하는 업로더이다.
 *
 * 비동기 업로드 큐가 있으면 command를 열린 배치에 기록하고 반환한다.
 * 없으면 fence를 기다리는 기존 동기 경로를 쓴다.
 *
 * @note Thread safety: thread-safe하지 않는다. 렌더 스레드 하나에서만 쓴다.
 */
class MeshUploader {
public:
    /**
     * @param[in] device      버퍼를 만들 디바이스. 이 객체보다 오래 산다.
     * @param[in] limits      업로드 예산.
     * @param[in] uploadQueue 비동기 업로드 큐이다. null이면 동기 경로를 쓴다 (5-C2).
     */
    explicit MeshUploader(const rhi::Device& device, UploadLimits limits = {}, AsyncUploadQueue* uploadQueue = nullptr);

    ~MeshUploader();

    MeshUploader(const MeshUploader&) = delete;
    MeshUploader& operator=(const MeshUploader&) = delete;

    /**
     * @brief staging에 데이터를 채우고 GPU로 복사한다.
     *
     * uploadQueue가 있으면 command를 열린 업로드 배치에 기록하고 즉시 반환한다.
     * 없으면 fence를 기다리는 동기 경로를 쓴다.
     *
     * @return 성공하면 GPU 메시. 예산·레이아웃이 맞지 않으면 nullopt.
     */
    [[nodiscard]]
    std::optional<GpuMesh> upload(const MeshUploadData& data);

private:
    /// @brief 한 번의 메시 업로드가 소유하는 버퍼 묶음이다.
    struct Buffers {
        rhi::BufferAllocation vertex{};
        rhi::BufferAllocation index{};
        rhi::BufferAllocation staging{};
    };

    [[nodiscard]]
    Buffers createBuffers(const MeshUploadLayout& layout) const;

    void fillStaging(const MeshUploadLayout& layout, const MeshUploadData& data,
                     const rhi::BufferAllocation& staging) const;

    void destroyBuffers(Buffers& buffers) const noexcept;

    void recordCopies(rhi::CommandEncoder& encoder, const Buffers& buffers, const MeshUploadLayout& layout) const;

    void recordBarriers(rhi::CommandEncoder& encoder, const Buffers& buffers, const MeshUploadLayout& layout,
                        rhi::PipelineStage destinationStage, rhi::Access vertexAccess, rhi::Access indexAccess) const;

    [[nodiscard]]
    bool enqueueAsync(Buffers& buffers, const MeshUploadLayout& layout);

    void runSync(Buffers& buffers, const MeshUploadLayout& layout);

    [[nodiscard]]
    static GpuMesh makeGpuMesh(const Buffers& buffers, const MeshUploadLayout& layout,
                               std::uint32_t vertexStride) noexcept;

    const rhi::Device& device_;
    UploadLimits limits_;
    AsyncUploadQueue* uploadQueue_{nullptr};
};

} // namespace nxt::renderer
