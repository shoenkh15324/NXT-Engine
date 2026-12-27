#include <algorithm>
#include <cstddef>
#include <nxt/renderer/scene/batch_list.hpp>

namespace nxt::renderer {

namespace {

/// @brief SceneProxy 하나에서 배치 키를 만든다.
[[nodiscard]]
constexpr BatchKey makeBatchKey(const SceneProxy& object) noexcept {
    return BatchKey{
        .mesh = object.mesh,
        .texture = object.texture,
        .baseColorFactor = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f},
        .metallic = object.metallic,
        .roughness = object.roughness,
        .space = object.space,
        .pipeline = object.mesh.valid() ? BatchPipelineKind::IndexedMesh : BatchPipelineKind::UnitTriangle,
    };
}

} // namespace

void BatchList::clear() noexcept {
    batches_.clear();
    instances_.clear();
    objectBatches_.clear();
    cursors_.clear();

    ++stamp_;
    if (stamp_ == 0) {
        stamp_ = 1;
        for (TableSlot& slot : table_) {
            slot.stamp = 0;
        }
    }
}

std::size_t BatchList::batchCount() const noexcept {
    return batches_.size();
}

std::size_t BatchList::instanceCount() const noexcept {
    return instances_.size();
}

std::span<const Batch> BatchList::batches() const noexcept {
    return {batches_.data(), batches_.size()};
}

std::span<const InstanceData> BatchList::instances() const noexcept {
    return {instances_.data(), instances_.size()};
}

std::span<const InstanceData> BatchList::instancesOf(const Batch& batch) const noexcept {
    if (batch.instanceCount == 0) {
        return {};
    }
    return {instances_.data() + batch.firstInstance, batch.instanceCount};
}

double BatchList::medianInstancesPerDraw() const {
    if (batches_.empty()) {
        return 0.0;
    }

    medianScratch_.clear();
    medianScratch_.reserve(batches_.size());
    for (const Batch& batch : batches_) {
        medianScratch_.push_back(batch.instanceCount);
    }

    const std::size_t middleIndex = medianScratch_.size() / 2;
    const auto middle = medianScratch_.begin() + static_cast<std::ptrdiff_t>(middleIndex);
    std::nth_element(medianScratch_.begin(), middle, medianScratch_.end());
    const double upper = static_cast<double>(*middle);
    if ((medianScratch_.size() % 2) != 0) {
        return upper;
    }

    const double lower = static_cast<double>(*std::max_element(medianScratch_.begin(), middle));
    return 0.5 * (lower + upper);
}

void BatchList::rehash(std::size_t newCapacity) {
    table_.assign(newCapacity, TableSlot{});
    const std::size_t mask = newCapacity - 1;
    for (std::size_t index = 0; index < batches_.size(); ++index) {
        const BatchKey& key = batches_[index].key;
        std::size_t slot = BatchKeyHash{}(key)&mask;
        while (table_[slot].stamp == stamp_) {
            slot = (slot + 1) & mask;
        }
        table_[slot] = TableSlot{
            .key = key,
            .batchIndex = index,
            .stamp = stamp_,
        };
    }
}

void BatchList::ensureTable(std::size_t nextBatchCount) {
    if (table_.empty()) {
        rehash(16);
        return;
    }

    // 75% 이상 차면 두 배로 늘린다. 배치 수가 늘어날 때만 재할당된다.
    if ((nextBatchCount * 4) > (table_.size() * 3)) {
        rehash(table_.size() * 2);
    }
}

std::size_t BatchList::findOrAddBatch(const BatchKey& key) {
    ensureTable(batches_.size() + 1);
    const std::size_t mask = table_.size() - 1;
    std::size_t slot = BatchKeyHash{}(key)&mask;

    while (table_[slot].stamp == stamp_) {
        if (table_[slot].key == key) {
            return table_[slot].batchIndex;
        }
        slot = (slot + 1) & mask;
    }

    const std::size_t index = batches_.size();
    batches_.push_back(Batch{.key = key});
    table_[slot] = TableSlot{
        .key = key,
        .batchIndex = index,
        .stamp = stamp_,
    };
    return index;
}

void buildBatches(std::span<const WorldObject* const> visible, BatchList& output) {
    output.clear();
    output.objectBatches_.reserve(visible.size());
    if (visible.empty()) {
        return;
    }

    // 1차 훑기: 첫 등장 순서로 배치를 만들고 오브젝트별 배치 인덱스를 기록한다.
    for (const WorldObject* object : visible) {
        const BatchKey key = makeBatchKey(*object);
        const std::size_t batchIndex = output.findOrAddBatch(key);
        output.objectBatches_.push_back(static_cast<std::uint32_t>(batchIndex));
        ++output.batches_[batchIndex].instanceCount;
    }

    // 배치별 인스턴스 범위를 연속으로 배정한다.
    std::size_t offset = 0;
    output.cursors_.resize(output.batches_.size());
    for (std::size_t index = 0; index < output.batches_.size(); ++index) {
        Batch& batch = output.batches_[index];
        batch.firstInstance = offset;
        output.cursors_[index] = offset;
        offset += batch.instanceCount;
    }
    output.instances_.resize(offset);

    // 2차 훑기: 배치 안에서 visible(월드) 순서를 유지하며 인스턴스를 채운다.
    for (std::size_t index = 0; index < visible.size(); ++index) {
        const WorldObject& object = *visible[index];
        const std::size_t batchIndex = output.objectBatches_[index];
        const std::size_t destination = output.cursors_[batchIndex]++;
        output.instances_[destination] = InstanceData{
            .transform = object.model,
            .color = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f},
        };
    }
}

} // namespace nxt::renderer
