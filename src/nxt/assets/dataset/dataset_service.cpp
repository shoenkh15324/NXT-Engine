#include <algorithm>
#include <nxt/assets/dataset/dataset_service.hpp>
#include <utility>

namespace nxt::assets::dataset {

namespace {

[[nodiscard]]
constexpr float ratioOrZero(std::uint64_t numerator, std::uint64_t denominator) noexcept {
    if (denominator == 0) {
        return 0.0f;
    }
    const float ratio = static_cast<float>(numerator) / static_cast<float>(denominator);
    return std::clamp(ratio, 0.0f, 1.0f);
}

} // namespace

DatasetId DatasetService::beginRequest(std::string path) {
    if (currentId_.valid()) {
        DatasetStatus* existing = findRecord(currentId_);
        if ((existing != nullptr) && !isTerminal(existing->state)) {
            (void)markCancelled(currentId_);
        }
    }

    ++generation_;
    ++nextIdValue_;

    DatasetStatus created{};
    created.id = DatasetId{nextIdValue_};
    created.generation = generation_;
    created.state = DatasetState::Queued;
    created.stage = DatasetStage::None;
    created.sourcePath = std::move(path);

    currentId_ = created.id;
    records_.push_back(std::move(created));
    return currentId_;
}

bool DatasetService::markLoading(DatasetId id) noexcept {
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || (record->state != DatasetState::Queued)) {
        return false;
    }
    record->state = DatasetState::Loading;
    record->stage = DatasetStage::Parse;
    return true;
}

bool DatasetService::markReadProgress(DatasetId id, std::uint64_t readBytes, std::uint64_t totalBytes) noexcept {
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || (record->state != DatasetState::Loading)) {
        return false;
    }
    record->totalBytes = totalBytes;
    record->readBytes = std::min(readBytes, totalBytes);
    record->progressKnown = (totalBytes > 0);
    record->progress = ratioOrZero(record->readBytes, totalBytes);
    return true;
}

bool DatasetService::markUploading(DatasetId id, DatasetMetadata metadata, std::uint64_t readBytes,
                                   std::uint64_t totalBytes, std::uint64_t totalUploadBytes) noexcept {
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || (record->state != DatasetState::Loading)) {
        return false;
    }
    record->metadata = std::move(metadata);
    record->state = DatasetState::Uploading;
    record->stage = DatasetStage::Upload;
    record->totalBytes = totalBytes;
    record->readBytes = std::min(readBytes, totalBytes);
    record->uploadedBytes = 0;
    record->totalUploadBytes = totalUploadBytes;
    record->progressKnown = (totalUploadBytes > 0);
    record->progress = 0.0f;
    return true;
}

bool DatasetService::markUploadProgress(DatasetId id, std::uint64_t uploadedBytes) noexcept {
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || (record->state != DatasetState::Uploading)) {
        return false;
    }
    record->uploadedBytes = std::min(uploadedBytes, record->totalUploadBytes);
    record->progressKnown = (record->totalUploadBytes > 0);
    record->progress = ratioOrZero(record->uploadedBytes, record->totalUploadBytes);
    return true;
}

bool DatasetService::markReady(DatasetId id) noexcept {
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || (record->state != DatasetState::Uploading)) {
        return false;
    }
    record->state = DatasetState::Ready;
    record->stage = DatasetStage::None;
    record->uploadedBytes = record->totalUploadBytes;
    record->progressKnown = true;
    record->progress = 1.0f;
    record->error = DatasetError{};
    activeId_ = id;
    return true;
}

bool DatasetService::markFailed(DatasetId id, DatasetError error) noexcept {
    if (error.code == DatasetErrorCode::None) {
        return false;
    }
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || isTerminal(record->state)) {
        return false;
    }
    if (error.stage == DatasetStage::None) {
        error.stage = (record->state == DatasetState::Uploading) ? DatasetStage::Upload : DatasetStage::Parse;
    }
    record->state = DatasetState::Failed;
    record->error = error;
    return true;
}

bool DatasetService::markCancelled(DatasetId id) noexcept {
    DatasetStatus* record = findCurrent(id);
    if ((record == nullptr) || isTerminal(record->state)) {
        return false;
    }
    const DatasetStage previousStage = record->stage;
    record->state = DatasetState::Cancelled;
    record->error = DatasetError{
        .code = DatasetErrorCode::Cancelled,
        .stage = previousStage,
    };
    return true;
}

bool DatasetService::isCurrent(DatasetId id) const noexcept {
    return id.valid() && (id == currentId_);
}

DatasetStatus DatasetService::status(DatasetId id) const noexcept {
    const DatasetStatus* record = findRecord(id);
    return (record != nullptr) ? *record : DatasetStatus{};
}

DatasetStatus DatasetService::latestStatus() const noexcept {
    return status(currentId_);
}

DatasetStatus DatasetService::activeStatus() const noexcept {
    return status(activeId_);
}

void DatasetService::clear() noexcept {
    records_.clear();
    nextIdValue_ = 0;
    generation_ = 0;
    currentId_ = {};
    activeId_ = {};
}

DatasetStatus* DatasetService::findRecord(DatasetId id) noexcept {
    if (!id.valid()) {
        return nullptr;
    }
    for (DatasetStatus& record : records_) {
        if (record.id == id) {
            return &record;
        }
    }
    return nullptr;
}

const DatasetStatus* DatasetService::findRecord(DatasetId id) const noexcept {
    if (!id.valid()) {
        return nullptr;
    }
    for (const DatasetStatus& record : records_) {
        if (record.id == id) {
            return &record;
        }
    }
    return nullptr;
}

DatasetStatus* DatasetService::findCurrent(DatasetId id) noexcept {
    if (!isCurrent(id)) {
        return nullptr;
    }
    return findRecord(id);
}

} // namespace nxt::assets::dataset
