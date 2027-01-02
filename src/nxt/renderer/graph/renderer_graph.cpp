#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/renderer/renderer.hpp>
#include <nxt/renderer/scene/batch_list.hpp>
#include <nxt/renderer/scene/draw_list.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

constexpr rhi::ClearColor kClearColor{0.10f, 0.20f, 0.30f, 1.0f};

[[nodiscard]]
constexpr rhi::ClearColor swappedClearColor(rhi::ClearColor color) noexcept {
    return {.red = color.blue, .green = color.green, .blue = color.red, .alpha = color.alpha};
}

} // namespace

std::uint32_t Renderer::record(rhi::CommandEncoder& encoder, const FrameContext& context, const World& world) const {
    // 오브젝트 수나 visible 수가 바뀔 때만 남긴다. 매 프레임 로그를 찍으면 측정을 방해한다.
    const std::size_t objectCount = world.objectCount();
    const std::size_t visibleCount = context.drawList.size();
    if ((objectCount != recordedObjectCount_) || (visibleCount != recordedVisibleCount_)) {
        NXT_LOG_INFO(Renderer, Passes, "record: objects={} visible={}", objectCount, visibleCount);
        recordedObjectCount_ = objectCount;
        recordedVisibleCount_ = visibleCount;
    }

    // 4-D2: 배치 목록이 있으면 이번 프레임 인스턴스를 프레임 슬롯에 복사한다.
    // 슬롯은 frameIndex로 정해지고 FrameLoop이 그 레인의 fence를 이미 기다렸으므로
    // 이전 제출을 덮어쓰지 않는다. 배치가 없으면 통계만 0으로 맞춘다.
    InstanceUploadView instanceView{};
    if (context.batchList != nullptr) {
        const std::span<const InstanceData> instances = context.batchList->instances();
        if (!instances.empty()) {
            instanceView = instanceUploader_.upload(context.frameIndex, instances);
        } else {
            instanceUploader_.clearFrame(context.frameIndex);
        }
    } else {
        instanceUploader_.clearFrame(context.frameIndex);
    }
    lastInstanceUpload_ = instanceView;

    // 5-B2/5-C4/5-C5: CPU 경로 또는 GPU 컬링·다중 간접 입력을 준비한다.
    if (!indirectGpuWriter_.gpuCull() && !indirectGpuWriter_.multiIndirect()) {
        indirectPath_.prepare(context, meshes_);
    }
    const std::uint32_t fallbackTextureIndex =
        bindless_ ? bindlessMaterialSet_->fallbackTextureIndex() : kInvalidBindlessIndex;
    indirectGpuWriter_.prepare(context, world, meshes_, textures_, bindless_, fallbackTextureIndex,
                               indirectPath_.drawBuffer(), indirectPath_.indexedDrawBuffer());
    indirectGpuWriter_.recordBarrier(encoder);

    // offscreen 경로는 카피 대상 이미지가 있을 때만 성립한다. 없으면 직접 그리는
    // 경로로 남는다 — 스위치는 만들 때 지원 여부로 이미 걸렀으므로 여기서의
    // 검사는 컨텍스트가 이미지를 싣지 않는 호출자를 위한 것이다.
    const bool useOffscreen = offscreen_ && context.colorImage.valid();

    ShadowMatrix shadowMatrix{};
    if (shadowPass_.valid()) {
        const std::optional<math::Aabb> bounds = sceneWorldBounds(world);
        if (bounds.has_value()) {
            shadowMatrix = buildDirectionalShadowMatrix(*bounds, context.lightDirectionWorld, shadowPass_.size());
        }

        // 프레임 슬롯에 광원 행렬과 sampling 파라미터를 복사한다.
        const std::size_t frameSlot = static_cast<std::size_t>(context.frameIndex) % kFrameUniformSlots;
        ShadowParams shadowParams{};
        shadowParams.lightViewProjection = shadowMatrix.viewProjection;
        shadowParams.shadowTexelSize = math::Vec4{1.0f / static_cast<float>(shadowPass_.size()),
                                                  1.0f / static_cast<float>(shadowPass_.size()), 0.0f, 0.0f};
        shadowParams.biasParams = math::Vec4{kShadowDepthBiasConstantFactor, kShadowDepthBiasSlopeFactor,
                                             kShadowDepthBiasClamp, kShadowNormalOffsetScale};
        shadowParams.pcfParams = math::Vec4{shadowPass_.pcfEnabled() ? 1.0f : 0.0f, 9.0f, 1.0f, 0.0f};
        std::memcpy(shadowParamsMapped_[frameSlot], &shadowParams, kShadowParamsSize);
    } else if (!fallbackDepthReadable_) {
        // shadow off면 scene shader가 읽을 fallback 깊이 이미지를 한 번만 전이한다.
        encoder.imageBarrier(fallbackDepthImage_.image, rhi::ImageBarrier{
                                                            .oldLayout = rhi::ImageLayout::Undefined,
                                                            .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                            .sourceStage = rhi::PipelineStage::TopOfPipe,
                                                            .sourceAccess = rhi::Access::None,
                                                            .destinationStage = rhi::PipelineStage::FragmentShader,
                                                            .destinationAccess = rhi::Access::ShaderRead,
                                                            .aspect = rhi::ImageAspect::Depth,
                                                        });
        fallbackDepthReadable_ = true;
    }

    RenderGraph graph;
    const GraphBuildResult built = buildGraph(graph, context, world, shadowMatrix, useOffscreen);
    GraphStats stats = built.stats;
    const ResourceRef swapchainColor = built.swapchainColor;
    const ResourceRef depthResource = built.depthResource;
    const ResourceRef shadowMapResource = built.shadowMapResource;

    rhi::CommandEncoder* computeEncoder = nullptr;
    if (computePass_.enabled() || indirectGpuWriter_.enabled() || particleVolumePass_.enabled()) {
        computeEncoder = computeQueue_.beginEncoder();
        if (computeEncoder != nullptr) {
            const std::uint32_t writerDispatches = indirectGpuWriter_.recordCompute(*computeEncoder);
            if (writerDispatches > 0u) {
                computeQueue_.noteDispatch(writerDispatches);
            }
        }
    }

    if (built.compiled.ok()) {
        if (!shadowMapResource.valid() && context.timestamps.pool.valid()) {
            // 4-C4: 그림자가 꺼진 프레임도 shadow 구간 timestamp를 채워 읽기 가능 상태로 둔다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowEnd);
        }
        if (!built.iblGenerationPending && context.timestamps.pool.valid()) {
            // 5-D5: IBL 생성은 첫 프레임에만 일어난다. 이후 프레임은 0 구간으로 남긴다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampIblBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampIblEnd);
        }
        if (!postProcessPass_.enabled() && context.timestamps.pool.valid()) {
            // 5-D5: 후처리 off 프레임도 postprocess 구간 timestamp를 0으로 채워 조회 가능하게 한다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessEnd);
        }
        if (!volumetricRayMarchPass_.enabled() && context.timestamps.pool.valid()) {
            // 6-B4: 레이 마칭 off 프레임도 volumetric 구간 timestamp를 0으로 채워 조회 가능하게 한다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampVolumetricBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampVolumetricEnd);
        }

        graph.execute(encoder, computeEncoder, context, built.compiled, transientPool_,
                      [this, &context, swapchainColor, depthResource, shadowMapResource,
                       computeOutputResource = built.computeOutputResource,
                       volumeDensityResource = built.volumeDensityResource,
                       volumeTextureResource = built.volumeTextureResource,
                       iblIrradiance = built.iblIrradiance,
                       iblPrefiltered = built.iblPrefiltered, iblBrdfLut = built.iblBrdfLut](ResourceRef ref) {
                          if (ref.index == swapchainColor.index) {
                              return context.colorImage;
                          }
                          if (ref.index == depthResource.index) {
                              return context.depthImage;
                          }
                          if (shadowMapResource.valid() && (ref.index == shadowMapResource.index)) {
                              return shadowPass_.image();
                          }
                          if (computeOutputResource.valid() && (ref.index == computeOutputResource.index)) {
                              return computePass_.outputImage(context.frameIndex);
                          }
                          if (volumeDensityResource.valid() && (ref.index == volumeDensityResource.index)) {
                              return particleVolumePass_.densityImage(context.frameNumber);
                          }
                          if (volumeTextureResource.valid() && (ref.index == volumeTextureResource.index)) {
                              return volumeTexture_.image();
                          }
                          // 5-D3: IBL 세 이미지는 IBLProbe가 소유한다. 그래프 배리어가
                          // resolveImage로 이미지를 찾는다.
                          if (iblIrradiance.valid() && (ref.index == iblIrradiance.index)) {
                              return iblProbe_.irradianceImage();
                          }
                          if (iblPrefiltered.valid() && (ref.index == iblPrefiltered.index)) {
                              return iblProbe_.prefilteredImage();
                          }
                          if (iblBrdfLut.valid() && (ref.index == iblBrdfLut.index)) {
                              return iblProbe_.brdfLutImage();
                          }
                          return rhi::Image{};
                      });
        if (built.iblGenerationPending) {
            // 5-D3: 그래프가 GPU IBL 생성 패스를 기록했다. 다음 프레임부터는
            // Sampled 상태로 가져와 생성 패스를 넣지 않는다.
            iblGenerated_ = true;
        }
    } else {
        NXT_LOG_ERROR(Renderer, Passes, "render graph compile failed: error={} detail={}",
                      static_cast<int>(built.compiled.error), built.compiled.detail);
        if (context.timestamps.pool.valid()) {
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowEnd);
            if (!(iblProbe_.ready() && !iblGenerated_)) {
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblBegin);
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblEnd);
            }
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessEnd);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampVolumetricBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampVolumetricEnd);
        }
        // 5-D3: 그래프를 쓰지 않는 폴백에서도 IBL을 1회 생성해야 set 5 샘플링이
        // Undefined layout에서 검증 오류를 내지 않는다. 배리어까지 포함해 직접 기록한다.
        if (iblProbe_.ready() && !iblGenerated_) {
            if (context.timestamps.pool.valid()) {
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblBegin);
            }
            iblProbe_.recordGenerationFromUndefined(encoder);
            if (context.timestamps.pool.valid()) {
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblEnd);
            }
            iblGenerated_ = true;
        }
        const std::size_t frameSlot = static_cast<std::size_t>(context.frameIndex) % kFrameUniformSlots;
        pass_->record(encoder, makeRenderPassDesc(context, kClearColor), context,
                      makeScenePassResources(frameSlot, context));
    }

    // 4-B2: 프레임 기록 중의 바인딩 수와 지금까지의 descriptor 기록 수를 합쳐 남긴다.
    const ScenePassStats passStats = pass_->lastStats();
    stats.materialBinds = passStats.materialBinds;
    stats.descriptorBinds = passStats.descriptorBinds;
    stats.draws = passStats.draws;
    stats.subDraws = passStats.subDraws;
    stats.vertices = passStats.vertices;
    stats.instances = passStats.instances;
    stats.pipelineCount = pass_->pipelineCount();
    stats.pipelineCreations = passStats.pipelineCreations;
    const std::size_t materialDescriptorUpdates = (bindless_ && bindlessMaterialSet_)
                                                      ? bindlessMaterialSet_->descriptorUpdates()
                                                      : textureUploader_->descriptorUpdates();
    stats.descriptorUpdates = pass_->descriptorUpdates() + materialDescriptorUpdates;
    const BindlessHeapStats heapStats = bindlessHeap_.stats();
    stats.bindlessAllocations = heapStats.allocationCount;
    stats.bindlessReallocations = heapStats.reallocationCount;
    stats.bindlessMemoryBytes =
        heapStats.memoryBytes + (bindlessMaterialSet_ ? BindlessMaterialSet::memoryBytes() : 0u);
    stats.transientBytes = transientPool_.cachedBytes();
    stats.shadowResolution = shadowPass_.valid() ? shadowPass_.size() : 0u;
    stats.shadowMemoryBytes = shadowPass_.valid() ? shadowPass_.memoryBytes() : 0u;
    stats.iblMemoryBytes = iblProbe_.gpuBytes();
    stats.postprocessMemoryBytes =
        postProcessPass_.enabled() ? PostProcessPass::transientMemoryBytes(context.extent) : 0u;
    stats.particleMemoryBytes = particleVolumePass_.memoryBytes();
    stats.volumeMemoryBytes = volumeTexture_.gpuBytes() + volumeTransferFunction_.gpuBytes();

    const bool multiIndirectActive = indirectGpuWriter_.multiIndirect() && indirectGpuWriter_.ready();
    if (multiIndirectActive) {
        const std::size_t segmentCount = indirectGpuWriter_.multiSegments().size();
        stats.batches = segmentCount;
        stats.instancesPerDraw =
            (segmentCount > 0) ? static_cast<double>(passStats.subDraws) / static_cast<double>(segmentCount) : 0.0;
    } else if (context.batchList != nullptr) {
        stats.batches = context.batchList->batchCount();
        stats.instancesPerDraw = context.batchList->medianInstancesPerDraw();
    }

    const InstanceUploadStats uploadStats = instanceUploader_.stats();
    stats.instanceUploadBytes = uploadStats.uploadedBytes;
    stats.instanceBufferCount = uploadStats.bufferCount;
    stats.instanceBufferBytes = uploadStats.allocatedBytes;
    stats.instanceAllocationCount = uploadStats.allocationCount;

    stats.indirectDraws = passStats.indirectDraws;
    const IndirectPathStats indirectStats = indirectPath_.stats();
    stats.indirectUploadBytes = indirectStats.drawUpload.uploadedBytes + indirectStats.indexedUpload.uploadedBytes;
    stats.indirectBufferCount = indirectStats.drawUpload.bufferCount + indirectStats.indexedUpload.bufferCount +
                                indirectGpuWriter_.bufferCount();
    stats.indirectBufferBytes = indirectStats.drawUpload.allocatedBytes + indirectStats.indexedUpload.allocatedBytes +
                                indirectGpuWriter_.bufferBytes();
    stats.indirectAllocationCount = indirectStats.drawUpload.allocationCount +
                                    indirectStats.indexedUpload.allocationCount +
                                    indirectGpuWriter_.bufferAllocationCount();

    stats.uploadQueueActive = uploadQueue_.active();
    stats.uploadBytes = lastUploadStats_.bytes;
    stats.uploadCount = lastUploadStats_.uploads;
    stats.computeQueueActive = computeQueue_.active();
    stats.computeDispatches = lastComputeStats_.dispatches;

    lastGraphStats_ = stats;

    return static_cast<std::uint32_t>(passStats.draws);
}

Renderer::GraphBuildResult Renderer::buildGraph(RenderGraph& graph, const FrameContext& context, const World& world,
                                                const ShadowMatrix& shadowMatrix, bool useOffscreen) const {
    GraphBuildResult result{};
    result.compiled.error = GraphError::UnknownResource;
    result.compiled.detail = "graph resources were not imported";

    const bool skyOn = context.environment.skybox != SkyboxMode::Off;
    const bool gridOn = context.environment.grid;

    {
        NXT_PROFILE_SCOPE("graph");

        // 4-C3 패스 순서: shadow → sky → scene → grid → copy. 그림자 패스는 그림자
        // 맵을 깊이로 쓰고, 씬 패스는 그 맵을 sampled로 읽어 배리어를 받는다.
        // 4-A5: 스카이는 비우고, 씬은 스카이 결과를 이어받아(Load) 그리고,
        // 그리드는 씬 깊이를 검사해 덮는다.
        std::optional<ResourceRef> computeOutput;
        std::optional<ResourceRef> volumeDensity;
        if (computePass_.enabled()) {
            computeOutput =
                graph.importResource("computeOutput", computePass_.outputView(context.frameIndex),
                                     computePass_.outputFormat(), ResourceUsage::Sampled, ResourceUsage::Sampled);
            if (computeOutput.has_value()) {
                result.computeOutputResource = *computeOutput;
                (void)computePass_.declare(
                    graph, *computeOutput,
                    [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext, const PassResources&) {
                        computePass_.record(encoder, frameContext.frameIndex);
                        computeQueue_.noteDispatch();
                    });
            }
        }
        if (particleVolumePass_.enabled()) {
            volumeDensity = graph.importResource("volumeDensity", particleVolumePass_.densityView(context.frameNumber),
                                                 particleVolumePass_.densityFormat(), ResourceUsage::Sampled,
                                                 ResourceUsage::Sampled);
            if (volumeDensity.has_value()) {
                result.volumeDensityResource = *volumeDensity;
                (void)particleVolumePass_.declare(
                    graph, *volumeDensity,
                    [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext, const PassResources&) {
                        particleVolumePass_.record(encoder, frameContext.frameNumber);
                        computeQueue_.noteDispatch(kParticleVolumeDispatchCount);
                    });
            }
        }

        std::optional<ResourceRef> volumeTextureResource;
        if (volumetricRayMarchPass_.enabled()) {
            // 6-B2: 정적 볼륨 텍스처는 프레임 시작·끝 모두 Sampled 상태다.
            // 생성 때 이미 ShaderReadOnlyOptimal로 전이했으므로 첫 배리어도 생략된다.
            volumeTextureResource =
                graph.importResource("volumeTexture", volumeTexture_.view(), volumeTexture_.format(),
                                      ResourceUsage::Sampled, ResourceUsage::Sampled);
            if (volumeTextureResource.has_value()) {
                result.volumeTextureResource = *volumeTextureResource;
            }
        }

        // 5-D3: IBL 세 자원은 IBLProbe가 소유하는 persistent 이미지다. 첫 프레임은
        // Undefined로 가져와 GPU IBL 패스(iblIrradiance·iblPrefilter·iblBrdf)가
        // StorageWrite로 1회 기록하고, 이후 프레임은 Sampled로 가져와 생성 패스 없이
        // 읽는다. main·sky 패스가 sampled 읽기를 선언하므로 그래프가 순서·배리어를 보장한다.
        std::optional<SceneIblReads> iblReads;
        if (iblProbe_.ready()) {
            const bool generateIbl = !iblGenerated_;
            const ResourceUsage iblInitialUsage = generateIbl ? ResourceUsage::Undefined : ResourceUsage::Sampled;
            const std::optional<ResourceUsage> iblFinalUsage =
                generateIbl ? std::optional<ResourceUsage>{ResourceUsage::Sampled} : std::nullopt;
            const auto iblIrradiance = graph.importResource("iblIrradiance", iblProbe_.irradianceView(), kIblFormat,
                                                            iblInitialUsage, iblFinalUsage, 1, kIblCubemapFaceCount);
            const auto iblPrefiltered =
                graph.importResource("iblPrefiltered", iblProbe_.prefilteredView(), kIblFormat, iblInitialUsage,
                                     iblFinalUsage, iblProbe_.prefilterMipLevels(), kIblCubemapFaceCount);
            const auto iblBrdfLut =
                graph.importResource("iblBrdfLut", iblProbe_.brdfLutView(), kIblFormat, iblInitialUsage, iblFinalUsage);
            if (iblIrradiance.has_value() && iblPrefiltered.has_value() && iblBrdfLut.has_value()) {
                SceneIblReads reads{};
                reads.irradiance = *iblIrradiance;
                reads.prefiltered = *iblPrefiltered;
                reads.brdfLut = *iblBrdfLut;
                iblReads = reads;
                result.iblIrradiance = *iblIrradiance;
                result.iblPrefiltered = *iblPrefiltered;
                result.iblBrdfLut = *iblBrdfLut;
                if (generateIbl) {
                    result.iblGenerationPending = true;
                    // 그래픽스 encoder에 render pass 밖 dispatch로 기록한다. compute 큐
                    // 이중 제출 동기화가 필요 없고 배리어도 한 encoder에서 끝난다.
                    (void)graph.addPass(PassDesc{
                        .name = "iblIrradiance",
                        .reads = {},
                        .writes =
                            {
                                ResourceAccess{
                                    .resource = *iblIrradiance,
                                    .usage = ResourceUsage::StorageWrite,
                                },
                            },
                        .callback =
                            [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                   const PassResources&) {
                                if (frameContext.timestamps.pool.valid()) {
                                    encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampIblBegin);
                                }
                                iblProbe_.recordIrradiancePass(encoder);
                            },
                    });
                    (void)graph.addPass(PassDesc{
                        .name = "iblPrefilter",
                        .reads = {},
                        .writes =
                            {
                                ResourceAccess{
                                    .resource = *iblPrefiltered,
                                    .usage = ResourceUsage::StorageWrite,
                                },
                            },
                        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext&,
                                           const PassResources&) { iblProbe_.recordPrefilterPass(encoder); },
                    });
                    (void)graph.addPass(PassDesc{
                        .name = "iblBrdf",
                        .reads = {},
                        .writes =
                            {
                                ResourceAccess{
                                    .resource = *iblBrdfLut,
                                    .usage = ResourceUsage::StorageWrite,
                                },
                            },
                        .callback =
                            [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                   const PassResources&) {
                                iblProbe_.recordBrdfPass(encoder);
                                if (frameContext.timestamps.pool.valid()) {
                                    encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampIblEnd);
                                }
                            },
                    });
                }
            }
        }

        std::optional<ResourceRef> shadowMap;
        if (shadowPass_.valid()) {
            // 그림자 맵은 ShadowPass가 소유하는 persistent 자원이다. 프레임 시작과
            // 끝 모두 sampled 상태로 두고, 렌더 패스 시작이 DepthWrite 전이를 맡는다.
            shadowMap = graph.importResource("shadowMap", shadowPass_.samplerView(), kShadowMapFormat,
                                             ResourceUsage::Sampled, ResourceUsage::Sampled);
        }

        const bool postProcessOn = postProcessPass_.enabled();
        const bool useOffscreenTarget = useOffscreen && !postProcessOn;
        const bool uiOn = uiPass_.enabled() && (context.uiDrawData != nullptr) && !context.uiDrawData->empty();
        const auto declareUiPass = [this, uiOn](RenderGraph& targetGraph, ResourceRef targetResource,
                                                rhi::ImageLayout finalLayout) {
            if (!uiOn) {
                return;
            }
            (void)targetGraph.addPass(PassDesc{
                .name = "ui",
                .reads = {},
                .writes = {ResourceAccess{.resource = targetResource, .usage = ResourceUsage::ColorAttachment}},
                .callback = [this, targetResource, finalLayout](rhi::CommandEncoder& encoder,
                                                                const FrameContext& frameContext,
                                                                const PassResources& resources) {
                    rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, kClearColor);
                    target.color = resources.view(targetResource);
                    target.colorFormat = frameContext.colorFormat;
                    target.extent = frameContext.extent;
                    target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                    target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                    target.colorFinalLayout = finalLayout;
                    target.storeDepth = false;
                    uiPass_.record(encoder, target, frameContext.frameIndex, *frameContext.uiDrawData);
                },
            });
        };

        std::optional<ResourceRef> color;
        std::optional<ResourceRef> sceneColor;
        std::optional<ResourceRef> bloomExtract;
        std::optional<ResourceRef> bloomBlurTemp;
        std::optional<ResourceRef> bloomBlur;
        const rhi::Extent2D bloomExtent{std::max(1u, context.extent.width / 2u),
                                        std::max(1u, context.extent.height / 2u)};
        if (useOffscreenTarget) {
            color = graph.importResource("color", context.color, context.colorFormat, ResourceUsage::Present,
                                         ResourceUsage::Present);
            sceneColor = graph.createResource(ResourceDesc{
                .name = "sceneColor",
                .format = sceneColorFormat_,
                .extent = context.extent,
                .mipLevels = 1,
            });
        } else {
            color = graph.importResource("color", context.color, context.colorFormat);
            if (postProcessOn) {
                sceneColor = graph.createResource(ResourceDesc{
                    .name = "hdrScene", .format = kHdrColorFormat, .extent = context.extent, .mipLevels = 1});
                bloomExtract = graph.createResource(ResourceDesc{
                    .name = "bloomExtract", .format = kHdrColorFormat, .extent = bloomExtent, .mipLevels = 1});
                bloomBlurTemp = graph.createResource(ResourceDesc{
                    .name = "bloomBlurTemp", .format = kHdrColorFormat, .extent = bloomExtent, .mipLevels = 1});
                bloomBlur = graph.createResource(ResourceDesc{
                    .name = "bloomBlur", .format = kHdrColorFormat, .extent = bloomExtent, .mipLevels = 1});
            }
        }
        const auto depth = graph.importResource("depth", context.depth, context.depthFormat, ResourceUsage::DepthWrite);

        const bool shadowReady = !shadowPass_.valid() || shadowMap.has_value();
        const bool intermediatesReady = (!useOffscreenTarget || sceneColor.has_value()) &&
                                        (!postProcessOn || (sceneColor.has_value() && bloomExtract.has_value() &&
                                                            bloomBlurTemp.has_value() && bloomBlur.has_value()));
        if (color.has_value() && depth.has_value() && shadowReady && intermediatesReady) {
            result.swapchainColor = *color;
            result.depthResource = *depth;
            if (shadowMap.has_value()) {
                result.shadowMapResource = *shadowMap;
            }
            const ResourceRef sceneTarget = sceneColor.has_value() ? *sceneColor : *color;
            const rhi::Format sceneTargetFormat = sceneColor.has_value() ? sceneColorFormat_ : context.colorFormat;
            const bool swapColorChannels = needsChannelSwap(sceneTargetFormat, context.colorFormat);
            const rhi::ClearColor clearColor = swapColorChannels ? swappedClearColor(kClearColor) : kClearColor;

            if (shadowMap.has_value()) {
                (void)shadowPass_.declare(
                    graph, *shadowMap,
                    [this, &world, shadowMatrix](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                                 const PassResources&) {
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampShadowBegin);
                        }
                        shadowPass_.record(encoder, world, meshes_, shadowMatrix);
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampShadowEnd);
                        }
                    });
            }

            if (skyOn) {
                std::optional<ResourceRef> skyEnvironment;
                if (iblReads.has_value() && (context.environment.skybox == SkyboxMode::Cubemap)) {
                    skyEnvironment = iblReads->prefiltered;
                }
                (void)envPass_.declareSky(graph, sceneTarget, skyEnvironment,
                                          [this, sceneTarget, sceneTargetFormat,
                                           clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                                       const PassResources& resources) {
                                              rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                                              target.color = resources.view(sceneTarget);
                                              target.colorFormat = sceneTargetFormat;
                                              target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                                              target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                                              target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                                              envPass_.recordSky(encoder, target, frameContext,
                                                                 (iblProbe_.ready() && iblProbe_.enabled())
                                                                     ? iblProbe_.skyCubemapSet()
                                                                     : rhi::DescriptorSet{});
                                          });
            }

            const bool particleVolumeRenderOn = particleVolumeRenderPass_.enabled() && volumeDensity.has_value();
            const bool volumetricRayMarchOn = volumetricRayMarchPass_.enabled() && volumeTextureResource.has_value();
            const rhi::ImageLayout consumerFinalLayout = (useOffscreenTarget || postProcessOn || uiOn)
                                                             ? rhi::ImageLayout::ColorAttachmentOptimal
                                                             : rhi::ImageLayout::PresentSrc;
            // 레이 마칭이 입자 패스 뒤에 이어지면 입자 패스는 중간 소비자다.
            // 다음 패스가 Load로 이어받을 수 있게 첨부물 상태로 넘긴다.
            const rhi::ImageLayout particleFinalLayout =
                volumetricRayMarchOn ? rhi::ImageLayout::ColorAttachmentOptimal : consumerFinalLayout;

            const rhi::ImageLayout sceneFinalLayout =
                (gridOn || particleVolumeRenderOn || volumetricRayMarchOn || useOffscreenTarget || postProcessOn ||
                 uiOn)
                    ? rhi::ImageLayout::ColorAttachmentOptimal
                    : rhi::ImageLayout::PresentSrc;
            (void)pass_->declare(
                graph, sceneTarget, *depth, shadowMap, computeOutput, iblReads,
                [this, sceneTarget, sceneTargetFormat, skyOn, gridOn, particleVolumeRenderOn, sceneFinalLayout,
                 clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                             const PassResources& resources) {
                    rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                    target.color = resources.view(sceneTarget);
                    target.colorFormat = sceneTargetFormat;
                    if (skyOn) {
                        target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                    }
                    target.colorFinalLayout = sceneFinalLayout;
                    target.storeDepth = gridOn || particleVolumeRenderOn;
                    const std::size_t frameSlot =
                        static_cast<std::size_t>(frameContext.frameIndex) % kFrameUniformSlots;
                    pass_->record(encoder, target, frameContext, makeScenePassResources(frameSlot, frameContext));
                });

            if (gridOn) {
                const bool gridTargetConsumedLater =
                    particleVolumeRenderOn || volumetricRayMarchOn || useOffscreenTarget || postProcessOn;
                (void)envPass_.declareGrid(
                    graph, sceneTarget, *depth,
                    [this, sceneTarget, sceneTargetFormat, gridTargetConsumedLater, particleVolumeRenderOn,
                     clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                 const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(sceneTarget);
                        target.colorFormat = sceneTargetFormat;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                        target.depthLoadOp = rhi::AttachmentLoadOp::Load;
                        target.storeDepth = particleVolumeRenderOn;
                        target.colorFinalLayout = gridTargetConsumedLater ? rhi::ImageLayout::ColorAttachmentOptimal
                                                                          : rhi::ImageLayout::PresentSrc;
                        envPass_.recordGrid(encoder, target, frameContext);
                    });
            }

            if (particleVolumeRenderOn) {
                (void)particleVolumeRenderPass_.declare(
                    graph, sceneTarget, *depth, *volumeDensity,
                    [this, sceneTarget, sceneTargetFormat, particleFinalLayout,
                     clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                 const PassResources& resources) {
                        particleVolumePass_.recordBarrier(encoder, frameContext.frameNumber);
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(sceneTarget);
                        target.colorFormat = sceneTargetFormat;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                        target.depthLoadOp = rhi::AttachmentLoadOp::Load;
                        target.storeDepth = false;
                        target.colorFinalLayout = particleFinalLayout;
                        particleVolumeRenderPass_.record(encoder, target, frameContext.frameNumber);
                    });
            }

            if (volumetricRayMarchOn) {
                (void)volumetricRayMarchPass_.declare(
                    graph, sceneTarget, *volumeTextureResource,
                    [this, sceneTarget, sceneTargetFormat, consumerFinalLayout,
                     clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                 const PassResources& resources) {
                        // 6-B2: 씬 색을 Load로 이어받아 볼륨을 알파 블렌드로 얹는다.
                        // 깊이는 읽지 않으므로 후처리 패스처럼 DontCare로 붙인다.
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampVolumetricBegin);
                        }
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(sceneTarget);
                        target.colorFormat = sceneTargetFormat;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.storeDepth = false;
                        target.colorFinalLayout = consumerFinalLayout;
                        volumetricRayMarchPass_.record(encoder, target, frameContext);
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampVolumetricEnd);
                        }
                    });
            }

            if (postProcessOn) {
                const ResourceRef hdrScene = *sceneColor;
                const ResourceRef bloomExtractTarget = *bloomExtract;
                const ResourceRef bloomTempTarget = *bloomBlurTemp;
                const ResourceRef bloomBlurTarget = *bloomBlur;
                const ResourceRef finalColor = *color;

                (void)postProcessPass_.declareBloomExtract(
                    graph, hdrScene, bloomExtractTarget,
                    [this, hdrScene, bloomExtractTarget, bloomExtent, clearColor](rhi::CommandEncoder& encoder,
                                                                                  const FrameContext& frameContext,
                                                                                  const PassResources& resources) {
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampPostProcessBegin);
                        }
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(bloomExtractTarget);
                        target.colorFormat = kHdrColorFormat;
                        target.extent = bloomExtent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                        target.storeDepth = false;
                        postProcessPass_.recordBloomExtract(encoder, target, frameContext.frameIndex,
                                                            resources.view(hdrScene));
                    });

                (void)postProcessPass_.declareBloomBlur(
                    graph, bloomExtractTarget, bloomTempTarget, true,
                    [this, bloomExtractTarget, bloomTempTarget, bloomExtent,
                     clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                 const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(bloomTempTarget);
                        target.colorFormat = kHdrColorFormat;
                        target.extent = bloomExtent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                        target.storeDepth = false;
                        postProcessPass_.recordBloomBlur(encoder, target, frameContext.frameIndex,
                                                         resources.view(bloomExtractTarget), true);
                    });

                (void)postProcessPass_.declareBloomBlur(
                    graph, bloomTempTarget, bloomBlurTarget, false,
                    [this, bloomTempTarget, bloomBlurTarget, bloomExtent, clearColor](rhi::CommandEncoder& encoder,
                                                                                      const FrameContext& frameContext,
                                                                                      const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(bloomBlurTarget);
                        target.colorFormat = kHdrColorFormat;
                        target.extent = bloomExtent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                        target.storeDepth = false;
                        postProcessPass_.recordBloomBlur(encoder, target, frameContext.frameIndex,
                                                         resources.view(bloomTempTarget), false);
                    });

                (void)postProcessPass_.declareTonemap(
                    graph, hdrScene, bloomBlurTarget, finalColor,
                    [this, hdrScene, bloomBlurTarget, finalColor, clearColor, uiOn](rhi::CommandEncoder& encoder,
                                                                                    const FrameContext& frameContext,
                                                                                    const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(finalColor);
                        target.colorFormat = frameContext.colorFormat;
                        target.extent = frameContext.extent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = uiOn ? rhi::ImageLayout::ColorAttachmentOptimal
                                                       : rhi::ImageLayout::PresentSrc;
                        target.storeDepth = false;
                        postProcessPass_.recordTonemap(encoder, target, frameContext.frameIndex,
                                                       resources.view(hdrScene), resources.view(bloomBlurTarget));
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampPostProcessEnd);
                        }
                    });
                if (uiOn) {
                    declareUiPass(graph, finalColor, rhi::ImageLayout::PresentSrc);
                }
            } else if (useOffscreenTarget) {
                declareUiPass(graph, sceneTarget, rhi::ImageLayout::ColorAttachmentOptimal);
                (void)copyPass_.declare(graph, sceneTarget, *color,
                                        [this, sceneTarget](rhi::CommandEncoder& encoder,
                                                            const FrameContext& frameContext,
                                                            const PassResources& resources) {
                                            copyPass_.record(encoder, resources.image(sceneTarget),
                                                             frameContext.colorImage, frameContext.extent);
                                        });
            } else if (uiOn) {
                declareUiPass(graph, sceneTarget, rhi::ImageLayout::PresentSrc);
            }
            result.compiled = graph.compile();
        }
    }

    logGraphStats(graph, result.compiled, result.stats);
    return result;
}

void Renderer::logGraphStats(const RenderGraph& graph, const CompileResult& compiled, GraphStats& stats) const {
    stats.passCount = graph.passCount();
    if (!compiled.ok()) {
        return;
    }
    for (const PassBarrierPlan& plan : compiled.passPlans) {
        stats.barrierCount += plan.barriers.size();
    }
    stats.barrierCount += compiled.finalBarriers.size();

    // 패스 순서가 바뀔 때만 로그로 남긴다. 실행 순서가 선언과 어긋나지
    // 않았는지 캡처·벤치마크 로그에서 그대로 읽을 수 있도록 한다.
    std::string order;
    for (const std::size_t passIndex : compiled.passOrder) {
        if (!order.empty()) {
            order += ",";
        }
        order += graph.passName(passIndex);
    }
    if (order != lastGraphOrder_) {
        NXT_LOG_INFO(Renderer, Passes, "graph order: {}", order);
        lastGraphOrder_ = order;
    }
}

} // namespace nxt::renderer
