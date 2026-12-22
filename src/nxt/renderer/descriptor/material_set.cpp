#include <bit>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/descriptor/material_set.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>

namespace nxt::renderer {

namespace {

constexpr MaterialData kFallbackMaterial{
    .baseColorFactor = math::Vec4{1.0f, 1.0f, 1.0f, 1.0f},
    .params = math::Vec4{0.0f, 1.0f, 0.0f, 0.0f},
};

constexpr MaterialKey kFallbackMaterialKey{
    .textureIndex = kInvalidBindlessIndex,
    .baseColorFactor = math::Vec4{1.0f, 1.0f, 1.0f, 1.0f},
    .metallic = 0.0f,
    .roughness = 1.0f,
    .useTexture = false,
};

[[nodiscard]]
bool sameFloat(float lhs, float rhs) noexcept {
    return std::bit_cast<std::uint32_t>(lhs) == std::bit_cast<std::uint32_t>(rhs);
}

} // namespace

bool MaterialKey::operator==(const MaterialKey& other) const noexcept {
    return (textureIndex == other.textureIndex) && sameFloat(baseColorFactor.x, other.baseColorFactor.x) &&
           sameFloat(baseColorFactor.y, other.baseColorFactor.y) &&
           sameFloat(baseColorFactor.z, other.baseColorFactor.z) &&
           sameFloat(baseColorFactor.w, other.baseColorFactor.w) && sameFloat(metallic, other.metallic) &&
           sameFloat(roughness, other.roughness) && (useTexture == other.useTexture);
}

BindlessMaterialSet::BindlessMaterialSet(const rhi::Device& device, BindlessHeap& heap, const rhi::Sampler& sampler)
    : device_{device}, heap_{heap}, sampler_{sampler} {
    const std::array<rhi::DescriptorBinding, 2> bindings{{
        rhi::DescriptorBinding{
            .binding = kBaseColorTextureBinding,
            .type = rhi::DescriptorType::CombinedImageSampler,
            .stage = rhi::ShaderStage::Fragment,
            .count = kBindlessTextureCapacity,
        },
        rhi::DescriptorBinding{
            .binding = kMaterialBufferBinding,
            .type = rhi::DescriptorType::UniformBuffer,
            .stage = rhi::ShaderStage::Fragment,
            .count = 1,
        },
    }};

    layout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    pool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{
                     .maxSets = static_cast<std::uint32_t>(kFrameUniformSlots),
                     .combinedImageSamplers = kBindlessTextureCapacity * static_cast<std::uint32_t>(kFrameUniformSlots),
                     .uniformBuffers = static_cast<std::uint32_t>(kFrameUniformSlots),
                 });

    // 인덱스 0은 fallback 재질로 예약한다.
    const BindlessAllocation fallback = heap_.allocate(BindlessDescriptorType::UniformBuffer);
    NXT_ASSERT_MSG(fallback.ok() && (fallback.index == 0), "fallback 재질 uniform 인덱스 0을 예약하지 못했다.");
    fallbackMaterialIndex_ = fallback.index;

    for (Lane& lane : lanes_) {
        lane.materialBuffer = rhi::createBuffer(
            device_, rhi::BufferDesc{
                         .size = kMaterialBufferSize,
                         .usage = rhi::BufferUsage::Uniform,
                         .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                     });
        lane.mapped = rhi::mapMemory(device_, lane.materialBuffer.memory, 0, kMaterialBufferSize);
        std::memset(lane.mapped, 0, kMaterialBufferSize);
        std::memcpy(lane.mapped, &kFallbackMaterial, sizeof(kFallbackMaterial));

        lane.keys[0] = MaterialKey{
            .textureIndex = kInvalidBindlessIndex,
            .baseColorFactor = kFallbackMaterialKey.baseColorFactor,
            .metallic = kFallbackMaterialKey.metallic,
            .roughness = kFallbackMaterialKey.roughness,
            .useTexture = false,
        };
        lane.activeIndices[0] = fallbackMaterialIndex_;
        lane.materialCount = 1;

        lane.set = rhi::allocateDescriptorSet(device_, pool_, layout_);
        rhi::updateUniformBuffer(device_, lane.set, kMaterialBufferBinding, lane.materialBuffer.buffer, 0,
                                 kMaterialBufferSize);
        ++descriptorUpdates_;
    }

    NXT_LOG_INFO(Renderer, Texture, "bindless material set created: textures={} materials={} lanes={}",
                 kBindlessTextureCapacity, kBindlessMaterialCapacity, kFrameUniformSlots);
}

BindlessMaterialSet::~BindlessMaterialSet() {
    for (Lane& lane : lanes_) {
        if (lane.mapped != nullptr) {
            rhi::unmapMemory(device_, lane.materialBuffer.memory);
            lane.mapped = nullptr;
        }
        if (lane.materialBuffer.buffer.valid()) {
            rhi::destroyBuffer(device_, lane.materialBuffer);
            lane.materialBuffer = {};
        }
    }
    if (pool_.valid()) {
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (layout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, layout_);
        layout_ = {};
    }
}

void BindlessMaterialSet::initializeFallbackTexture(const rhi::ImageView& fallbackView,
                                                    std::uint32_t fallbackIndex) {
    NXT_ASSERT_MSG(fallbackView.valid(), "fallback 텍스처 view가 유효하지 않다.");
    NXT_ASSERT_MSG(fallbackIndex < kBindlessTextureCapacity, "fallback 텍스처 인덱스가 배열 범위를 벗어났다.");

    fallbackView_ = fallbackView;
    fallbackTextureIndex_ = fallbackIndex;
    for (Lane& lane : lanes_) {
        lane.keys[0].textureIndex = fallbackIndex;
    }

    // 인덱스 0은 화이트 텍스처 업로드가 이미 기록했다. 나머지를 모두 fallback으로
    // 채워 두어 어떤 슬롯도 unbound 상태로 남지 않게 한다.
    for (std::uint32_t index = 0; index < kBindlessTextureCapacity; ++index) {
        writeTextureToAllLanes(index, fallbackView_);
    }
}

std::uint32_t BindlessMaterialSet::allocateTexture(const rhi::ImageView& view) {
    const BindlessAllocation allocation = heap_.allocate(BindlessDescriptorType::SampledImage);
    if (!allocation.ok() || (allocation.index >= kBindlessTextureCapacity)) {
        NXT_LOG_ERROR(Renderer, Texture, "bindless texture heap is full");
        if (allocation.ok()) {
            (void)heap_.free(BindlessDescriptorType::SampledImage, allocation.index);
        }
        return kInvalidBindlessIndex;
    }
    writeTextureToAllLanes(allocation.index, view);
    return allocation.index;
}

void BindlessMaterialSet::freeTexture(std::uint32_t index) noexcept {
    if ((index == kInvalidBindlessIndex) || (index >= kBindlessTextureCapacity)) {
        return;
    }
    (void)heap_.free(BindlessDescriptorType::SampledImage, index);
}

void BindlessMaterialSet::writeTextureToAllLanes(std::uint32_t index, const rhi::ImageView& view) {
    for (Lane& lane : lanes_) {
        rhi::updateCombinedImageSampler(device_, lane.set, kBaseColorTextureBinding, view, sampler_, index);
        ++descriptorUpdates_;
    }
}

void BindlessMaterialSet::beginFrame(std::size_t slot) noexcept {
    Lane& lane = lanes_[slot % lanes_.size()];
    // 테이블 0번은 fallback 재질이므로 유지하고, 1번 이상만 힙에 반환한다.
    for (std::uint32_t i = lane.materialCount; i > 1; --i) {
        const std::uint32_t index = lane.activeIndices[i - 1];
        const BindlessHeapError error = heap_.free(BindlessDescriptorType::UniformBuffer, index);
        NXT_ASSERT(error == BindlessHeapError::None);
        (void)error;
    }
    lane.materialCount = 1;
}

MaterialBinding BindlessMaterialSet::intern(std::size_t slot, const MaterialKey& key) {
    Lane& lane = lanes_[slot % lanes_.size()];

    for (std::uint32_t i = 0; i < lane.materialCount; ++i) {
        if (lane.keys[i] == key) {
            return MaterialBinding{
                .materialIndex = lane.activeIndices[i],
                .textureIndex = key.textureIndex,
                .useTexture = key.useTexture,
            };
        }
    }

    if (lane.materialCount >= kBindlessMaterialCapacity) {
        NXT_LOG_ERROR(Renderer, Texture, "bindless material array is full");
        return MaterialBinding{
            .materialIndex = fallbackMaterialIndex_,
            .textureIndex = fallbackTextureIndex_,
            .useTexture = false,
        };
    }

    const BindlessAllocation allocation = heap_.allocate(BindlessDescriptorType::UniformBuffer);
    if (!allocation.ok() || (allocation.index >= kBindlessMaterialCapacity)) {
        NXT_LOG_ERROR(Renderer, Texture, "bindless material heap is full");
        if (allocation.ok()) {
            (void)heap_.free(BindlessDescriptorType::UniformBuffer, allocation.index);
        }
        return MaterialBinding{
            .materialIndex = fallbackMaterialIndex_,
            .textureIndex = fallbackTextureIndex_,
            .useTexture = false,
        };
    }

    const MaterialData data{
        .baseColorFactor = key.baseColorFactor,
        .params = math::Vec4{key.metallic, key.roughness, key.useTexture ? 1.0f : 0.0f, 0.0f},
    };
    const std::uint32_t arrayIndex = allocation.index;
    NXT_ASSERT_MSG(arrayIndex < kBindlessMaterialCapacity, "재질 uniform 인덱스가 배열 범위를 벗어났다.");
    std::memcpy(static_cast<std::byte*>(lane.mapped) + (static_cast<std::size_t>(arrayIndex) * kMaterialDataSize),
                &data, sizeof(data));

    const std::uint32_t tableIndex = lane.materialCount++;
    lane.keys[tableIndex] = key;
    lane.activeIndices[tableIndex] = arrayIndex;

    return MaterialBinding{
        .materialIndex = arrayIndex,
        .textureIndex = key.textureIndex,
        .useTexture = key.useTexture,
    };
}

} // namespace nxt::renderer
