#include <array>
#include <cstddef>
#include <memory>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/draw_list.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/renderer.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

/**
 * @brief 화면을 지우는 색이다.
 *
 * 배경색은 렌더러의 정책이므로 FrameContext가 아니라 여기서 정한다.
 */
constexpr rhi::ClearColor kClearColor{0.10f, 0.20f, 0.30f, 1.0f};

/// @brief base color 텍스처가 쓰는 descriptor binding이다. triangle.frag와 같아야 한다.
constexpr std::array<rhi::DescriptorBinding, 1> kTextureBindings{{baseColorTextureBinding()}};

/// @brief 프레임 공통 uniform의 descriptor binding이다. triangle.vert와 같아야 한다.
constexpr std::array<rhi::DescriptorBinding, 1> kFrameUniformBindings{{frameUniformBinding()}};

/**
 * @brief descriptor pool이 발급할 수 있는 텍스처 set 수이다.
 *
 * 계약의 문서당 이미지 상한(8)보다 넉넉하고, 씬 하나가 한 프로세스에서 256장을
 * 넘기지 않는다는 가정이다. 넘으면 allocateDescriptorSet()이 멈춘다.
 */
constexpr std::uint32_t kTextureDescriptorCapacity = 256;

/// @brief 텍스처 없는 오브젝트의 set을 채우는 1x1 흰색 RGBA 픽셀이다.
constexpr std::array<std::byte, 4> kWhitePixel{std::byte{0xFF}, std::byte{0xFF}, std::byte{0xFF}, std::byte{0xFF}};

} // namespace

Renderer::Renderer(const rhi::Device& device, jobs::Scheduler& scheduler, rhi::Format colorFormat,
                   rhi::Format depthFormat, std::span<const std::uint32_t> vertexShader,
                   std::span<const std::uint32_t> fragmentShader)
    : scheduler_(scheduler),
      textureSetLayout_(
          rhi::createDescriptorSetLayout(device, rhi::DescriptorSetLayoutDesc{.bindings = kTextureBindings})),
      texturePool_(rhi::createDescriptorPool(
          device, rhi::DescriptorPoolDesc{.maxSets = kTextureDescriptorCapacity,
                                          .combinedImageSamplers = kTextureDescriptorCapacity})),
      baseColorSampler_(rhi::createSampler(device, baseColorSamplerDesc())),
      frameUniformLayout_(
          rhi::createDescriptorSetLayout(device, rhi::DescriptorSetLayoutDesc{.bindings = kFrameUniformBindings})),
      frameUniformPool_(rhi::createDescriptorPool(
          device, rhi::DescriptorPoolDesc{.maxSets = kMaxFrameUniformLanes, .uniformBuffers = kMaxFrameUniformLanes})),
      pass_(device, colorFormat, depthFormat, vertexShader, fragmentShader, textureSetLayout_, frameUniformLayout_),
      device_(device),
      uploader_(device),
      textureUploader_(device, textureSetLayout_, texturePool_, baseColorSampler_) {
    createFrameUniforms();
    createWhiteTexture();
}

Renderer::~Renderer() {
    // Engine이 프레임 루프를 먼저 파괴하며 fence와 waitIdle을 마친 뒤에 부른다.
    const MeshRegistryStats meshStats = meshes_.stats();
    meshes_.clear(device_);

    const TextureRegistryStats textureStats = textures_.stats();
    textures_.clear(device_, texturePool_);

    // clear()가 모든 GPU 자원을 파괴했는지 확인한다. 0이 아니면 소유자가 남은 것이다.
    NXT_ASSERT(meshes_.stats().count == 0);
    NXT_ASSERT(meshes_.stats().gpuBytes == 0);
    NXT_ASSERT(textures_.stats().count == 0);
    NXT_ASSERT(textures_.stats().reserved == 0);
    NXT_ASSERT(textures_.stats().gpuBytes == 0);
    NXT_LOG_INFO(Renderer, Mesh, "gpu meshes cleared: count={} bytes={}", meshStats.count, meshStats.gpuBytes);
    NXT_LOG_INFO(Renderer, Texture, "gpu textures cleared: count={} reserved={} bytes={}", textureStats.count,
                 textureStats.reserved, textureStats.gpuBytes);

    // 파이프라인의 pipeline layout이 textureSetLayout_을 참조한다. layout을 버리기
    // 전에 파이프라인을 먼저 해제한다. 소멸자에서 한 번 더 불러도 안전하다.
    pass_.destroy();

    // 프레임 uniform set을 모두 돌려준 뒤에 pool과 layout을 버린다.
    // 매핑을 먼저 풀어야 buffer를 해제할 수 있다.
    for (FrameUniformState& state : frameUniforms_) {
        if (state.mapped != nullptr) {
            rhi::unmapMemory(device_, state.buffer.memory);
            state.mapped = nullptr;
        }
        if (state.set.valid()) {
            rhi::freeDescriptorSet(device_, frameUniformPool_, state.set);
            state.set = {};
        }
        if (state.buffer.buffer.valid()) {
            rhi::destroyBuffer(device_, state.buffer);
            state.buffer = {};
        }
    }
    if (frameUniformPool_.valid()) {
        rhi::destroyDescriptorPool(device_, frameUniformPool_);
        frameUniformPool_ = {};
    }
    if (frameUniformLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, frameUniformLayout_);
        frameUniformLayout_ = {};
    }

    // set을 모두 돌려준 뒤에 pool과 layout을 버린다. sampler는 마지막이다.
    if (texturePool_.valid()) {
        rhi::destroyDescriptorPool(device_, texturePool_);
        texturePool_ = {};
    }
    if (textureSetLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, textureSetLayout_);
        textureSetLayout_ = {};
    }
    if (baseColorSampler_.valid()) {
        rhi::destroySampler(device_, baseColorSampler_);
        baseColorSampler_ = {};
    }
}

void Renderer::cull(const World& world, const math::Frustum& frustum, bool cullingEnabled, DrawList& output) {
    // 청크 나누기 · 제출 · 대기 · 합치기는 draw_list가 맡는다. Renderer는 청크 슬롯을
    // 프레임 사이에 들고 있는 것만 책임진다.
    buildDrawList(world, frustum, cullingEnabled, scheduler_, chunkLists_, output);
}

std::uint32_t Renderer::record(rhi::CommandEncoder& encoder, const FrameContext& context, const World& world) const {
    // 오브젝트 수나 visible 수가 바뀔 때만 남긴다. 매 프레임 로그를 찍으면 측정을 방해한다.
    const std::size_t objectCount = world.objectCount();
    const std::size_t visibleCount = context.drawList.size();
    if ((objectCount != recordedObjectCount_) || (visibleCount != recordedVisibleCount_)) {
        NXT_LOG_INFO(Renderer, Passes, "record: objects={} visible={}", objectCount, visibleCount);
        recordedObjectCount_ = objectCount;
        recordedVisibleCount_ = visibleCount;
    }

    NXT_ASSERT_MSG(context.frameIndex < frameUniforms_.size(), "프레임 레인 인덱스가 uniform 슬롯 수를 넘었다.");

    // 이 레인의 buffer는 FrameLoop가 fence를 기다린 뒤에만 기록되므로 덮어써도
    // 다른 in-flight 프레임과 경쟁하지 않는다. HostCoherent라 flush가 필요 없다.
    const FrameUniformState& uniforms = frameUniforms_[context.frameIndex];
    *uniforms.mapped = FrameUniformData{.view = context.view, .projection = context.projection};

    pass_.record(encoder, makeRenderPassDesc(context, kClearColor), context.drawList, uniforms.set, meshes_, textures_,
                 whiteTexture_);

    return static_cast<std::uint32_t>(visibleCount);
}

MeshHandle Renderer::createMesh(const MeshUploadData& data) {
    std::optional<GpuMesh> uploaded = uploader_.upload(data);
    if (!uploaded) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh upload failed: bytes={} stride={}", data.vertices.size(),
                      data.vertexStride);
        return {};
    }

    MeshDrawRange draw{};
    if (uploaded->indexed()) {
        draw.indexCount = uploaded->indexCount;
    } else {
        draw.vertexCount = uploaded->vertexCount;
    }

    const MeshHandle handle = meshes_.add(device_, std::move(*uploaded), draw);
    if (!handle.valid()) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh registry is full");
        return {};
    }

    const GpuMeshEntry* entry = meshes_.find(handle);
    NXT_LOG_INFO(Renderer, Mesh, "gpu mesh ready: handle={} vertices={} indices={} indexed={}", handle.index(),
                 entry->mesh.vertexCount, entry->mesh.indexCount, draw.indexed());
    return handle;
}

void Renderer::destroyMesh(MeshHandle handle) noexcept {
    meshes_.remove(device_, handle);
}

TextureHandle Renderer::createTexture(const TextureUploadData& data) {
    std::optional<GpuTexture> uploaded = textureUploader_.upload(data);
    if (!uploaded) {
        NXT_LOG_ERROR(Renderer, Texture, "texture upload failed: size={}x{} format={}", data.width, data.height,
                      static_cast<int>(data.format));
        return {};
    }

    const TextureHandle handle = textures_.add(device_, texturePool_, std::move(*uploaded));
    if (!handle.valid()) {
        NXT_LOG_ERROR(Renderer, Texture, "texture registry is full");
        return {};
    }

    const GpuTexture* texture = textures_.find(handle);
    NXT_LOG_INFO(Renderer, Texture, "gpu texture ready: handle={} size={}x{} mips={} bytes={} set={:#x}",
                 handle.index(), texture->width, texture->height, texture->mipLevels, texture->gpuBytes,
                 texture->descriptorSet.value());
    return handle;
}

void Renderer::createFrameUniforms() {
    for (FrameUniformState& state : frameUniforms_) {
        state.buffer = rhi::createBuffer(
            device_, rhi::BufferDesc{
                         .size = sizeof(FrameUniformData),
                         .usage = rhi::BufferUsage::Uniform,
                         .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                     });
        state.set = rhi::allocateDescriptorSet(device_, frameUniformPool_, frameUniformLayout_);
        rhi::updateUniformBuffer(device_, state.set, kFrameUniformBinding, state.buffer.buffer, 0,
                                 sizeof(FrameUniformData));
        state.mapped =
            static_cast<FrameUniformData*>(rhi::mapMemory(device_, state.buffer.memory, 0, sizeof(FrameUniformData)));
        *state.mapped = FrameUniformData{};
    }

    NXT_LOG_DEBUG(Renderer, Passes, "frame uniforms ready: lanes={} bytes={}", kMaxFrameUniformLanes,
                  sizeof(FrameUniformData));
}

TextureHandle Renderer::reserveTexture() {
    return textures_.reserve();
}

bool Renderer::fillTexture(TextureHandle handle, const TextureUploadData& data) {
    std::optional<GpuTexture> uploaded = textureUploader_.upload(data);
    if (!uploaded) {
        NXT_LOG_ERROR(Renderer, Texture, "texture upload failed: handle={} size={}x{} format={}", handle.index(),
                      data.width, data.height, static_cast<int>(data.format));
        (void)textures_.remove(device_, texturePool_, handle);
        return false;
    }

    if (!textures_.fill(device_, texturePool_, handle, std::move(*uploaded))) {
        NXT_LOG_ERROR(Renderer, Texture, "texture fill failed: handle={}", handle.index());
        (void)textures_.remove(device_, texturePool_, handle);
        return false;
    }

    const GpuTexture* texture = textures_.find(handle);
    NXT_LOG_INFO(Renderer, Texture, "gpu texture ready: handle={} size={}x{} mips={} bytes={} set={:#x}",
                 handle.index(), texture->width, texture->height, texture->mipLevels, texture->gpuBytes,
                 texture->descriptorSet.value());
    return true;
}

void Renderer::destroyTexture(TextureHandle handle) noexcept {
    textures_.remove(device_, texturePool_, handle);
}

void Renderer::destroyMeshDeferred(MeshHandle handle, std::optional<std::uint32_t> frameIndex) noexcept {
    if (!deletion_ || !frameIndex) {
        meshes_.remove(device_, handle);
        return;
    }

    std::optional<GpuMesh> detached = meshes_.detach(handle);
    if (!detached) {
        return;
    }

    auto mesh = std::make_shared<GpuMesh>(std::move(*detached));
    deletion_->deferDestroy(*frameIndex, [mesh](const rhi::Device& device) { mesh->destroy(device); });
}

void Renderer::destroyTextureDeferred(TextureHandle handle, std::optional<std::uint32_t> frameIndex) noexcept {
    if (!deletion_ || !frameIndex) {
        textures_.remove(device_, texturePool_, handle);
        return;
    }

    std::optional<GpuTexture> detached = textures_.detach(handle);
    if (!detached) {
        return;
    }

    auto texture = std::make_shared<GpuTexture>(std::move(*detached));
    const rhi::DescriptorPool pool = texturePool_;
    deletion_->deferDestroy(*frameIndex,
                            [texture, pool](const rhi::Device& device) { texture->destroy(device, pool); });
}

void Renderer::createWhiteTexture() {
    std::optional<GpuTexture> uploaded = textureUploader_.upload(TextureUploadData{
        .pixels = kWhitePixel,
        .width = 1,
        .height = 1,
        .format = kBaseColorTextureFormat,
    });
    NXT_ASSERT_MSG(uploaded.has_value(), "1x1 흰색 텍스처를 만들지 못했다.");

    whiteTexture_ = textures_.add(device_, texturePool_, std::move(*uploaded));
    NXT_ASSERT_MSG(whiteTexture_.valid(), "1x1 흰색 텍스처를 레지스트리에 등록하지 못했다.");
}

} // namespace nxt::renderer
