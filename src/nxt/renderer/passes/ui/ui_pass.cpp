#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/ui/ui_pass.hpp>

namespace nxt::renderer {

namespace {

struct alignas(16) UiPushConstants {
    float width{0.0f};
    float height{0.0f};
    float padding0{0.0f};
    float padding1{0.0f};
};

static_assert(sizeof(UiPushConstants) == 16);

constexpr std::uint32_t kUiPushConstantSize = static_cast<std::uint32_t>(sizeof(UiPushConstants));

} // namespace

UiPass::UiPass(const rhi::Device& device, const UiPassDesc& desc) : device_(device) {
    const bool shadersPresent = !desc.vertexShader.empty() && !desc.fragmentShader.empty();
    if (!desc.enabled || !shadersPresent) {
        if (desc.enabled) {
            NXT_LOG_WARN(Renderer, Passes, "UI requested but UI shaders are missing; pass disabled");
        }
        return;
    }
    NXT_ASSERT_MSG(desc.colorFormat != rhi::Format::Undefined, "UI 출력 색 형식이 정해지지 않았다.");
    NXT_ASSERT_MSG(desc.depthFormat != rhi::Format::Undefined, "UI 깊이 형식이 정해지지 않았다.");

    colorFormat_ = desc.colorFormat;
    depthFormat_ = desc.depthFormat;

    const std::array<rhi::DescriptorBinding, 1> bindings{{
        {.binding = 0, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
    }};
    descriptorLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    descriptorPool_ = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                             .maxSets = 1,
                                                             .combinedImageSamplers = 1,
                                                         });
    sampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                               .magFilter = rhi::Filter::Linear,
                                               .minFilter = rhi::Filter::Linear,
                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                               .addressU = rhi::AddressMode::ClampToEdge,
                                               .addressV = rhi::AddressMode::ClampToEdge,
                                           });
    textureUploader_ = std::make_unique<TextureUploader>(device_, descriptorLayout_, descriptorPool_, sampler_);

    const std::array<rhi::VertexBufferBinding, 1> vertexBindings{{
        {.binding = 0,
         .stride = static_cast<std::uint32_t>(sizeof(ui::UiVertex)),
         .inputRate = rhi::VertexInputRate::Vertex},
    }};
    const std::array<rhi::VertexAttribute, 3> attributes{{
        {.location = 0, .offset = 0, .format = rhi::Format::R32G32Sfloat, .binding = 0},
        {.location = 1, .offset = 8, .format = rhi::Format::R32G32Sfloat, .binding = 0},
        {.location = 2, .offset = 16, .format = rhi::Format::R8G8B8A8Unorm, .binding = 0},
    }};
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{descriptorLayout_};
    const std::array<rhi::PushConstantRange, 1> pushRanges{{
        {.stage = rhi::ShaderStage::Vertex, .offset = 0, .size = kUiPushConstantSize},
    }};

    const rhi::Shader vertex = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragment = rhi::createShader(device_, desc.fragmentShader);
    pipeline_ = rhi::createGraphicsPipeline(
        device_, rhi::GraphicsPipelineDesc{
                     .vertexShader = vertex,
                     .fragmentShader = fragment,
                     .vertexLayout = {.bindings = vertexBindings, .attributes = attributes},
                     .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
                     .colorFormat = colorFormat_,
                     .depthFormat = depthFormat_,
                     .depth = {.testEnabled = false, .writeEnabled = false},
                     .blendEnabled = true,
                     .pushConstants = pushRanges,
                     .descriptorSetLayouts = setLayouts,
                 });
    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, fragment);

    enabled_ = true;
    NXT_LOG_INFO(Renderer, Passes, "UI pass created: slots={}", kFrameUniformSlots);
}

UiPass::~UiPass() {
    destroy();
}

bool UiPass::setFontAtlas(const ui::UiFontAtlas& atlas) {
    if (!enabled_ || !atlas.valid() || !textureUploader_) {
        return false;
    }
    const TextureUploadData uploadData{
        .pixels = std::as_bytes(std::span{atlas.rgba.data(), atlas.rgba.size()}),
        .width = atlas.width,
        .height = atlas.height,
        .format = rhi::Format::R8G8B8A8Unorm,
    };
    std::optional<GpuTexture> uploaded = textureUploader_->upload(uploadData);
    if (!uploaded.has_value()) {
        NXT_LOG_ERROR(Renderer, Passes, "UI font atlas upload failed: {}x{}", atlas.width, atlas.height);
        return false;
    }
    if (fontAtlas_.has_value()) {
        fontAtlas_->destroy(device_, descriptorPool_);
    }
    fontAtlas_ = std::move(*uploaded);
    return true;
}

void UiPass::ensureGeometrySlot(GeometrySlot& slot, std::size_t vertexCount, std::size_t indexCount) {
    if (slot.vertices.buffer.valid() && (slot.vertexCapacity >= vertexCount)) {
        return;
    }
    destroyGeometrySlot(slot);
    const std::uint64_t bytes = std::max<std::uint64_t>(vertexCount, 256u) * sizeof(ui::UiVertex);
    slot.vertices = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = bytes,
                     .usage = rhi::BufferUsage::Vertex,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    slot.vertexCapacity = static_cast<std::uint32_t>(bytes / sizeof(ui::UiVertex));
    slot.vertexMapped = rhi::mapMemory(device_, slot.vertices.memory, 0, bytes);

    const std::uint64_t indexBytes = std::max<std::uint64_t>(indexCount, 256u) * sizeof(std::uint32_t);
    slot.indices = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = indexBytes,
                     .usage = rhi::BufferUsage::Index,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    slot.indexCapacity = static_cast<std::uint32_t>(indexBytes / sizeof(std::uint32_t));
    slot.indexMapped = rhi::mapMemory(device_, slot.indices.memory, 0, indexBytes);
    (void)indexCount;
}

void UiPass::destroyGeometrySlot(GeometrySlot& slot) noexcept {
    if (slot.vertexMapped != nullptr) {
        rhi::unmapMemory(device_, slot.vertices.memory);
        slot.vertexMapped = nullptr;
    }
    if (slot.indexMapped != nullptr) {
        rhi::unmapMemory(device_, slot.indices.memory);
        slot.indexMapped = nullptr;
    }
    if (slot.vertices.buffer.valid()) {
        rhi::destroyBuffer(device_, slot.vertices);
        slot.vertices = {};
    }
    if (slot.indices.buffer.valid()) {
        rhi::destroyBuffer(device_, slot.indices);
        slot.indices = {};
    }
    slot.vertexCapacity = 0;
    slot.indexCapacity = 0;
}

void UiPass::record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, std::uint32_t frameIndex,
                    const ui::UiDrawData& drawData) {
    if (!enabled_ || !fontAtlas_.has_value() || drawData.empty()) {
        return;
    }
    GeometrySlot& slot = slots_[slotForFrame(frameIndex)];
    ensureGeometrySlot(slot, drawData.vertices.size(), drawData.indices.size());
    if ((slot.vertexMapped == nullptr) || (slot.indexMapped == nullptr)) {
        return;
    }
    std::memcpy(slot.vertexMapped, drawData.vertices.data(), drawData.vertices.size() * sizeof(ui::UiVertex));
    std::memcpy(slot.indexMapped, drawData.indices.data(), drawData.indices.size() * sizeof(std::uint32_t));

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(pipeline_);
    encoder.bindDescriptorSet(fontAtlas_->descriptorSet, 0);
    const UiPushConstants push{
        .width = static_cast<float>(target.extent.width),
        .height = static_cast<float>(target.extent.height),
    };
    encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&push, 1}));
    encoder.setVertexBuffer(0, slot.vertices.buffer);
    encoder.setIndexBuffer(slot.indices.buffer, 0, rhi::IndexType::U32);

    for (const ui::UiDrawCommand& command : drawData.commands) {
        const ui::UiClipRect clip = ui::clampUiClipRect(command.clip, target.extent.width, target.extent.height);
        if ((clip.width <= 0) || (clip.height <= 0) || (command.indexCount == 0)) {
            continue;
        }
        encoder.setScissorRect(rhi::ScissorRect{clip.x, clip.y, static_cast<std::uint32_t>(clip.width),
                                                static_cast<std::uint32_t>(clip.height)});
        encoder.drawIndexed(command.indexCount, 1, command.indexOffset, static_cast<std::int32_t>(command.vertexOffset),
                            0);
    }
    encoder.endRenderPass();
}

void UiPass::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    for (GeometrySlot& slot : slots_) {
        destroyGeometrySlot(slot);
    }
    if (fontAtlas_.has_value()) {
        fontAtlas_->destroy(device_, descriptorPool_);
        fontAtlas_.reset();
    }
    textureUploader_.reset();
    if (pipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, pipeline_);
        pipeline_ = {};
    }
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    if (descriptorPool_.valid()) {
        rhi::destroyDescriptorPool(device_, descriptorPool_);
        descriptorPool_ = {};
    }
    if (descriptorLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, descriptorLayout_);
        descriptorLayout_ = {};
    }
    enabled_ = false;
}

} // namespace nxt::renderer
