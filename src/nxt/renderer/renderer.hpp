#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/descriptor/bindless_heap.hpp>
#include <nxt/renderer/descriptor/material_set.hpp>
#include <nxt/renderer/draw_list.hpp>
#include <nxt/renderer/frame_context.hpp>
#include <nxt/renderer/graph/transient_pool.hpp>
#include <nxt/renderer/indirect_buffer.hpp>
#include <nxt/renderer/instance_upload.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <nxt/renderer/passes/copy_pass.hpp>
#include <nxt/renderer/passes/environment_pass.hpp>
#include <nxt/renderer/passes/scene_pass.hpp>
#include <nxt/renderer/passes/shadow_pass.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <nxt/renderer/world/world.hpp>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;
namespace jobs = ::nxt::core::jobs;

/**
 * @brief offscreen 색 부착물에 쓸 형식을 고른다.
 *
 * dzn은 B8G8R8A8_SRGB 일반 이미지를 render pass 색 부착물로 쓰면 디바이스를
 * 잃는다(docs/issues/0002). swapchain이 BGRA여도 offscreen은 같은 U/SRGB
 * 성질을 유지한 RGBA를 써서 그 형식을 피한다. swapchain이 이미 RGBA면 그대로 쓴다.
 */
[[nodiscard]]
constexpr rhi::Format offscreenColorFormatFor(rhi::Format swapchainFormat) noexcept {
    switch (swapchainFormat) {
        case rhi::Format::B8G8R8A8Srgb:
            return rhi::Format::R8G8B8A8Srgb;
        case rhi::Format::B8G8R8A8Unorm:
            return rhi::Format::R8G8B8A8Unorm;
        default:
            return swapchainFormat;
    }
}

/**
 * @brief 렌더러 생성 설정이다.
 *
 * 파이프라인은 부착물의 형식을 알아야 하므로 두 형식을 받는다. 값은
 * FrameContext::colorFormat · depthFormat과 같아야 하고, 다르면 검증 레이어가
 * draw 시점에 거부한다.
 */
struct RendererDesc {
    /// @brief 색 부착물의 형식. 보통 swapchain.format()이다.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식. FrameLoop::kDepthFormat이다.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief 깊이 테스트·쓰기를 켤지 여부. false면 draw 순서가 앞뒤를 정한다.
    bool depthEnabled{false};

    /// @brief 씬 색을 transient offscreen에 그리고 카피 패스로 swapchain에 옮기는
    ///        offscreen 경로를 쓸지 여부이다 (4-A4). 호출자는 swapchain이 transfer dst를
    ///        지원할 때만 켜야 한다.
    bool offscreenEnabled{false};

    /// @brief 인스턴스 업로드 슬롯을 미리 준비할지 여부이다 (4-D2).
    bool instancingEnabled{false};

    /// @brief set 1과 push constant를 bindless 배열 경로로 쓸지 여부이다 (5-A4).
    bool bindless{true};

    /// @brief 씬 패스 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 씬 패스 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> fragmentShader;

    /// @brief 인스턴스 드로우용 버텍스 단계 SPIR-V 워드 배열이다 (4-D3).
    std::span<const std::uint32_t> instancedVertexShader;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 버텍스 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureVertexShader;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 프래그먼트 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureFragmentShader;

    /// @brief bindless=false일 때 쓰는 per-texture 인스턴스 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureInstancedVertexShader;

    /// @brief 스카이 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyVertexShader;

    /// @brief 스카이 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyFragmentShader;

    /// @brief 그리드 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridVertexShader;

    /// @brief 그리드 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridFragmentShader;

    /// @brief 그림자 깊이 패스를 켤지 여부이다 (4-C1).
    bool shadowEnabled{false};

    /// @brief 그림자 맵 한 변의 픽셀 수이다 (4-C1).
    std::uint32_t shadowSize{2048u};

    /// @brief 그림자 3×3 PCF를 켤지 여부이다 (4-C2).
    bool shadowPcfEnabled{true};

    /// @brief 그림자 버텍스 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowVertexShader;

    /// @brief 그림자 프래그먼트 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowFragmentShader;
};

/**
 * @brief 한 프레임에 그릴 것을 조립해 encoder에 기록한다.
 *
 * 패스를 나열하고, 이번 프레임의 부착물에 맞춰 각 패스를 기록한다 (frame.md §3).
 * acquire · submit · present · 동기화는 모른다 — 그 순서는 engine의 프레임 루프가
 * 정하고, renderer는 "무엇을"만 정한다.
 *
 * Phase 1 1-A1은 World의 오브젝트를 씬 패스 하나로 그린다. Renderer는 World를
 * 소유하지 않고 매 프레임 참조로 받는다. 셰이더 · 파이프라인 · 정점 버퍼 같은
 * 씬 그리기에 대한 지식은 ScenePass가 소유한다.
 *
 * 1-B8은 컬링을 cull()로 분리해 Scheduler의 worker에 나눠 맡긴다. 기록은 여전히
 * 한 스레드가 한다.
 *
 * @note 수명을 가진 객체다. 디바이스와 Scheduler보다 나중에 만들어지고 둘보다 먼저
 *       파괴되어야 한다.
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다. cull()은
 *       내부에서 worker에 잡을 제출하지만 반환 전에 모두 기다리므로 호출자에게는
 *       단일 스레드 계약이 그대로다.
 */
class Renderer {
public:
    /// @brief 마지막 그래프 실행·기록 통계이다. frame 로그 끝에 붙인다.
    struct GraphStats {
        std::size_t passCount{0};
        /// @brief 계획된 배리어 단계 수이다. 실행 시 첨부 전이는 렌더 패스가 맡아 기록되지 않는다.
        std::size_t barrierCount{0};
        std::uint64_t transientBytes{0};
        /// @brief 이번 프레임에 재질(set 1 bindless 배열 또는 per-texture) set을 bind한 횟수이다 (4-B2, 5-A2).
        std::size_t materialBinds{0};
        /// @brief 이번 프레임에 씬 패스가 모든 descriptor set을 bind한 총 횟수이다 (5-A4).
        std::size_t descriptorBinds{0};
        /// @brief RHI draw 엔트리 수이다. drawMulti 번들은 1로 센다 (5-A3).
        std::size_t draws{0};
        /// @brief 실제 개별 draw 수이다. drawMulti 번들 안의 draw를 모두 센다 (5-A3).
        std::size_t subDraws{0};
        /// @brief 이번 프레임에 제출한 정점/인덱스 수(인스턴스 곱 포함)이다 (5-A3).
        std::uint64_t vertices{0};
        /// @brief 이번 프레임에 제출한 인스턴스 수이다 (5-A3).
        std::uint64_t instances{0};
        /// @brief 지금까지 기록한 descriptor 수이다 (4-B2, 5-A2). 프레임 공통 set과
        ///        bindless 텍스처·재질 배열 set 기록을 합친 값이며, 프레임 기록 중에는
        ///        재질 uniform 내용만 바꾸고 descriptor는 갱신하지 않는다.
        std::size_t descriptorUpdates{0};
        /// @brief 씬 패스가 만들어 둔 파이프라인 수이다 (4-B2).
        std::size_t pipelineCount{0};
        /// @brief 이번 프레임 기록 중에 만든 파이프라인 수이다. 계약상 0이다 (4-B2).
        std::size_t pipelineCreations{0};
        /// @brief 그림자 맵 한 변의 픽셀 수이다. 그림자 패스가 꺼져 있으면 0이다 (4-C4).
        std::uint32_t shadowResolution{0};
        /// @brief 그림자 맵이 차지하는 예상 GPU 메모리 바이트이다 (4-C4).
        std::uint64_t shadowMemoryBytes{0};
        /// @brief 이번 프레임에 만든 배치 수이다. 인스턴싱이 꺼져 있으면 0이다.
        std::size_t batches{0};
        /// @brief 배치당 인스턴스 수의 중앙값이다. 배치가 없으면 0이다.
        double instancesPerDraw{0.0};
        /// @brief 이번 프레임에 인스턴스 버퍼로 복사한 바이트이다 (4-D2).
        ///        인스턴싱이 꺼져 있거나 배치할 인스턴스가 없으면 0이다.
        std::uint64_t instanceUploadBytes{0};
        /// @brief 현재 살아 있는 인스턴스 슬롯 버퍼 수이다 (4-D2).
        std::size_t instanceBufferCount{0};
        /// @brief 현재 살아 있는 인스턴스 슬롯 버퍼의 총 바이트이다 (4-D2).
        std::uint64_t instanceBufferBytes{0};
        /// @brief 인스턴스 버퍼를 (재)할당한 누적 횟수이다 (4-D2).
        ///        워밍업 뒤에는 늘어나지 않아야 한다.
        std::uint64_t instanceAllocationCount{0};
        /// @brief bindless 힙이 지금까지 발급한 누적 할당 수이다 (5-A4).
        std::uint64_t bindlessAllocations{0};
        /// @brief bindless 힙이 프레임 중 풀을 재할당한 횟수이다 (5-A4). 0이어야 한다.
        std::uint64_t bindlessReallocations{0};
        /// @brief bindless 힙 메타데이터와 재질 uniform buffer가 차지하는 CPU 바이트이다 (5-A4).
        std::uint64_t bindlessMemoryBytes{0};
    };

    /**
     * @brief 패스를 만들고 그릴 준비를 한다.
     *
     * @param[in] device    패스와 텍스처 자원을 만들 디바이스.
     * @param[in] scheduler 컬링 잡을 실행할 스케줄러.
     * @param[in] desc      부착물 형식·깊이 여부·offscreen 여부·셰이더 묶음.
     */
    Renderer(const rhi::Device& device, jobs::Scheduler& scheduler, const RendererDesc& desc);

    /**
     * @brief 패스와 정점 버퍼를 해제한다.
     *
     * GPU가 아직 쓰고 있을 수 있으므로 device.waitIdle() 뒤에 부른다 (frame.md §9).
     */
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    Renderer(Renderer&&) = delete;
    Renderer& operator=(Renderer&&) = delete;

    /**
     * @brief 이번 프레임의 visible 목록을 worker에 나눠 만든다.
     *
     * World를 청크로 나눠 각 worker가 자기 청크만 훑고, 반환 전에 청크 순서대로
     * 합친다. 결과는 buildDrawList()의 순차 결과와 같다 — draw 순서는 월드 순서다.
     *
     * @param[in]  world          훑을 월드.
     * @param[in]  frustum        World 공간 오브젝트에 쓸 카메라 프러스텀.
     *                            Clip 공간 오브젝트는 내부에서 clipSpace()를 쓴다.
     * @param[in]  cullingEnabled false면 컬링을 건너뛰고 모든 오브젝트를 담는다.
     * @param[out] output         채울 목록. 먼저 비운다. capacity는 유지한다.
     *
     * @note scheduler의 소유 스레드에서만 부른다. 반환하면 모든 청크의 쓰기가
     *       끝나 있다.
     */
    void cull(const World& world, const math::Frustum& frustum, bool cullingEnabled, DrawList& output);

    /// @brief 마지막으로 실행한 그래프 통계를 반환한다.
    [[nodiscard]]
    GraphStats lastGraphStats() const noexcept;

    /**
     * @brief 이번 프레임의 visible 목록을 기록한다.
     *
     * 프레임 임시 상태에서 render pass 기술자를 만들고, context.drawList의
     * 오브젝트를 씬 패스에 넘긴다. 목록이 비어 있어도 clear는 한다 —
     * swapchain 이미지의 내용은 acquire할 때마다 보장되지 않는다 (frame.md §4).
     *
     * @param[in,out] encoder 기록 중인 command buffer의 창구.
     * @param[in]     context 이번 프레임의 부착물 · 크기 · visible 목록.
     * @param[in]     world   전체 오브젝트 수를 로그로 남기기 위한 렌더 월드.
     *
     * @return 이번 프레임에 기록한 씬 draw call 수이다. 인스턴싱이 켜져 있으면
     *         배치 수와 같다. context.drawList.size()와 다를 수 있다.
     */
    std::uint32_t record(rhi::CommandEncoder& encoder, const FrameContext& context, const World& world) const;

    /**
     * @brief CPU 메시를 업로드하고 이 렌더러의 레지스트리에 등록한다.
     *
     * 첫 프레임 전에 부른다. 반환된 핸들을 WorldObject::mesh에 넣어 그린다.
     *
     * @param[in] data 올릴 CPU 정점·인덱스 배열.
     * @return 등록된 GPU Mesh 핸들. 실패하면 무효 핸들.
     */
    [[nodiscard]]
    MeshHandle createMesh(const MeshUploadData& data);

    /**
     * @brief GPU Mesh를 해제한다.
     *
     * 이 메시를 참조하는 제출이 모두 끝난 뒤에 부른다.
     */
    void destroyMesh(MeshHandle handle) noexcept;

    /**
     * @brief 레지스트리가 소유한 GPU Mesh 수와 바이트이다.
     *
     * 씬 전환·종료 뒤 값이 기준선으로 돌아왔는지 검증하는 데 쓴다 (2-C5).
     */
    [[nodiscard]]
    MeshRegistryStats meshStats() const noexcept {
        return meshes_.stats();
    }

    /**
     * @brief CPU 이미지를 업로드하고 이 렌더러의 레지스트리에 등록한다.
     *
     * 밉 0을 staging에 올리고 GPU blit으로 나머지 밉을 만든 뒤 fence를 기다린다.
     * 반환된 핸들은 업로드가 완료된 뒤에만 유효하다.
     *
     * 업로드가 끝나면 image view를 bindless base color 텍스처 배열의 슬롯에 묶고
     * 등록한다. 반환 뒤 바로 그릴 수 있다.
     *
     * @param[in] data 올릴 밉 0 픽셀과 크기·형식.
     * @return 등록된 GPU Texture 핸들. 실패하면 무효 핸들.
     */
    [[nodiscard]]
    TextureHandle createTexture(const TextureUploadData& data);

    /**
     * @brief GPU 텍스처를 채우지 않고 핸들 슬롯만 예약한다.
     *
     * 비동기 텍스처 로딩에서 요청 즉시 WorldObject에 넣을 핸들이 필요하다.
     * 예약된 핸들은 find()에서 nullptr이므로, 채워지기 전까지 ScenePass가
     * 1x1 흰색 fallback으로 그린다.
     *
     * @return 예약된 핸들. 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    TextureHandle reserveTexture();

    /**
     * @brief 예약된 핸들에 업로드된 GPU 텍스처를 채운다.
     *
     * 업로드가 실패하거나 예약이 stale이면 예약 슬롯을 정리하고 false를
     * 반환한다. 이 경우 호출자는 destroyTexture()를 다시 부르지 않는다.
     *
     * @param[in] handle reserveTexture()가 돌려준 핸들.
     * @param[in] data   올릴 밉 0 픽셀과 크기·형식.
     * @return 채웠으면 true, 실패하면 false.
     */
    [[nodiscard]]
    bool fillTexture(TextureHandle handle, const TextureUploadData& data);

    /**
     * @brief GPU Texture를 해제한다.
     *
     * 이 텍스처를 참조하는 제출이 모두 끝난 뒤에 부른다.
     */
    void destroyTexture(TextureHandle handle) noexcept;

    /**
     * @brief 레지스트리가 소유·예약한 GPU Texture 수와 바이트이다.
     *
     * 씬 전환·종료 뒤 예약 슬롯까지 기준선으로 돌아왔는지 검증하는 데 쓴다 (2-C5).
     */
    [[nodiscard]]
    TextureRegistryStats textureStats() const noexcept {
        return textures_.stats();
    }

    /**
     * @brief bindless 힙의 종류별 용량·할당·최대 사용량이다 (5-A1, 5-A2).
     *
     * 5-A2의 고정 크기 descriptor 배열은 descriptorIndexing 없이 동작하므로
     * 텍스처·재질 배열 슬롯 수로 힙을 활성화한다. 시작 직후에는 fallback
     * 텍스처 1개와 fallback 재질 1개가 할당되어 totalAllocated가 2 이상이다.
     */
    [[nodiscard]]
    BindlessHeapStats bindlessStats() const noexcept {
        return bindlessHeap_.stats();
    }

    /**
     * @brief bindless 힙 계약을 직접 검사할 때 쓰는 읽기 전용 접근이다 (5-A1).
     */
    [[nodiscard]]
    const BindlessHeap& bindlessHeap() const noexcept {
        return bindlessHeap_;
    }

    /// @brief 비인덱스 간접 draw 인수 버퍼 계약이다.
    [[nodiscard]]
    const IndirectBuffer& indirectDrawBuffer() const noexcept {
        return indirectDrawBuffer_;
    }

    /// @brief 인덱스 간접 draw 인수 버퍼 계약이다.
    [[nodiscard]]
    const IndirectBuffer& indirectIndexedDrawBuffer() const noexcept {
        return indirectIndexedDrawBuffer_;
    }

    /// @brief bindless 모드가 켜져 있는지 반환한다 (5-A4).
    [[nodiscard]]
    bool bindlessEnabled() const noexcept {
        return bindless_;
    }

    /**
     * @brief 지연 파괴 목록을 주입한다. 프레임 루프 생성 뒤에 부른다.
     *
     * null이면 destroy*Deferred()는 즉시 파괴로 폴백한다.
     */
    void setResourceDeletion(rhi::ResourceDeletion* deletion) noexcept {
        deletion_ = deletion;
    }

    /**
     * @brief GPU Mesh를 마지막 사용 프레임 뒤로 미뤄 파괴한다.
     *
     * @param[in] handle     Renderer가 발급한 GPU Mesh 핸들.
     * @param[in] frameIndex 마지막으로 이 자원을 쓴 프레임 레인 인덱스.
     *                       nullopt이거나 deletion_가 없으면 즉시 파괴한다.
     */
    void destroyMeshDeferred(MeshHandle handle, std::optional<std::uint32_t> frameIndex) noexcept;

    /**
     * @brief GPU Texture를 마지막 사용 프레임 뒤로 미뤄 파괴한다.
     *
     * @param[in] handle     Renderer가 발급한 GPU Texture 핸들.
     * @param[in] frameIndex 마지막으로 이 자원을 쓴 프레임 레인 인덱스.
     */
    void destroyTextureDeferred(TextureHandle handle, std::optional<std::uint32_t> frameIndex) noexcept;

private:
    /// @brief 텍스처 없는 오브젝트의 바인딩을 채울 1x1 흰색 텍스처를 만든다.
    void createWhiteTexture();

    /// @brief 한 프레임 그래프 선언과 컴파일의 결과이다.
    struct GraphBuildResult {
        /// @brief 가져온 swapchain 색 자원이다.
        ResourceRef swapchainColor{};

        /// @brief 가져온 깊이 자원이다.
        ResourceRef depthResource{};

        /// @brief 가져온 그림자 맵 자원이다. 그림자 패스가 꺼져 있으면 무효 참조이다.
        ResourceRef shadowMapResource{};

        /// @brief 컴파일 결과이다. 자원을 가져오지 못하면 거부 상태로 둔다.
        CompileResult compiled{};

        /// @brief 선언·컴파일에서 센 통계이다.
        GraphStats stats{};
    };

    /**
     * @brief 이번 프레임의 자원을 가져오고 패스를 선언한 뒤 컴파일한다.
     *
     * 패스 순서는 shadow → sky → scene → grid → copy이다. 그림자 패스는
     * 그림자 맵을 깊이로 쓰고, 씬 패스는 그 맵을 sampled로 읽는다 (4-C3).
     * 스카이는 비우고, 씬은 스카이 결과를 이어받아(Load) 그리고, 그리드는
     * 씬 깊이를 검사해 덮는다.
     */
    [[nodiscard]]
    GraphBuildResult buildGraph(RenderGraph& graph, const FrameContext& context, const World& world,
                                const ShadowMatrix& shadowMatrix, bool useOffscreen) const;

    /// @brief 컴파일 통계와 패스 순서를 채우고, 순서가 바뀐 경우에만 로그를 남긴다.
    void logGraphStats(const RenderGraph& graph, const CompileResult& compiled, GraphStats& stats) const;

    /// @brief 그림자 샘플링 descriptor layout·pool·set과 fallback 자원을 만든다.
    void createShadowDescriptors();

    /// @brief 현재 모드에 맞는 ScenePass 자원 묶음을 만든다 (5-A4).
    [[nodiscard]]
    ScenePassResources makeScenePassResources(std::size_t frameSlot) const;

    /// @brief 컬링 잡을 제출할 스케줄러이다. 이 객체보다 오래 산다.
    jobs::Scheduler& scheduler_;

    /// @brief bindless 모드 여부이다 (5-A4). false면 per-texture descriptor 경로를 쓴다.
    bool bindless_{true};

    /// @brief bindless descriptor 인덱스 풀이다 (5-A1, 5-A2). 고정 배열 슬롯 수로 활성화한다.
    BindlessHeap bindlessHeap_;

    /// @brief 비인덱스 간접 draw 인수 슬롯 버퍼이다. 5-B2의 const record()에서 기록하므로 mutable이다.
    mutable IndirectBuffer indirectDrawBuffer_;

    /// @brief 인덱스 간접 draw 인수 슬롯 버퍼이다.
    mutable IndirectBuffer indirectIndexedDrawBuffer_;

    /// @brief 청크별 visible 목록이다. 프레임 사이에 재사용해 할당을 줄인다.
    std::vector<DrawListChunk> chunkLists_;

    /// @brief 모든 base color 텍스처가 공유하는 sampler이다. bindless 세트보다 오래 산다.
    rhi::Sampler baseColorSampler_;

    /// @brief bindless=false일 때 쓰는 per-texture descriptor set layout과 pool이다 (5-A4).
    rhi::DescriptorSetLayout perTextureSetLayout_{};
    rhi::DescriptorPool perTexturePool_{};

    /// @brief set 1 bindless descriptor 배열과 재질 uniform 배열이다 (5-A2).
    ///        record()가 const라 재질 uniform을 채우기 위해 mutable이다.
    ///        bindless=false면 nullptr이다.
    mutable std::unique_ptr<BindlessMaterialSet> bindlessMaterialSet_;

    /// @brief 그림자 샘플링 descriptor set 2의 layout이다. ScenePass가 pipeline layout에 넣는다.
    rhi::DescriptorSetLayout shadowParamsLayout_{};

    /// @brief 그림자 샘플링 descriptor set 2를 발급하는 pool이다.
    rhi::DescriptorPool shadowParamsPool_{};

    /// @brief 레인 슬롯별 그림자 샘플링 uniform buffer이다.
    std::array<rhi::BufferAllocation, kFrameUniformSlots> shadowParamsBuffers_{};

    /// @brief 레인 슬롯별 그림자 샘플링 descriptor set이다.
    std::array<rhi::DescriptorSet, kFrameUniformSlots> shadowParamsSets_{};

    /// @brief 슬롯별 상시 매핑 주소이다. 생성 때 매핑하고 소멸 때 푼다.
    std::array<void*, kFrameUniformSlots> shadowParamsMapped_{};

    /// @brief 그림자 비활성화 시 샘플링 binding을 채우는 1x1 깊이 이미지이다.
    rhi::ImageAllocation fallbackDepthImage_{};

    /// @brief fallback 깊이 이미지의 깊이 측면 view이다.
    rhi::ImageView fallbackDepthView_{};

    /// @brief fallback 깊이 이미지를 읽는 비교 샘플러이다.
    rhi::Sampler fallbackSampler_{};

    /// @brief fallback 깊이 이미지를 ShaderReadOnlyOptimal로 이미 옮겼는지 여부이다.
    mutable bool fallbackDepthReadable_{false};

    /// @brief 메시를 그리는 패스이다. 셰이더 · 파이프라인 · 정점 버퍼를 소유한다.
    ///        그림자 layout이 만들어진 뒤 생성하므로 생성자 본문에서 할당한다.
    std::unique_ptr<ScenePass> pass_;

    /// @brief 하늘과 그리드를 그리는 환경 패스이다 (4-A5). 파이프라인만 소유한다.
    EnvironmentPass envPass_;

    /// @brief 방향광 그림자 맵과 깊이 전용 패스이다.
    ShadowPass shadowPass_;

    /// @brief offscreen 색을 swapchain 이미지로 옮기는 카피 패스이다 (4-A4).
    CopyPass copyPass_;

    /// @brief 마지막으로 기록한 오브젝트 수이다. 같은 수를 매 프레임 로그하지 않으려고 둔다.
    mutable std::size_t recordedObjectCount_ = 0;

    /// @brief 마지막으로 기록한 visible 수이다. 같은 수를 매 프레임 로그하지 않으려고 둔다.
    mutable std::size_t recordedVisibleCount_ = 0;

    /// @brief 마지막으로 로그한 그래프 패스 순서이다. 패스 구성이 바뀔 때만 로그한다.
    mutable std::string lastGraphOrder_{};

    /// @brief offscreen 색 부착물의 형식이다. dzn BGRA 회피를 위해 swapchain과 다를 수 있다.
    rhi::Format offscreenColorFormat_{rhi::Format::Undefined};

    /// @brief 씬을 transient offscreen에 그리고 swapchain으로 복사하는 경로를 쓸지 여부이다.
    ///        지원하지 않는 surface에서는 만들 때부터 끈다.
    bool offscreen_{false};

    /// @brief 버퍼를 만들고 메시를 해제할 디바이스이다. 이 객체보다 오래 산다.
    const rhi::Device& device_;

    /// @brief 프레임 슬롯별 persistent mapped 인스턴스 버퍼 링이다 (4-D2).
    ///        record()가 const라 mutable이다.
    mutable InstanceUploader instanceUploader_;

    /// @brief transient 풀이다. record()가 const라 꺼내고 돌려주는 상태는 mutable이다.
    mutable TransientPool transientPool_;

    /// @brief 마지막 그래프 실행 통계이다. record()가 const라 mutable이다.
    mutable GraphStats lastGraphStats_{};

    /// @brief 마지막 프레임에 올린 인스턴스 데이터의 뷰이다 (4-D2).
    mutable InstanceUploadView lastInstanceUpload_{};

    /// @brief staging → device-local 복사를 수행한다.
    MeshUploader uploader_;

    /// @brief GPU Mesh 핸들과 draw 범위를 소유한다.
    MeshRegistry meshes_;

    /// @brief staging → device-local image 복사와 mipmap 생성을 수행한다.
    std::unique_ptr<TextureUploader> textureUploader_;

    /// @brief GPU Texture 핸들과 image·view를 소유한다.
    TextureRegistry textures_;

    /// @brief 텍스처 없는 오브젝트가 쓰는 fallback 슬롯을 채우는 1x1 흰색 텍스처이다.
    TextureHandle whiteTexture_{};

    /// @brief 지연 파괴 목록이다. 소유하지 않으며 FrameLoop보다 오래 살지 않는다.
    rhi::ResourceDeletion* deletion_{nullptr};
};

} // namespace nxt::renderer
