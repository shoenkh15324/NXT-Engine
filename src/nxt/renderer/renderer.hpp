#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/compute/compute_queue.hpp>
#include <nxt/renderer/descriptor/bindless_heap.hpp>
#include <nxt/renderer/descriptor/material_set.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/graph/transient_pool.hpp>
#include <nxt/renderer/ibl/ibl_probe.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/indirect/indirect_path.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <nxt/renderer/passes/copy_pass.hpp>
#include <nxt/renderer/passes/environment/environment_pass.hpp>
#include <nxt/renderer/passes/particle/particle_volume_pass.hpp>
#include <nxt/renderer/passes/particle/particle_volume_render_pass.hpp>
#include <nxt/renderer/passes/postprocess/compute_pass.hpp>
#include <nxt/renderer/passes/postprocess/post_process_pass.hpp>
#include <nxt/renderer/passes/scene/scene_pass.hpp>
#include <nxt/renderer/passes/shadow/shadow_pass.hpp>
#include <nxt/renderer/passes/volumetric/volume_transfer_function.hpp>
#include <nxt/renderer/passes/ui/ui_pass.hpp>
#include <nxt/renderer/passes/volumetric/volumetric_ray_march_pass.hpp>
#include <nxt/renderer/renderer_desc.hpp>
#include <nxt/renderer/renderer_stats.hpp>
#include <nxt/renderer/scene/draw_list.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <nxt/renderer/texture/volume_texture.hpp>
#include <nxt/renderer/upload/instance_upload.hpp>
#include <nxt/renderer/upload/upload_queue.hpp>
#include <nxt/renderer/world/world.hpp>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;
namespace jobs = ::nxt::core::jobs;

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
    using GraphStats = RendererGraphStats;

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
     * @brief 대기 중인 업로드 배치를 업로드 큐에 제출하고 이번 프레임 통계를 반환한다 (5-C2).
     *
     * FrameLoop이 그래픽스 프레임 기록 직전에 호출한다. 업로드가 있으면
     * signalSemaphore를 신호하는 배치를 제출하고, 그래픽스 제출은 반환된
     * 세마포어를 기다린다.
     *
     * @param[in] signalSemaphore 이번 프레임 업로드 완료를 신호할 세마포어.
     * @return 이번 프레임의 업로드 지표.
     */
    [[nodiscard]]
    UploadFrameStats flushUploads(const rhi::Semaphore& signalSemaphore);

    /**
     * @brief 기록된 compute 패스를 제출하고 이번 프레임 통계를 반환한다 (5-C3).
     *
     * FrameLoop가 그래픽스 command buffer 기록 뒤, 그래픽스 submit 전에 호출한다.
     * 반환된 waitSemaphore가 있는 경우 그래픽스 submit이 computeWaitSemaphore로 기다린다.
     */
    [[nodiscard]]
    ComputeFrameStats flushCompute(const rhi::Semaphore& signalSemaphore);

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

    // --- 6-C2: 데이터셋 볼륨 업로드 ---

    /// @brief 활성 볼륨 텍스처가 받을 전체 업로드 바이트이다. 비활성이면 0이다.
    [[nodiscard]]
    std::uint64_t volumeUploadBytes() const noexcept;

    /// @brief 활성 볼륨 텍스처의 한 변 복셀 수이다.
    [[nodiscard]]
    std::uint32_t volumeTextureSize() const noexcept;

    /**
     * @brief 새 볼륨 데이터 업로드를 시작한다. 기존 활성 볼륨은 유지한다.
     *
     * totalBytes는 volumeUploadBytes()와 같아야 한다.
     */
    [[nodiscard]]
    bool beginVolumeUpload(std::uint64_t totalBytes);

    /**
     * @brief 업로드 조각을 받아 스테이징에 쓰고, 마지막 조각이면 교체까지 완료한다.
     *
     * 마지막 조각에서 복사·검증·원자적 교체와 레이 마칭 descriptor 재바인딩을
     * 수행한다. 실패하면 새 자원만 정리하고 기존 볼륨을 유지한다.
     */
    [[nodiscard]]
    VolumeUploadResult appendVolumeUpload(std::span<const std::byte> bytes);

    /// @brief 진행 중인 볼륨 업로드를 취소하고 스테이징 자원을 해제한다.
    void cancelVolumeUpload() noexcept;

    /// @brief 레이 마칭 스텝 수를 다음 프레임부터 반영한다 (6-C5 Live 파라미터).
    void setVolumeRayMarchSteps(std::uint32_t steps) noexcept;

    // --- 6-C3: 전송 함수 LUT 예산 업로드 ---

    /// @brief 활성 전송 함수 LUT가 받을 전체 업로드 바이트이다 (256×1 RGBA32F = 4096).
    [[nodiscard]]
    std::uint64_t transferFunctionUploadBytes() const noexcept;

    /// @brief 새 전송 함수 LUT 업로드를 시작한다. 기존 활성 LUT는 유지한다.
    [[nodiscard]]
    bool beginTransferFunctionUpload(std::uint64_t totalBytes);

    /**
     * @brief LUT 업로드 조각을 받아 스테이징에 쓰고, 마지막 조각이면 교체까지 완료한다.
     *
     * 마지막 조각에서 GPU 유휴를 기다린 뒤 LUT 이미지를 원자적으로 덮어쓴다.
     */
    [[nodiscard]]
    TransferFunctionUploadResult appendTransferFunctionUpload(std::span<const std::byte> bytes);

    /// @brief 진행 중인 LUT 업로드를 취소하고 스테이징 자원을 해제한다.
    void cancelTransferFunctionUpload() noexcept;

    /// @brief UI 폰트 아틀라스를 업로드한다 (7-A0).
    [[nodiscard]]
    bool setUiFontAtlas(const ui::UiFontAtlas& atlas);

    /// @brief UI 패스가 활성 상태인지 반환한다 (7-A0).
    [[nodiscard]]
    bool uiEnabled() const noexcept {
        return uiPass_.enabled();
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
        return indirectPath_.drawBuffer();
    }

    /// @brief 인덱스 간접 draw 인수 버퍼 계약이다.
    [[nodiscard]]
    const IndirectBuffer& indirectIndexedDrawBuffer() const noexcept {
        return indirectPath_.indexedDrawBuffer();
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

    /// @brief bindless/per-texture 설정에 맞는 TextureUploader와 업로드 큐 연결을 준비한다.
    void createTextureUploadPath(const RendererDesc& desc);

    /// @brief 시작 시점의 bindless·간접·업로드 큐 상태를 로그로 남긴다.
    void logStartupState(const RendererDesc& desc);

    /// @brief 설정에 맞게 인스턴스 업로드 슬롯을 미리 예약한다.
    void reserveFrameResources(const RendererDesc& desc);

    /// @brief 설정에 맞는 ScenePass를 만든다.
    void createScenePass(const RendererDesc& desc);

    /// @brief 한 프레임 그래프 선언과 컴파일의 결과이다.
    struct GraphBuildResult {
        /// @brief 가져온 swapchain 색 자원이다.
        ResourceRef swapchainColor{};

        /// @brief 가져온 깊이 자원이다.
        ResourceRef depthResource{};

        /// @brief 가져온 그림자 맵 자원이다. 그림자 패스가 꺼져 있으면 무효 참조이다.
        ResourceRef shadowMapResource{};

        /// @brief 가져온 compute 후처리 gain 리소스이다 (5-C3).
        ResourceRef computeOutputResource{};

        /// @brief 가져온 볼륨 밀도 이미지 자원이다. compute 패스가 꺼져 있으면 무효 참조이다.
        ResourceRef volumeDensityResource{};

        /// @brief 가져온 정적 볼륨 텍스처 자원이다 (6-B2). 레이 마칭 패스가 꺼져 있으면 무효 참조이다.
        ResourceRef volumeTextureResource{};

        /// @brief 가져온 IBL irradiance 큐브맵 자원이다 (5-D3). IBL이 없으면 무효이다.
        ResourceRef iblIrradiance{};

        /// @brief 가져온 IBL pre-filtered 큐브맵 자원이다 (5-D3). IBL이 없으면 무효이다.
        ResourceRef iblPrefiltered{};

        /// @brief 가져온 IBL BRDF LUT 자원이다 (5-D3). IBL이 없으면 무효이다.
        ResourceRef iblBrdfLut{};

        /// @brief 이번 프레임 그래프가 GPU IBL 생성 패스를 선언했는지 여부이다 (5-D3).
        bool iblGenerationPending{false};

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
    ScenePassResources makeScenePassResources(std::size_t frameSlot, const FrameContext& context) const;

    // --- 생성 의존성과 불변 모드 ---

    /// @brief 컬링 잡을 제출할 스케줄러이다. 이 객체보다 오래 산다.
    jobs::Scheduler& scheduler_;

    /// @brief 버퍼를 만들고 메시를 해제할 디바이스이다. 이 객체보다 오래 산다.
    const rhi::Device& device_;

    /// @brief bindless 모드 여부이다 (5-A4). false면 per-texture descriptor 경로를 쓴다.
    bool bindless_{true};

    /// @brief 씬 중간 색 형식이다. 후처리 on이면 HDR RGBA32F, 아니면 offscreen LDR 형식이다.
    rhi::Format sceneColorFormat_{rhi::Format::Undefined};

    /// @brief 씬을 transient offscreen에 그리고 swapchain으로 복사하는 경로를 쓸지 여부이다.
    ///        지원하지 않는 surface에서는 만들 때부터 끈다.
    bool offscreen_{false};

    /// @brief 지연 파괴 목록이다. 소유하지 않으며 FrameLoop보다 오래 살지 않는다.
    rhi::ResourceDeletion* deletion_{nullptr};

    // --- 간접 draw 경로 (5-B2) ---

    /// @brief 간접 인수 CPU 버퍼·GPU 업로더·제출 뷰이다. record()가 const라 mutable 상태를 가진다.
    IndirectDrawPath indirectPath_;

    /// @brief GPU draw 인수 작성·검증 compute 경로이다. record()가 const라 mutable 상태를 가진다.
    IndirectGpuWriter indirectGpuWriter_;

    // --- bindless / per-texture descriptor 자원 (5-A2, 5-A4) ---

    /// @brief bindless descriptor 인덱스 풀이다 (5-A1, 5-A2). 고정 배열 슬롯 수로 활성화한다.
    BindlessHeap bindlessHeap_;

    /// @brief 모든 base color 텍스처가 공유하는 sampler이다. bindless 세트보다 오래 산다.
    rhi::Sampler baseColorSampler_;

    /// @brief bindless=false일 때 쓰는 per-texture descriptor set layout과 pool이다 (5-A4).
    rhi::DescriptorSetLayout perTextureSetLayout_{};
    rhi::DescriptorPool perTexturePool_{};

    /// @brief set 1 bindless descriptor 배열과 재질 uniform 배열이다 (5-A2).
    ///        record()가 const라 재질 uniform을 채우기 위해 mutable이다.
    ///        bindless=false면 nullptr이다.
    mutable std::unique_ptr<BindlessMaterialSet> bindlessMaterialSet_;

    // --- 그림자 샘플링 자원 (4-C2) ---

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

    // --- 패스 ---

    /// @brief IBL 환경 큐브맵·BRDF LUT와 set 5/스카이 descriptor를 소유한다 (5-D1).
    ///        ScenePass·EnvironmentPass pipeline layout보다 오래 살아야 한다.
    IBLProbe iblProbe_;

    /// @brief HDR bloom·tonemap 후처리 파이프라인과 descriptor를 소유한다 (5-D4).
    PostProcessPass postProcessPass_;

    /// @brief 중립 UI draw 데이터를 소비하는 패스이다 (7-A0).
    mutable UiPass uiPass_;

    /// @brief 메시를 그리는 패스이다. 셰이더 · 파이프라인 · 정점 버퍼를 소유한다.
    ///        그림자 layout이 만들어진 뒤 생성하므로 생성자 본문에서 할당한다.
    std::unique_ptr<ScenePass> pass_;

    /// @brief 하늘과 그리드를 그리는 환경 패스이다 (4-A5). 파이프라인만 소유한다.
    EnvironmentPass envPass_;

    /// @brief 방향광 그림자 맵과 깊이 전용 패스이다.
    ShadowPass shadowPass_;

    /// @brief offscreen 색을 swapchain 이미지로 옮기는 카피 패스이다 (4-A4).
    CopyPass copyPass_;

    /// @brief compute 후처리 패스 리소스 소유자 (5-C3).
    ComputePass computePass_;

    /// @brief 입자 및 볼륨 갱신 compute 패스 리소스 소유자.
    ParticleVolumePass particleVolumePass_;

    /// @brief compute가 갱신한 입자·볼륨을 소비하는 그래픽스 패스이다 (6-A2).
    ParticleVolumeRenderPass particleVolumeRenderPass_;

    /// @brief 정적 3D 볼륨 텍스처(이미지·뷰·샘플러)와 생성 시 샘플링 검증을 소유한다 (6-B1).
    VolumeTexture volumeTexture_;

    /// @brief 볼륨 전송 함수 LUT 아틀라스(이미지·뷰·샘플러)를 소유한다 (6-B3).
    ///        모든 프리셋 행을 생성 때 한 번 올린다. 실행 중 전환은 push constant 행 선택이다.
    VolumeTransferFunction volumeTransferFunction_;

    /// @brief 정적 볼륨 텍스처를 레이 마칭으로 시각화하는 패스이다 (6-B2).
    ///        volumeTexture_·volumeTransferFunction_의 뷰·샘플러를 생성 시 descriptor에 묶는다.
    VolumetricRayMarchPass volumetricRayMarchPass_;

    // --- 프레임 임시 자원 ---

    /// @brief 프레임 슬롯별 persistent mapped 인스턴스 버퍼 링이다 (4-D2).
    ///        record()가 const라 mutable이다.
    mutable InstanceUploader instanceUploader_;

    /// @brief transient 풀이다. record()가 const라 꺼내고 돌려주는 상태는 mutable이다.
    mutable TransientPool transientPool_;

    /// @brief 마지막 프레임에 올린 인스턴스 데이터의 뷰이다 (4-D2).
    mutable InstanceUploadView lastInstanceUpload_{};

    /// @brief staging 업로드를 배치로 묶어 비동기 큐에 제출하는 업로드 큐이다 (5-C2).
    AsyncUploadQueue uploadQueue_;

    /// @brief compute 패스 제출·세마포어·타임스탬프 큐 (5-C3).
    mutable AsyncComputeQueue computeQueue_;

    /// @brief 마지막 flushUploads()의 지표이다 (5-C2).
    UploadFrameStats lastUploadStats_{};

    /// @brief 마지막 flushCompute()의 통계 (5-C3).
    ComputeFrameStats lastComputeStats_{};

    /// @brief 청크별 visible 목록이다. 프레임 사이에 재사용해 할당을 줄인다.
    std::vector<DrawListChunk> chunkLists_;

    // --- GPU 메시·텍스처 소유 ---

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

    // --- 기록 통계·로그 상태 ---

    /// @brief 마지막 그래프 실행 통계이다. record()가 const라 mutable이다.
    mutable GraphStats lastGraphStats_{};

    /// @brief 마지막으로 기록한 오브젝트 수이다. 같은 수를 매 프레임 로그하지 않으려고 둔다.
    mutable std::size_t recordedObjectCount_ = 0;

    /// @brief 마지막으로 기록한 visible 수이다. 같은 수를 매 프레임 로그하지 않으려고 둔다.
    mutable std::size_t recordedVisibleCount_ = 0;

    /// @brief 마지막으로 로그한 그래프 패스 순서이다. 패스 구성이 바뀔 때만 로그한다.
    mutable std::string lastGraphOrder_{};

    /// @brief GPU IBL 패스가 persistent 큐브맵·LUT에 1회 기록을 마쳤는지 여부이다 (5-D3).
    ///        record()·buildGraph()가 const라 mutable이다. 첫 프레임에 생성 패스를
    ///        넣고 기록이 끝나면 true가 되어 이후 프레임은 생성 패스 없이 Sampled로 읽는다.
    mutable bool iblGenerated_{false};
};

} // namespace nxt::renderer
