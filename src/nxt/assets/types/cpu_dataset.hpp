#pragma once

#include <cstdint>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <vector>

namespace nxt::assets {

/**
 * @brief 파싱이 끝난 CPU 데이터셋이다 (6-C1).
 *
 * samples는 x가 가장 빠르고 그다음 y, 마지막이 z인 순서(x-fastest)의 스칼라
 * 값이다. 인덱스는 x + dims[0] * (y + dims[1] * z)이다. 스칼라 값은 항상
 * float32로 보관하며, 원본 타입·범위·단위는 metadata에 남는다.
 *
 * AssetManager가 소유하며 CpuReady 상태에서만 resolve()로 접근한다. 복사는 큰
 * 버퍼를 조용히 복제하므로 금지하고 이동만 허용한다.
 */
class CpuDataset {
public:
    CpuDataset() = default;
    ~CpuDataset() = default;

    CpuDataset(const CpuDataset&) = delete;
    CpuDataset& operator=(const CpuDataset&) = delete;
    CpuDataset(CpuDataset&&) noexcept = default;
    CpuDataset& operator=(CpuDataset&&) noexcept = default;

    [[nodiscard]]
    bool empty() const noexcept {
        return samples.empty();
    }

    /// @brief 디코딩된 샘플 바이트 수이다. AssetManager 보유량·종료 검증에 쓴다.
    [[nodiscard]]
    std::uint64_t byteSize() const noexcept {
        return static_cast<std::uint64_t>(samples.size()) * sizeof(float);
    }

    /// @brief 파싱 메타데이터이다.
    dataset::DatasetMetadata metadata{};

    /// @brief x-fastest 순서의 스칼라 샘플이다.
    std::vector<float> samples;
};

} // namespace nxt::assets
