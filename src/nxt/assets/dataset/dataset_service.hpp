#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nxt::assets::dataset {

/**
 * @brief 데이터셋 요청·교체·취소와 상태 스냅숏을 관리하는 중립 상태 기계이다 (6-C2).
 *
 * 메인 스레드에서만 쓴다. 렌더러·UI 타입을 모르고 파일 I/O나 GPU 작업도 하지
 * 않는다. 실제 파싱·업로드 주체(AssetLoader)가 각 단계의 전이를 통보한다.
 *
 * 교체 의미(§2.1): beginRequest()는 진행 중인 이전 요청을 Cancelled로 끝내되
 * 이미 Ready인 활성 데이터셋은 그대로 유지한다. 새 요청이 markReady()를 받아야
 * activeId()가 바뀐다. 취소·stale 완료는 현재 요청이 아니면 거부되어 상태를
 * 바꾸지 않는다.
 *
 * @note Thread safety: thread-safe하지 않다. 소유 스레드에서만 호출한다.
 */
class DatasetService final {
public:
    DatasetService() = default;
    ~DatasetService() = default;

    DatasetService(const DatasetService&) = delete;
    DatasetService& operator=(const DatasetService&) = delete;
    DatasetService(DatasetService&&) = delete;
    DatasetService& operator=(DatasetService&&) = delete;

    /**
     * @brief 새 요청을 Queued로 등록하고 식별자·세대를 발급한다.
     *
     * 진행 중(Queued/Loading/Uploading)인 이전 요청은 Cancelled로 끝낸다.
     * 이미 Ready인 활성 데이터셋은 새 요청이 Ready가 될 때까지 유지한다.
     *
     * @param[in] path 데이터셋 파일 경로.
     * @return 새 DatasetId.
     */
    [[nodiscard]]
    DatasetId beginRequest(std::string path);

    /// @brief 새 요청의 의미 API이다(6-C5). beginRequest와 같은 교체·세대 규칙을 쓴다.
    [[nodiscard]]
    DatasetId request(std::string path) {
        return beginRequest(std::move(path));
    }

    /// @brief 활성 데이터셋을 유지한 채 진행 중 요청을 새 요청으로 교체한다(6-C5).
    [[nodiscard]]
    DatasetId replace(std::string path) {
        return beginRequest(std::move(path));
    }

    /// @brief 진행 중 요청을 취소한다(6-C5). 활성 데이터셋은 유지한다.
    [[nodiscard]]
    bool cancel(DatasetId id) noexcept {
        return markCancelled(id);
    }

    /// @brief Queued 요청을 Loading(parse 단계)으로 옮긴다.
    [[nodiscard]]
    bool markLoading(DatasetId id) noexcept;

    /// @brief Loading 중 파일 읽기 진행률을 기록한다. totalBytes가 0이면 진행률은 모름이다.
    [[nodiscard]]
    bool markReadProgress(DatasetId id, std::uint64_t readBytes, std::uint64_t totalBytes) noexcept;

    /**
     * @brief Loading 요청을 Uploading(업로드 단계)으로 옮기고 메타데이터를 붙인다.
     *
     * @param[in] id               요청 식별자.
     * @param[in] metadata         파싱 결과 메타데이터.
     * @param[in] readBytes        읽은 파일 바이트 수.
     * @param[in] totalBytes       파일 전체 바이트 수.
     * @param[in] totalUploadBytes GPU 볼륨으로 올릴 전체 바이트 수.
     */
    [[nodiscard]]
    bool markUploading(DatasetId id, DatasetMetadata metadata, std::uint64_t readBytes, std::uint64_t totalBytes,
                       std::uint64_t totalUploadBytes) noexcept;

    /// @brief Uploading 중 GPU 업로드 바이트 진행률을 기록한다.
    [[nodiscard]]
    bool markUploadProgress(DatasetId id, std::uint64_t uploadedBytes) noexcept;

    /**
     * @brief Uploading 요청을 Ready로 끝내고 활성 데이터셋으로 교체한다.
     *
     * 이전 활성 데이터셋은 이 시점까지 렌더러에서 유지된다.
     */
    [[nodiscard]]
    bool markReady(DatasetId id) noexcept;

    /// @brief 진행 중인 요청을 구조적 오류로 Failed 처리한다.
    [[nodiscard]]
    bool markFailed(DatasetId id, DatasetError error) noexcept;

    /// @brief 진행 중인 요청을 Cancelled로 끝낸다. 활성 데이터셋은 유지한다.
    [[nodiscard]]
    bool markCancelled(DatasetId id) noexcept;

    /// @brief 요청이 현재 요청인지 반환한다. stale 완료 필터로 쓴다.
    [[nodiscard]]
    bool isCurrent(DatasetId id) const noexcept;

    /// @brief 식별자에 해당하는 상태 스냅숏을 반환한다. 없으면 Idle이다.
    [[nodiscard]]
    DatasetStatus status(DatasetId id) const noexcept;

    /// @brief 현재 요청의 상태 스냅숏을 반환한다. 요청이 없으면 Idle이다.
    [[nodiscard]]
    DatasetStatus latestStatus() const noexcept;

    /// @brief 현재 활성(Ready) 데이터셋의 상태 스냅숏을 반환한다. 없으면 Idle이다.
    [[nodiscard]]
    DatasetStatus activeStatus() const noexcept;

    /// @brief 마지막 요청 상태 스냅숏의 의미 API이다(6-C5).
    [[nodiscard]]
    DatasetStatus snapshot() const noexcept {
        return latestStatus();
    }

    /// @brief 활성 데이터셋 상태 스냅숏의 의미 API이다(6-C5).
    [[nodiscard]]
    DatasetStatus activeSnapshot() const noexcept {
        return activeStatus();
    }

    /// @brief 현재 활성 데이터셋 식별자이다. 없으면 무효 식별자다.
    [[nodiscard]]
    DatasetId activeId() const noexcept {
        return activeId_;
    }

    /// @brief 마지막으로 요청한 식별자이다. 없으면 무효 식별자다.
    [[nodiscard]]
    DatasetId currentId() const noexcept {
        return currentId_;
    }

    /// @brief 지금까지 발급한 교체 세대 번호이다.
    [[nodiscard]]
    DatasetGeneration generation() const noexcept {
        return generation_;
    }

    /// @brief 모든 기록을 지운다. 종료·재시작 경로에서만 쓴다.
    void clear() noexcept;

private:
    [[nodiscard]]
    static constexpr bool isTerminal(DatasetState state) noexcept {
        return (state == DatasetState::Idle) || (state == DatasetState::Ready) || (state == DatasetState::Failed) ||
               (state == DatasetState::Cancelled);
    }

    [[nodiscard]]
    DatasetStatus* findRecord(DatasetId id) noexcept;
    [[nodiscard]]
    const DatasetStatus* findRecord(DatasetId id) const noexcept;
    [[nodiscard]]
    DatasetStatus* findCurrent(DatasetId id) noexcept;

    std::vector<DatasetStatus> records_{};
    std::uint64_t nextIdValue_{0};
    DatasetGeneration generation_{0};
    DatasetId currentId_{};
    DatasetId activeId_{};
};

} // namespace nxt::assets::dataset
