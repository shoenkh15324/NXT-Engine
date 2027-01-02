#include <doctest/doctest.h>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/dataset/dataset_service.hpp>

namespace {

using nxt::assets::dataset::DatasetError;
using nxt::assets::dataset::DatasetErrorCategory;
using nxt::assets::dataset::DatasetErrorCode;
using nxt::assets::dataset::DatasetId;
using nxt::assets::dataset::DatasetMetadata;
using nxt::assets::dataset::DatasetService;
using nxt::assets::dataset::DatasetStage;
using nxt::assets::dataset::DatasetState;
using nxt::assets::dataset::DatasetStatus;

int stateOf(DatasetState state) {
    return static_cast<int>(state);
}

int stageOf(DatasetStage stage) {
    return static_cast<int>(stage);
}

int codeOf(DatasetErrorCode code) {
    return static_cast<int>(code);
}

int categoryIntOf(DatasetErrorCategory category) {
    return static_cast<int>(category);
}

DatasetMetadata sampleMetadata(const char* path) {
    DatasetMetadata metadata;
    metadata.sourcePath = path;
    metadata.dims = {4u, 3u, 2u};
    metadata.fileBytes = 168;
    metadata.valueMin = 0.0f;
    metadata.valueMax = 1.0f;
    return metadata;
}

} // namespace

TEST_CASE("데이터셋 상태·업로드·취소 코드 계약이 이름과 범주를 가진다 (6-C2)") {
    using namespace nxt::assets::dataset;

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(DatasetState::Count); ++index) {
        const auto state = static_cast<DatasetState>(index);
        INFO("state index: " << static_cast<int>(index));
        CHECK(std::string{toString(state)} != "unknown");
        CHECK_FALSE(toString(state).empty());
    }

    CHECK(std::string{toString(DatasetErrorCode::UploadFailed)} == "upload_failed");
    CHECK(std::string{toString(DatasetErrorCode::Cancelled)} == "cancelled");
    CHECK(categoryIntOf(categoryOf(DatasetErrorCode::UploadFailed)) ==
          categoryIntOf(DatasetErrorCategory::Upload));
    CHECK(categoryIntOf(categoryOf(DatasetErrorCode::Cancelled)) ==
          categoryIntOf(DatasetErrorCategory::Cancelled));
    CHECK(isRecoverable(DatasetErrorCode::UploadFailed));
    CHECK(isRecoverable(DatasetErrorCode::Cancelled));
    CHECK(std::string{toString(DatasetStage::Upload)} == "upload");
    CHECK(std::string{toString(DatasetErrorCategory::Upload)} == "upload");
    CHECK(std::string{toString(DatasetErrorCategory::Cancelled)} == "cancelled");
}

TEST_CASE("DatasetService는 Idle에서 Ready까지 단계와 바이트·진행률을 기록한다 (6-C2)") {
    DatasetService service;
    CHECK(stateOf(service.latestStatus().state) == stateOf(DatasetState::Idle));
    CHECK_FALSE(service.activeId().valid());
    CHECK_FALSE(service.currentId().valid());
    CHECK(service.generation() == 0u);

    const DatasetId id = service.beginRequest("fixtures/dataset/scalar_4x3x2.csv");
    REQUIRE(id.valid());
    CHECK(service.generation() == 1u);
    CHECK(service.currentId() == id);
    CHECK(service.isCurrent(id));
    CHECK_FALSE(service.activeId().valid());

    DatasetStatus status = service.status(id);
    CHECK(stateOf(status.state) == stateOf(DatasetState::Queued));
    CHECK(stageOf(status.stage) == stageOf(DatasetStage::None));
    CHECK(status.sourcePath == "fixtures/dataset/scalar_4x3x2.csv");

    REQUIRE(service.markLoading(id));
    status = service.status(id);
    CHECK(stateOf(status.state) == stateOf(DatasetState::Loading));
    CHECK(stageOf(status.stage) == stageOf(DatasetStage::Parse));
    CHECK_FALSE(status.progressKnown);

    REQUIRE(service.markReadProgress(id, 50, 100));
    status = service.status(id);
    CHECK(status.progressKnown);
    CHECK(status.progress == doctest::Approx(0.5f));
    CHECK(status.readBytes == 50u);
    CHECK(status.totalBytes == 100u);

    DatasetMetadata metadata = sampleMetadata("fixtures/dataset/scalar_4x3x2.csv");
    REQUIRE(service.markUploading(id, metadata, 168, 168, 1024));
    status = service.status(id);
    CHECK(stateOf(status.state) == stateOf(DatasetState::Uploading));
    CHECK(stageOf(status.stage) == stageOf(DatasetStage::Upload));
    REQUIRE(status.metadata.has_value());
    CHECK(status.metadata->dims[0] == 4u);
    CHECK(status.readBytes == 168u);
    CHECK(status.totalBytes == 168u);
    CHECK(status.totalUploadBytes == 1024u);
    CHECK(status.uploadedBytes == 0u);
    CHECK(status.progressKnown);
    CHECK(status.progress == doctest::Approx(0.0f));

    REQUIRE(service.markUploadProgress(id, 256));
    status = service.status(id);
    CHECK(status.uploadedBytes == 256u);
    CHECK(status.progress == doctest::Approx(0.25f));

    REQUIRE(service.markReady(id));
    status = service.status(id);
    CHECK(stateOf(status.state) == stateOf(DatasetState::Ready));
    CHECK(stageOf(status.stage) == stageOf(DatasetStage::None));
    CHECK(status.progressKnown);
    CHECK(status.progress == doctest::Approx(1.0f));
    CHECK(status.uploadedBytes == 1024u);
    CHECK(service.activeId() == id);
    CHECK(service.activeStatus() == status);
}

TEST_CASE("DatasetService 교체는 이전 활성 데이터셋을 새 Ready 전까지 유지한다 (6-C2)") {
    DatasetService service;
    const DatasetId first = service.beginRequest("a.csv");
    REQUIRE(service.markLoading(first));
    REQUIRE(service.markUploading(first, sampleMetadata("a.csv"), 168, 168, 1024));
    REQUIRE(service.markReady(first));
    CHECK(service.activeId() == first);

    const DatasetId second = service.beginRequest("b.csv");
    REQUIRE(second.valid());
    CHECK(second != first);
    CHECK(service.generation() == 2u);
    CHECK(service.currentId() == second);
    CHECK(service.activeId() == first);
    CHECK(stateOf(service.status(first).state) == stateOf(DatasetState::Ready));
    CHECK(stateOf(service.latestStatus().state) == stateOf(DatasetState::Queued));

    REQUIRE(service.markLoading(second));
    REQUIRE(service.markUploading(second, sampleMetadata("b.csv"), 168, 168, 1024));
    REQUIRE(service.markUploadProgress(second, 512));
    CHECK(service.activeId() == first);
    CHECK(stateOf(service.activeStatus().state) == stateOf(DatasetState::Ready));

    REQUIRE(service.markReady(second));
    CHECK(service.activeId() == second);
    CHECK(stateOf(service.activeStatus().state) == stateOf(DatasetState::Ready));
    CHECK(service.status(second).metadata->sourcePath == "b.csv");
}

TEST_CASE("DatasetService 교체는 진행 중 요청을 취소하고 stale 완료를 거부한다 (6-C2)") {
    DatasetService service;
    const DatasetId first = service.beginRequest("active.csv");
    REQUIRE(service.markLoading(first));
    REQUIRE(service.markUploading(first, sampleMetadata("active.csv"), 168, 168, 1024));
    REQUIRE(service.markReady(first));

    const DatasetId pending = service.beginRequest("pending.csv");
    REQUIRE(service.markLoading(pending));
    REQUIRE(service.markUploading(pending, sampleMetadata("pending.csv"), 168, 168, 1024));
    CHECK(service.activeId() == first);

    const DatasetId replacement = service.beginRequest("replacement.csv");
    CHECK(service.isCurrent(replacement));
    CHECK_FALSE(service.isCurrent(pending));
    CHECK(service.activeId() == first);

    const DatasetStatus cancelled = service.status(pending);
    CHECK(stateOf(cancelled.state) == stateOf(DatasetState::Cancelled));
    CHECK(codeOf(cancelled.error.code) == codeOf(DatasetErrorCode::Cancelled));
    CHECK(stageOf(cancelled.error.stage) == stageOf(DatasetStage::Upload));
    CHECK_FALSE(service.markReady(pending));
    CHECK_FALSE(service.markUploadProgress(pending, 1024));
    CHECK_FALSE(service.markFailed(pending, DatasetError{.code = DatasetErrorCode::UploadFailed,
                                                        .stage = DatasetStage::Upload}));
    CHECK(stateOf(service.status(replacement).state) == stateOf(DatasetState::Queued));
    CHECK(service.activeId() == first);
}

TEST_CASE("DatasetService는 취소와 구조적 실패를 기록하고 활성 데이터셋을 유지한다 (6-C2)") {
    DatasetService service;
    const DatasetId active = service.beginRequest("active.csv");
    REQUIRE(service.markLoading(active));
    REQUIRE(service.markUploading(active, sampleMetadata("active.csv"), 168, 168, 1024));
    REQUIRE(service.markReady(active));

    const DatasetId loading = service.beginRequest("loading.csv");
    REQUIRE(service.markLoading(loading));
    CHECK_FALSE(service.markFailed(loading, DatasetError{}));
    CHECK(service.markCancelled(loading));
    const DatasetStatus cancelledLoading = service.status(loading);
    CHECK(stateOf(cancelledLoading.state) == stateOf(DatasetState::Cancelled));
    CHECK(codeOf(cancelledLoading.error.code) == codeOf(DatasetErrorCode::Cancelled));
    CHECK(stageOf(cancelledLoading.error.stage) == stageOf(DatasetStage::Parse));
    CHECK_FALSE(service.markCancelled(loading));
    CHECK_FALSE(service.markReady(loading));
    CHECK(service.activeId() == active);

    const DatasetId failed = service.beginRequest("failed.csv");
    REQUIRE(service.markLoading(failed));
    CHECK(service.markFailed(failed, DatasetError{.code = DatasetErrorCode::DimensionMismatch,
                                                  .stage = DatasetStage::Parse}));
    const DatasetStatus failedStatus = service.status(failed);
    CHECK(stateOf(failedStatus.state) == stateOf(DatasetState::Failed));
    CHECK(codeOf(failedStatus.error.code) == codeOf(DatasetErrorCode::DimensionMismatch));
    CHECK(stageOf(failedStatus.error.stage) == stageOf(DatasetStage::Parse));
    CHECK(failedStatus.error.recoverable());
    CHECK_FALSE(service.markReady(failed));
    CHECK(service.activeId() == active);
    CHECK(service.isCurrent(failed));

    const DatasetId failedUpload = service.beginRequest("upload_fail.csv");
    REQUIRE(service.markLoading(failedUpload));
    REQUIRE(service.markUploading(failedUpload, sampleMetadata("upload_fail.csv"), 168, 168, 1024));
    CHECK(service.markFailed(failedUpload, DatasetError{.code = DatasetErrorCode::UploadFailed,
                                                        .stage = DatasetStage::Upload}));
    CHECK(stateOf(service.status(failedUpload).state) == stateOf(DatasetState::Failed));
    CHECK(codeOf(service.status(failedUpload).error.code) == codeOf(DatasetErrorCode::UploadFailed));
    CHECK(stageOf(service.status(failedUpload).error.stage) == stageOf(DatasetStage::Upload));
    CHECK(service.activeId() == active);

    CHECK(stateOf(service.status(DatasetId{}).state) == stateOf(DatasetState::Idle));
    CHECK(stateOf(service.status(DatasetId{99999u}).state) == stateOf(DatasetState::Idle));
}

TEST_CASE("DatasetService는 request·replace·cancel·snapshot 의미 API를 제공한다 (6-C5)") {
    DatasetService service;
    const DatasetId first = service.request("first.csv");
    REQUIRE(first.valid());
    CHECK(service.snapshot().sourcePath == "first.csv");
    REQUIRE(service.markLoading(first));
    REQUIRE(service.markUploading(first, sampleMetadata("first.csv"), 168, 168, 1024));
    REQUIRE(service.markReady(first));
    CHECK(service.activeSnapshot() == service.activeStatus());

    const DatasetId second = service.replace("second.csv");
    CHECK(second != first);
    CHECK(service.activeId() == first);
    REQUIRE(service.markLoading(second));
    CHECK(service.cancel(second));
    CHECK(stateOf(service.status(second).state) == stateOf(DatasetState::Cancelled));
    CHECK(service.activeId() == first);
    CHECK_FALSE(service.cancel(second));
    CHECK(stateOf(service.snapshot().state) == stateOf(DatasetState::Cancelled));
}

TEST_CASE("DatasetService clear는 모든 상태를 초기화한다 (6-C2)") {
    DatasetService service;
    const DatasetId id = service.beginRequest("a.csv");
    REQUIRE(service.markLoading(id));
    REQUIRE(service.markUploading(id, sampleMetadata("a.csv"), 168, 168, 1024));
    REQUIRE(service.markReady(id));

    service.clear();
    CHECK(stateOf(service.latestStatus().state) == stateOf(DatasetState::Idle));
    CHECK(stateOf(service.activeStatus().state) == stateOf(DatasetState::Idle));
    CHECK_FALSE(service.activeId().valid());
    CHECK_FALSE(service.currentId().valid());
    CHECK(service.generation() == 0u);
    CHECK(stateOf(service.status(id).state) == stateOf(DatasetState::Idle));
}
