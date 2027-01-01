#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/mesh/mesh.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/scene/object_push_constants.hpp>
#include <nxt/renderer/passes/scene/scene_pass.hpp>
#include <nxt/renderer/passes/scene/scene_pass_internal.hpp>
#include <nxt/renderer/passes/scene/scene_shader_contract.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <span>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

using namespace scene_pass_internal;

void accountDraw(ScenePassStats& stats, std::uint32_t count, std::uint32_t instanceCount,
                 std::size_t subDraws = 1) noexcept {
    stats.draws += 1;
    stats.subDraws += subDraws;
    stats.vertices += static_cast<std::uint64_t>(count) * instanceCount;
    stats.instances += instanceCount;
}

void bindSceneSet(rhi::CommandEncoder& encoder, const rhi::DescriptorSet& set, std::uint32_t setIndex,
                  ScenePassStats& stats) {
    encoder.bindDescriptorSet(set, setIndex);
    ++stats.descriptorBinds;
}

[[nodiscard]]
rhi::DescriptorSet perTextureSetFor(const GpuTexture* texture, const ScenePassResources& resources) noexcept {
    if ((texture != nullptr) && texture->descriptorSet.valid()) {
        return texture->descriptorSet;
    }
    return resources.fallbackTextureSet;
}

[[nodiscard]]
PerTextureObjectPushConstants makePerTextureConstants(const math::Mat4& transform, const math::Vec4& color,
                                                      bool textured, float metallic, float roughness,
                                                      ObjectSpace space) noexcept {
    return PerTextureObjectPushConstants{
        .transform = transform,
        .color = color,
        .params =
            {
                textured ? 1.0f : 0.0f,
                metallic,
                roughness,
                (space == ObjectSpace::World) ? static_cast<float>(kObjectSpaceWorld)
                                              : static_cast<float>(kObjectSpaceClip),
            },
    };
}

/// @brief 오브젝트 하나에 bind·push할 재질 재료이다. 모드에 따라 한쪽만 채운다.
struct ObjectRecord {
    ObjectPushConstants bindlessConstants{};
    PerTextureObjectPushConstants perTextureConstants{};
    rhi::DescriptorSet textureSet{};
};

[[nodiscard]]
ObjectRecord makeObjectRecord(bool bindless, const WorldObject& object, const GpuTexture* texture,
                              const ScenePassResources& resources, std::size_t frameSlot) {
    ObjectRecord record{};
    if (bindless) {
        const bool textured = (texture != nullptr) && (texture->bindlessIndex != kInvalidBindlessIndex);
        const MaterialKey materialKey{
            .textureIndex = textured ? texture->bindlessIndex : resources.materials->fallbackTextureIndex(),
            .baseColorFactor = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f},
            .metallic = object.metallic,
            .roughness = object.roughness,
            .useTexture = textured,
        };
        const MaterialBinding binding = resources.materials->intern(frameSlot, materialKey);
        record.bindlessConstants = ObjectPushConstants{
            .transform = object.model,
            .indices =
                {
                    binding.textureIndex,
                    binding.materialIndex,
                    (object.space == ObjectSpace::World) ? kObjectSpaceWorld : kObjectSpaceClip,
                    0u,
                },
        };
    } else {
        const bool textured = (texture != nullptr) && texture->descriptorSet.valid();
        record.textureSet = perTextureSetFor(texture, resources);
        record.perTextureConstants =
            makePerTextureConstants(object.model, math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f},
                                    textured, object.metallic, object.roughness, object.space);
    }
    return record;
}

/// @brief 파이프라인·descriptor set·정점 버퍼 bind 캐시이다.
struct PipelineBindingState {
    const rhi::GraphicsPipeline* pipeline{nullptr};
    const GpuMeshEntry* entry{nullptr};
    bool frameSetBound{false};
    bool shadowSetBound{false};
    bool postProcessSetBound{false};
    bool objectRecordSetBound{false};
    bool iblSetBound{false};
    bool materialSetBound{false};
    rhi::DescriptorSet textureSet{};
};

void bindFrameAndShadowSets(rhi::CommandEncoder& encoder, const ScenePassResources& resources,
                            const rhi::DescriptorSet& frameSet, ScenePassStats& stats, PipelineBindingState& state) {
    if (!state.frameSetBound) {
        bindSceneSet(encoder, frameSet, kFrameUniformSet, stats);
        state.frameSetBound = true;
        ++stats.frameSetBinds;
    }
    if (!state.shadowSetBound) {
        bindSceneSet(encoder, resources.shadowParamsSet, kShadowParamsSet, stats);
        state.shadowSetBound = true;
    }
    if (!state.postProcessSetBound) {
        bindSceneSet(encoder, resources.postProcessSet, kPostProcessOutputSet, stats);
        state.postProcessSetBound = true;
    }
    if (!state.iblSetBound && resources.iblSet.valid()) {
        bindSceneSet(encoder, resources.iblSet, kIblSet, stats);
        state.iblSetBound = true;
    }
}

void bindObjectMaterialSet(bool bindless, rhi::CommandEncoder& encoder, const rhi::DescriptorSet& materialSet,
                           const rhi::DescriptorSet& textureSet, ScenePassStats& stats, PipelineBindingState& state) {
    if (bindless) {
        if (!state.materialSetBound) {
            bindSceneSet(encoder, materialSet, kBaseColorTextureSet, stats);
            state.materialSetBound = true;
            ++stats.materialBinds;
        }
    } else if (state.textureSet != textureSet) {
        bindSceneSet(encoder, textureSet, kBaseColorTextureSet, stats);
        state.textureSet = textureSet;
        ++stats.materialBinds;
    }
}

void pushObjectConstants(bool bindless, rhi::CommandEncoder& encoder, const ObjectRecord& record) {
    if (bindless) {
        encoder.pushConstants(rhi::ShaderStage::VertexFragment, std::as_bytes(std::span{&record.bindlessConstants, 1}));
    } else {
        encoder.pushConstants(rhi::ShaderStage::VertexFragment,
                              std::as_bytes(std::span{&record.perTextureConstants, 1}));
    }
}

template <typename Constants>
void recordMultiDrawBatch(rhi::CommandEncoder& encoder, const GpuMeshEntry* entry, std::size_t count,
                          const std::vector<Constants>& constants, ScenePassStats& stats) {
    if ((entry != nullptr) && entry->draw.indexed()) {
        std::vector<rhi::DrawIndexedCommand> commands;
        commands.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            commands.push_back(rhi::DrawIndexedCommand{
                .indexCount = entry->draw.indexCount,
                .instanceCount = 1,
                .firstIndex = entry->draw.firstIndex,
                .vertexOffset = entry->draw.vertexOffset,
                .firstInstance = 0,
                .pushConstants =
                    {
                        .stage = rhi::ShaderStage::VertexFragment,
                        .data = std::as_bytes(std::span<const Constants>{&constants[index], 1}),
                    },
            });
        }
        encoder.drawMultiIndexed(commands);
        stats.vertices += static_cast<std::uint64_t>(entry->draw.indexCount) * static_cast<std::uint64_t>(count);
    } else {
        const std::uint32_t vertexCount = (entry != nullptr) ? entry->draw.vertexCount : kUnitTriangleVertexCount;
        const std::uint32_t firstVertex = (entry != nullptr) ? entry->draw.firstVertex : 0u;

        std::vector<rhi::DrawCommand> commands;
        commands.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            commands.push_back(rhi::DrawCommand{
                .vertexCount = vertexCount,
                .instanceCount = 1,
                .firstVertex = firstVertex,
                .firstInstance = 0,
                .pushConstants =
                    {
                        .stage = rhi::ShaderStage::VertexFragment,
                        .data = std::as_bytes(std::span<const Constants>{&constants[index], 1}),
                    },
            });
        }
        encoder.drawMulti(commands);
        stats.vertices += static_cast<std::uint64_t>(vertexCount) * static_cast<std::uint64_t>(count);
    }

    stats.draws += 1;
    stats.subDraws += count;
    stats.instances += count;
}


} // namespace


void ScenePass::recordInstanced(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                const FrameContext& context, const ScenePassResources& resources,
                                const rhi::DescriptorSet& frameSet, std::size_t frameSlot,
                                const rhi::DescriptorSet& materialSet) const {
    const rhi::GraphicsPipeline* const unitPipeline =
        findPipeline(keyFor(PipelineKind::InstancedUnitTriangle, target.colorFormat));
    const rhi::GraphicsPipeline* const indexedPipeline =
        findPipeline(keyFor(PipelineKind::InstancedIndexedMesh, target.colorFormat));
    NXT_ASSERT_MSG(unitPipeline != nullptr, "instanced 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "instanced 메시 파이프라인이 없다.");

    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;

    const rhi::GraphicsPipeline* boundPipeline = nullptr;
    const GpuMeshEntry* boundEntry = nullptr;
    rhi::DescriptorSet boundTextureSet{};
    bool frameSetBound = false;
    bool shadowSetBound = false;
    bool postProcessSetBound = false;
    bool iblSetBound = false;
    bool materialSetBound = false;
    bool instanceBufferBound = false;
    bool unitVertexBound = false;

    for (const Batch& batch : context.batchList->batches()) {
        const GpuMeshEntry* entry =
            (batch.key.pipeline == BatchPipelineKind::IndexedMesh) ? meshes.find(batch.key.mesh) : nullptr;
        const bool useIndexed = (entry != nullptr);
        const rhi::GraphicsPipeline* pipeline = useIndexed ? indexedPipeline : unitPipeline;

        if (boundPipeline != pipeline) {
            encoder.setPipeline(*pipeline);
            boundPipeline = pipeline;
            boundEntry = nullptr;
            boundTextureSet = {};
            frameSetBound = false;
            shadowSetBound = false;
            postProcessSetBound = false;
            iblSetBound = false;
            materialSetBound = false;
            instanceBufferBound = false;
            unitVertexBound = false;
        }

        if (!frameSetBound) {
            bindSceneSet(encoder, frameSet, kFrameUniformSet, lastStats_);
            frameSetBound = true;
            ++lastStats_.frameSetBinds;
        }

        if (!shadowSetBound) {
            bindSceneSet(encoder, resources.shadowParamsSet, kShadowParamsSet, lastStats_);
            shadowSetBound = true;
        }

        if (!postProcessSetBound) {
            bindSceneSet(encoder, resources.postProcessSet, kPostProcessOutputSet, lastStats_);
            postProcessSetBound = true;
        }

        if (!iblSetBound && resources.iblSet.valid()) {
            bindSceneSet(encoder, resources.iblSet, kIblSet, lastStats_);
            iblSetBound = true;
        }

        if (useIndexed) {
            if (boundEntry != entry) {
                encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
                if (entry->draw.indexed()) {
                    encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
                }
                boundEntry = entry;
                unitVertexBound = false;
            }
        } else if (!unitVertexBound) {
            encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
            unitVertexBound = true;
            boundEntry = nullptr;
        }

        if (!instanceBufferBound) {
            encoder.setVertexBuffer(kInstanceBinding, resources.instanceUpload.buffer);
            instanceBufferBound = true;
        }

        const GpuTexture* texture = batch.key.texture.valid() ? textures.find(batch.key.texture) : nullptr;
        if (bindless_) {
            NXT_ASSERT_MSG(resources.materials != nullptr, "bindless 경로에는 재질 세트가 필요하다.");
            if (!materialSetBound) {
                bindSceneSet(encoder, materialSet, kBaseColorTextureSet, lastStats_);
                materialSetBound = true;
                ++lastStats_.materialBinds;
            }

            const bool textured = (texture != nullptr) && (texture->bindlessIndex != kInvalidBindlessIndex);
            const MaterialKey materialKey{
                .textureIndex = textured ? texture->bindlessIndex : resources.materials->fallbackTextureIndex(),
                .baseColorFactor = batch.key.baseColorFactor,
                .metallic = batch.key.metallic,
                .roughness = batch.key.roughness,
                .useTexture = textured,
            };
            const MaterialBinding binding = resources.materials->intern(frameSlot, materialKey);
            const ObjectPushConstants constants{
                .transform = math::Mat4{},
                .indices =
                    {
                        binding.textureIndex,
                        binding.materialIndex,
                        (batch.key.space == ObjectSpace::World) ? kObjectSpaceWorld : kObjectSpaceClip,
                        0u,
                    },
            };
            encoder.pushConstants(rhi::ShaderStage::VertexFragment, std::as_bytes(std::span{&constants, 1}));
        } else {
            const bool textured = (texture != nullptr) && texture->descriptorSet.valid();
            const rhi::DescriptorSet descriptorSet = perTextureSetFor(texture, resources);
            if (boundTextureSet != descriptorSet) {
                bindSceneSet(encoder, descriptorSet, kBaseColorTextureSet, lastStats_);
                boundTextureSet = descriptorSet;
                ++lastStats_.materialBinds;
            }
            const PerTextureObjectPushConstants constants =
                makePerTextureConstants(math::Mat4{}, batch.key.baseColorFactor, textured, batch.key.metallic,
                                        batch.key.roughness, batch.key.space);
            encoder.pushConstants(rhi::ShaderStage::VertexFragment, std::as_bytes(std::span{&constants, 1}));
        }

        const std::uint32_t instanceCount = static_cast<std::uint32_t>(batch.instanceCount);
        const std::uint32_t firstInstance = static_cast<std::uint32_t>(batch.firstInstance);

        if (useIndexed) {
            if (entry->draw.indexed()) {
                encoder.drawIndexed(entry->draw.indexCount, instanceCount, entry->draw.firstIndex,
                                    entry->draw.vertexOffset, firstInstance);
            } else {
                encoder.draw(entry->draw.vertexCount, instanceCount, entry->draw.firstVertex, firstInstance);
            }
        } else {
            encoder.draw(kUnitTriangleVertexCount, instanceCount, 0, firstInstance);
        }

        const std::uint32_t submittedCount =
            useIndexed ? (entry->draw.indexed() ? entry->draw.indexCount : entry->draw.vertexCount)
                       : kUnitTriangleVertexCount;
        accountDraw(lastStats_, submittedCount, instanceCount);
    }
}

void ScenePass::recordPerObject(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                const FrameContext& context, const ScenePassResources& resources,
                                const rhi::DescriptorSet& frameSet, std::size_t frameSlot,
                                const rhi::DescriptorSet& materialSet, bool indirect) const {
    if (indirect) {
        NXT_ASSERT_MSG(resources.indirectReady, "간접 경로 자원이 준비되지 않았다.");
    }
    const rhi::GraphicsPipeline* const unitPipeline =
        findPipeline(keyFor(PipelineKind::UnitTriangle, target.colorFormat));
    const rhi::GraphicsPipeline* const indexedPipeline =
        findPipeline(keyFor(PipelineKind::IndexedMesh, target.colorFormat));
    NXT_ASSERT_MSG(unitPipeline != nullptr, "씬 패스의 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "씬 패스의 메시 파이프라인이 없다.");

    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;

    PipelineBindingState state{};
    std::size_t plainOrdinal = 0;
    std::size_t indexedOrdinal = 0;

    for (const WorldObject* object : context.drawList) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);
        const GpuTexture* texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
        const ObjectRecord materialRecord = makeObjectRecord(bindless_, *object, texture, resources, frameSlot);
        const rhi::GraphicsPipeline* const pipeline = (entry != nullptr) ? indexedPipeline : unitPipeline;

        if (state.pipeline != pipeline) {
            encoder.setPipeline(*pipeline);
            state = PipelineBindingState{};
            state.pipeline = pipeline;
            if (entry == nullptr) {
                encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
            }
        }

        bindFrameAndShadowSets(encoder, resources, frameSet, lastStats_, state);

        if ((entry != nullptr) && (state.entry != entry)) {
            encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
            if (entry->draw.indexed()) {
                encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
            }
            state.entry = entry;
        }

        bindObjectMaterialSet(bindless_, encoder, materialSet, materialRecord.textureSet, lastStats_, state);
        pushObjectConstants(bindless_, encoder, materialRecord);

        if (indirect) {
            if ((entry != nullptr) && entry->draw.indexed()) {
                const IndirectGpuView& indirectView = resources.indirectIndexedDraw;
                NXT_ASSERT_MSG(indirectView.valid() && (indexedOrdinal < indirectView.count),
                               "인덱스 간접 draw ordinal이 기록 범위를 넘었다.");
                const std::uint64_t byteOffset =
                    indirectView.byteOffset + static_cast<std::uint64_t>(indexedOrdinal) * indirectView.stride;
                encoder.drawIndexedIndirect(indirectView.buffer, byteOffset, 1, indirectView.stride);
                ++indexedOrdinal;
                accountDraw(lastStats_, entry->draw.indexCount, 1u);
            } else {
                const IndirectGpuView& indirectView = resources.indirectDraw;
                NXT_ASSERT_MSG(indirectView.valid() && (plainOrdinal < indirectView.count),
                               "비인덱스 간접 draw ordinal이 기록 범위를 넘었다.");
                const std::uint64_t byteOffset =
                    indirectView.byteOffset + static_cast<std::uint64_t>(plainOrdinal) * indirectView.stride;
                encoder.drawIndirect(indirectView.buffer, byteOffset, 1, indirectView.stride);
                ++plainOrdinal;
                const std::uint32_t vertexCount =
                    (entry != nullptr) ? entry->draw.vertexCount : kUnitTriangleVertexCount;
                accountDraw(lastStats_, vertexCount, 1u);
            }
            ++lastStats_.indirectDraws;
        } else if (entry != nullptr) {
            if (entry->draw.indexed()) {
                encoder.drawIndexed(entry->draw.indexCount, 1, entry->draw.firstIndex, entry->draw.vertexOffset, 0);
            } else {
                encoder.draw(entry->draw.vertexCount, 1, entry->draw.firstVertex, 0);
            }
            accountDraw(lastStats_, entry->draw.indexed() ? entry->draw.indexCount : entry->draw.vertexCount, 1u);
        } else {
            encoder.draw(kUnitTriangleVertexCount, 1, 0, 0);
            accountDraw(lastStats_, kUnitTriangleVertexCount, 1u);
        }
    }

    if (indirect) {
        NXT_ASSERT_MSG(plainOrdinal == resources.indirectDraw.count,
                       "비인덱스 간접 draw 수가 기록된 인수 수와 다르다.");
        NXT_ASSERT_MSG(indexedOrdinal == resources.indirectIndexedDraw.count,
                       "인덱스 간접 draw 수가 기록된 인수 수와 다르다.");
    }
}

void ScenePass::recordGpuCull(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                              const FrameContext& context, const ScenePassResources& resources,
                              const rhi::DescriptorSet& frameSet, std::size_t frameSlot,
                              const rhi::DescriptorSet& materialSet) const {
    (void)context;
    NXT_ASSERT_MSG(resources.sourcePlainDraw.valid(), "GPU cull 소스 인덱스 인수 버퍼가 없다.");
    NXT_ASSERT_MSG(resources.sourceIndexedDraw.valid(), "GPU cull 소스 인덱스 간접 인수 버퍼가 없다.");

    const rhi::GraphicsPipeline* const unitPipeline =
        findPipeline(keyFor(PipelineKind::UnitTriangle, target.colorFormat));
    const rhi::GraphicsPipeline* const indexedPipeline =
        findPipeline(keyFor(PipelineKind::IndexedMesh, target.colorFormat));
    NXT_ASSERT_MSG(unitPipeline != nullptr, "GPU cull 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "GPU cull 메시 파이프라인이 없다.");

    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;

    PipelineBindingState state{};
    const std::span<const WorldObject> objects = resources.gpuCullObjects;
    for (std::size_t sourceIndex = 0; sourceIndex < objects.size(); ++sourceIndex) {
        const WorldObject& object = objects[sourceIndex];
        const GpuMeshEntry* entry = meshes.find(object.mesh);
        const GpuTexture* texture = object.texture.valid() ? textures.find(object.texture) : nullptr;
        const ObjectRecord materialRecord = makeObjectRecord(bindless_, object, texture, resources, frameSlot);
        const rhi::GraphicsPipeline* const pipeline = (entry != nullptr) ? indexedPipeline : unitPipeline;

        if (state.pipeline != pipeline) {
            encoder.setPipeline(*pipeline);
            state = PipelineBindingState{};
            state.pipeline = pipeline;
            if (entry == nullptr) {
                encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
            }
        }

        bindFrameAndShadowSets(encoder, resources, frameSet, lastStats_, state);
        if ((entry != nullptr) && (state.entry != entry)) {
            encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
            if (entry->draw.indexed()) {
                encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
            }
            state.entry = entry;
        }

        bindObjectMaterialSet(bindless_, encoder, materialSet, materialRecord.textureSet, lastStats_, state);
        pushObjectConstants(bindless_, encoder, materialRecord);

        if ((entry != nullptr) && entry->draw.indexed()) {
            const std::uint64_t byteOffset =
                resources.sourceIndexedDraw.byteOffset +
                static_cast<std::uint64_t>(sourceIndex) * resources.sourceIndexedDraw.stride;
            encoder.drawIndexedIndirect(resources.sourceIndexedDraw.buffer, byteOffset, 1,
                                        resources.sourceIndexedDraw.stride);
            accountDraw(lastStats_, entry->draw.indexCount, 1u);
        } else {
            const std::uint64_t byteOffset = resources.sourcePlainDraw.byteOffset +
                                             static_cast<std::uint64_t>(sourceIndex) * resources.sourcePlainDraw.stride;
            encoder.drawIndirect(resources.sourcePlainDraw.buffer, byteOffset, 1, resources.sourcePlainDraw.stride);
            const std::uint32_t vertexCount = (entry != nullptr) ? entry->draw.vertexCount : kUnitTriangleVertexCount;
            accountDraw(lastStats_, vertexCount, 1u);
        }
        ++lastStats_.indirectDraws;
    }
}

void ScenePass::recordMultiIndirect(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                    const FrameContext& context, const ScenePassResources& resources,
                                    const rhi::DescriptorSet& frameSet, std::size_t frameSlot,
                                    const rhi::DescriptorSet& materialSet) const {
    (void)context;
    (void)frameSlot;
    NXT_ASSERT_MSG(resources.objectRecordSet.valid(), "다중 간접 draw 오브젝트 레코드 set이 없다.");
    NXT_ASSERT_MSG(resources.multiCountBuffer.valid(), "다중 간접 draw count 버퍼가 없다.");

    const rhi::GraphicsPipeline* const unitPipeline =
        findPipeline(keyFor(PipelineKind::MultiIndirectUnitTriangle, target.colorFormat));
    const rhi::GraphicsPipeline* const indexedPipeline =
        findPipeline(keyFor(PipelineKind::MultiIndirectIndexedMesh, target.colorFormat));
    NXT_ASSERT_MSG(unitPipeline != nullptr, "다중 간접 draw 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "다중 간접 draw 메시 파이프라인이 없다.");

    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;
    const std::span<const IndirectMultiDrawSegment> segments = resources.multiSegments;

    PipelineBindingState state{};
    for (std::size_t segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
        const IndirectMultiDrawSegment& segment = segments[segmentIndex];
        const GpuMeshEntry* entry = segment.mesh.valid() ? meshes.find(segment.mesh) : nullptr;
        const rhi::GraphicsPipeline* const pipeline = (entry != nullptr) ? indexedPipeline : unitPipeline;

        if (state.pipeline != pipeline) {
            encoder.setPipeline(*pipeline);
            state = PipelineBindingState{};
            state.pipeline = pipeline;
            if (entry == nullptr) {
                encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
            }
        }

        bindFrameAndShadowSets(encoder, resources, frameSet, lastStats_, state);
        if (!state.objectRecordSetBound) {
            bindSceneSet(encoder, resources.objectRecordSet, kObjectRecordSet, lastStats_);
            state.objectRecordSetBound = true;
        }

        if ((entry != nullptr) && (state.entry != entry)) {
            encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
            if (entry->draw.indexed()) {
                encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
            }
            state.entry = entry;
        }

        const GpuTexture* texture = segment.texture.valid() ? textures.find(segment.texture) : nullptr;
        const rhi::DescriptorSet textureSet = bindless_ ? rhi::DescriptorSet{} : perTextureSetFor(texture, resources);
        bindObjectMaterialSet(bindless_, encoder, materialSet, textureSet, lastStats_, state);

        const IndirectDrawConstants constants{.recordBase = segment.firstSource};
        encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&constants, 1}));

        const IndirectGpuView& indirectView =
            (segment.drawKind == 0u) ? resources.multiPlainDraw : resources.multiIndexedDraw;
        NXT_ASSERT_MSG(indirectView.valid(), "다중 간접 draw 인수 뷰가 유효하지 않다.");
        NXT_ASSERT_MSG(segment.sourceCount > 0u, "다중 간접 draw 구간의 소스 수가 0이다.");
        const std::uint64_t byteOffset =
            indirectView.byteOffset + static_cast<std::uint64_t>(segment.firstSource) * indirectView.stride;
        const std::uint64_t countOffset =
            static_cast<std::uint64_t>(kIndirectMultiCountHeader + segmentIndex) * sizeof(std::uint32_t);
        if (segment.drawKind == 0u) {
            encoder.drawIndirectCount(indirectView.buffer, byteOffset, resources.multiCountBuffer, countOffset,
                                      segment.sourceCount, indirectView.stride);
        } else {
            encoder.drawIndexedIndirectCount(indirectView.buffer, byteOffset, resources.multiCountBuffer, countOffset,
                                             segment.sourceCount, indirectView.stride);
        }

        const std::uint32_t vertexCount =
            (entry != nullptr) ? (entry->draw.indexed() ? entry->draw.indexCount : entry->draw.vertexCount)
                               : kUnitTriangleVertexCount;
        lastStats_.vertices += static_cast<std::uint64_t>(vertexCount) * segment.sourceCount;
        lastStats_.instances += segment.sourceCount;
        lastStats_.subDraws += segment.sourceCount;
        lastStats_.draws += 1;
        lastStats_.indirectDraws += 1;
    }
}

void ScenePass::recordMultiDraw(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                const FrameContext& context, const ScenePassResources& resources,
                                const rhi::DescriptorSet& frameSet, std::size_t frameSlot,
                                const rhi::DescriptorSet& materialSet) const {
    if (bindless_) {
        NXT_ASSERT_MSG(resources.materials != nullptr, "bindless 경로에는 재질 세트가 필요하다.");
    }
    const rhi::GraphicsPipeline* const unitPipeline =
        findPipeline(keyFor(PipelineKind::UnitTriangle, target.colorFormat));
    const rhi::GraphicsPipeline* const indexedPipeline =
        findPipeline(keyFor(PipelineKind::IndexedMesh, target.colorFormat));
    NXT_ASSERT_MSG(unitPipeline != nullptr, "씬 패스의 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "씬 패스의 메시 파이프라인이 없다.");

    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;
    const std::span<const WorldObject* const> objects = context.drawList;

    PipelineBindingState state{};
    std::size_t begin = 0;
    while (begin < objects.size()) {
        const WorldObject* const firstObject = objects[begin];
        const GpuMeshEntry* const entry = meshes.find(firstObject->mesh);
        const GpuTexture* const firstTexture =
            firstObject->texture.valid() ? textures.find(firstObject->texture) : nullptr;
        const rhi::DescriptorSet runTextureSet =
            bindless_ ? rhi::DescriptorSet{} : perTextureSetFor(firstTexture, resources);

        // 같은 pipeline·vertex/index buffer를 쓰는 연속 구간만 묶는다.
        // bindless off에서는 set 1 descriptor set이 바뀌면 번들도 나눈다.
        // draw 순서를 바꾸지 않으므로 깊이 off/on 모두 기존 per-object와 동일한다.
        std::size_t end = begin + 1;
        while (end < objects.size()) {
            if (meshes.find(objects[end]->mesh) != entry) {
                break;
            }
            if (!bindless_) {
                const WorldObject* const object = objects[end];
                const GpuTexture* const texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
                if (perTextureSetFor(texture, resources) != runTextureSet) {
                    break;
                }
            }
            ++end;
        }

        const rhi::GraphicsPipeline* const pipeline = (entry != nullptr) ? indexedPipeline : unitPipeline;
        if (state.pipeline != pipeline) {
            encoder.setPipeline(*pipeline);
            state = PipelineBindingState{};
            state.pipeline = pipeline;
        }
        bindFrameAndShadowSets(encoder, resources, frameSet, lastStats_, state);
        bindObjectMaterialSet(bindless_, encoder, materialSet, runTextureSet, lastStats_, state);

        if (entry != nullptr) {
            encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
            if (entry->draw.indexed()) {
                encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
            }
        } else {
            encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
        }

        const std::size_t count = end - begin;
        if (bindless_) {
            std::vector<ObjectPushConstants> constants;
            constants.reserve(count);
            for (std::size_t index = begin; index < end; ++index) {
                const WorldObject* const object = objects[index];
                const GpuTexture* const texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
                constants.push_back(makeObjectRecord(true, *object, texture, resources, frameSlot).bindlessConstants);
            }
            recordMultiDrawBatch(encoder, entry, count, constants, lastStats_);
        } else {
            std::vector<PerTextureObjectPushConstants> constants;
            constants.reserve(count);
            for (std::size_t index = begin; index < end; ++index) {
                const WorldObject* const object = objects[index];
                const GpuTexture* const texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
                constants.push_back(
                    makeObjectRecord(false, *object, texture, resources, frameSlot).perTextureConstants);
            }
            recordMultiDrawBatch(encoder, entry, count, constants, lastStats_);
        }

        begin = end;
    }
}

void ScenePass::record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, const FrameContext& context,
                       const ScenePassResources& resources) const {
    lastStats_ = ScenePassStats{};
    const std::size_t pipelineCreationsAtStart = pipelineCreations_;
    if (bindless_) {
        NXT_ASSERT_MSG(resources.materials != nullptr, "bindless 경로에는 재질 세트가 필요하다.");
    }

    encoder.beginRenderPass(target);

    const std::span<const WorldObject* const> objects = context.drawList;
    const bool useMultiIndirect = resources.multiIndirectReady && !resources.multiSegments.empty();
    const bool hasInstancedPipelines =
        (findPipeline(keyFor(PipelineKind::InstancedUnitTriangle, target.colorFormat)) != nullptr) &&
        (findPipeline(keyFor(PipelineKind::InstancedIndexedMesh, target.colorFormat)) != nullptr);
    const bool useInstanced = (context.batchList != nullptr) && resources.instanceUpload.valid() &&
                              (resources.instanceUpload.count == context.batchList->instanceCount()) &&
                              !context.batchList->batches().empty() && hasInstancedPipelines;

    if (!objects.empty() || useInstanced || useMultiIndirect || resources.gpuCullReady) {
        encoder.setViewport(target.extent);
        encoder.setScissor(target.extent);
    }

    // 프레임 공통 uniform은 레인 슬롯에 한 번만 쓴다. 슬롯을 다시 쓰는 시점에는 그 레인의
    // 이전 제출이 fence로 끝나 있으므로 in-flight 제출과 경쟁하지 않는다.
    const std::size_t frameSlot = static_cast<std::size_t>(context.frameIndex) % kFrameUniformSlots;
    rhi::DescriptorSet materialSet{};
    if (bindless_) {
        resources.materials->beginFrame(frameSlot);
        materialSet = resources.materials->setForSlot(frameSlot);
    }
    FrameUniforms frameUniforms = makeFrameUniforms(context);
    frameUniforms.ambient.w = needsChannelSwap(target.colorFormat, context.colorFormat) ? 1.0f : 0.0f;
    frameUniforms.cameraPosition.w = resources.iblMaxLod;
    std::memcpy(frameUniformMapped_[frameSlot], &frameUniforms, sizeof(frameUniforms));
    const rhi::DescriptorSet frameSet = frameUniformSets_[frameSlot];

    if (useMultiIndirect) {
        recordMultiIndirect(encoder, target, context, resources, frameSet, frameSlot, materialSet);
        lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;
        encoder.endRenderPass();
        return;
    }

    if (resources.gpuCullReady && !resources.gpuCullObjects.empty()) {
        recordGpuCull(encoder, target, context, resources, frameSet, frameSlot, materialSet);
        lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;
        encoder.endRenderPass();
        return;
    }

    if (context.indirect && resources.indirectReady) {
        recordPerObject(encoder, target, context, resources, frameSet, frameSlot, materialSet, true);
        lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;
        encoder.endRenderPass();
        return;
    }

    if (context.multiDraw) {
        recordMultiDraw(encoder, target, context, resources, frameSet, frameSlot, materialSet);
        lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;
        encoder.endRenderPass();
        return;
    }

    if (useInstanced) {
        recordInstanced(encoder, target, context, resources, frameSet, frameSlot, materialSet);
        lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;
        encoder.endRenderPass();
        return;
    }

    recordPerObject(encoder, target, context, resources, frameSet, frameSlot, materialSet, false);

    lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;

    encoder.endRenderPass();
}

} // namespace nxt::renderer
