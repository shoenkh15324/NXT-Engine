#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/draw_list.hpp>
#include <nxt/renderer/renderer.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

/**
 * @brief 화면을 지우는 색이다.
 *
 * 배경색은 렌더러의 정책이므로 FrameContext가 아니라 여기서 정한다.
 */
constexpr rhi::ClearColor kClearColor{0.10f, 0.20f, 0.30f, 1.0f};

} // namespace

Renderer::Renderer(const rhi::Device& device, jobs::Scheduler& scheduler, rhi::Format colorFormat,
                   rhi::Format depthFormat, std::span<const std::uint32_t> vertexShader,
                   std::span<const std::uint32_t> fragmentShader)
    : scheduler_(scheduler),
      pass_(device, colorFormat, depthFormat, vertexShader, fragmentShader),
      device_(device),
      uploader_(device),
      textureUploader_(device) {}

Renderer::~Renderer() {
    // Engine이 프레임 루프를 먼저 파괴하며 fence와 waitIdle을 마친 뒤에 부른다.
    const MeshRegistryStats meshStats = meshes_.stats();
    meshes_.clear(device_);

    const TextureRegistryStats textureStats = textures_.stats();
    textures_.clear(device_);

    // clear()가 모든 GPU 버퍼를 파괴했는지 확인한다. 여기서 0이 아니면 소유자가 남은 것이다.
    NXT_ASSERT(meshes_.stats().count == 0);
    NXT_ASSERT(meshes_.stats().gpuBytes == 0);
    NXT_ASSERT(textures_.stats().count == 0);
    NXT_ASSERT(textures_.stats().gpuBytes == 0);
    NXT_LOG_INFO(Renderer, Mesh, "gpu meshes cleared: count={} bytes={}", meshStats.count, meshStats.gpuBytes);
    NXT_LOG_INFO(Renderer, Texture, "gpu textures cleared: count={} bytes={}", textureStats.count,
                 textureStats.gpuBytes);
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

    pass_.record(encoder, makeRenderPassDesc(context, kClearColor), context.drawList, context.viewProjection, meshes_);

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

    const TextureHandle handle = textures_.add(device_, std::move(*uploaded));
    if (!handle.valid()) {
        NXT_LOG_ERROR(Renderer, Texture, "texture registry is full");
        return {};
    }

    const GpuTexture* texture = textures_.find(handle);
    NXT_LOG_INFO(Renderer, Texture, "gpu texture ready: handle={} size={}x{} mips={} bytes={}", handle.index(),
                 texture->width, texture->height, texture->mipLevels, texture->gpuBytes);
    return handle;
}

void Renderer::destroyTexture(TextureHandle handle) noexcept {
    textures_.remove(device_, handle);
}

} // namespace nxt::renderer
