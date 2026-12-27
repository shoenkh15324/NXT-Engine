#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/mesh/mesh_handle.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

/// @brief 배치가 쓰는 파이프라인 종류이다.
enum class BatchPipelineKind : std::uint8_t {
    /// @brief 메시 없는 오브젝트가 공유 단위 삼각형 폴백으로 그려지는 경로이다.
    UnitTriangle = 0,

    /// @brief 업로드된 GPU Mesh로 그리는 경로이다.
    IndexedMesh,
};

/**
 * @brief 배치 키이다 (4-D1, 5-A2 개정).
 *
 * 배치 키는 메시 + 재질 + 파이프라인 상태이다. 5-A2부터 baseColorFactor가
 * 재질 uniform 배열로 올라가므로 색도 키에 포함한다. 재질의 texture·색·
 * metallic·roughness가 다르면 묶지 않는다. ObjectSpace와 파이프라인 종류는
 * 파이프라인/셰이더 상태로 취급한다.
 *
 * @note 색·metallic·roughness는 비트 단위로 비교한다. 해시와 동등성의 규칙을
 *       일치시켜 -0.0/NaN 같은 값에서도 해시 불변성을 어기지 않게 한다.
 */
struct BatchKey {
    /// @brief 그릴 메시 핸들이다. 무효면 UnitTriangle 경로이다.
    MeshHandle mesh{};

    /// @brief 재질 base color 텍스처 핸들이다.
    TextureHandle texture{};

    /// @brief 재질 base color factor이다.
    math::Vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};

    /// @brief 재질 metallic 값이다.
    float metallic{0.0f};

    /// @brief 재질 roughness 값이다.
    float roughness{1.0f};

    /// @brief transform과 bounds의 공간이다. 월드/클립 셰이더 경로를 나눈다.
    ObjectSpace space = ObjectSpace::Clip;

    /// @brief 이 배치가 쓰는 파이프라인 종류이다.
    BatchPipelineKind pipeline = BatchPipelineKind::UnitTriangle;

    [[nodiscard]]
    bool operator==(const BatchKey& other) const noexcept {
        return (mesh == other.mesh) && (texture == other.texture) &&
               (std::bit_cast<std::uint32_t>(baseColorFactor.x) ==
                std::bit_cast<std::uint32_t>(other.baseColorFactor.x)) &&
               (std::bit_cast<std::uint32_t>(baseColorFactor.y) ==
                std::bit_cast<std::uint32_t>(other.baseColorFactor.y)) &&
               (std::bit_cast<std::uint32_t>(baseColorFactor.z) ==
                std::bit_cast<std::uint32_t>(other.baseColorFactor.z)) &&
               (std::bit_cast<std::uint32_t>(baseColorFactor.w) ==
                std::bit_cast<std::uint32_t>(other.baseColorFactor.w)) &&
               (std::bit_cast<std::uint32_t>(metallic) == std::bit_cast<std::uint32_t>(other.metallic)) &&
               (std::bit_cast<std::uint32_t>(roughness) == std::bit_cast<std::uint32_t>(other.roughness)) &&
               (space == other.space) && (pipeline == other.pipeline);
    }
};

/// @brief BatchKey의 해시이다. 동등한 키는 항상 같은 해시를 낸다.
struct BatchKeyHash {
    [[nodiscard]]
    std::size_t operator()(const BatchKey& key) const noexcept {
        std::uint64_t hash = 0x9e3779b97f4a7c15ULL;
        const auto combine = [&hash](std::uint64_t value) {
            value += 0x9e3779b97f4a7c15ULL;
            value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
            value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
            value ^= value >> 31;
            hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
        };

        combine((static_cast<std::uint64_t>(key.mesh.index()) << 32) | key.mesh.generation());
        combine((static_cast<std::uint64_t>(key.texture.index()) << 32) | key.texture.generation());
        combine(std::bit_cast<std::uint32_t>(key.baseColorFactor.x));
        combine(std::bit_cast<std::uint32_t>(key.baseColorFactor.y));
        combine(std::bit_cast<std::uint32_t>(key.baseColorFactor.z));
        combine(std::bit_cast<std::uint32_t>(key.baseColorFactor.w));
        combine(std::bit_cast<std::uint32_t>(key.metallic));
        combine(std::bit_cast<std::uint32_t>(key.roughness));
        combine((static_cast<std::uint64_t>(static_cast<std::uint8_t>(key.space)) << 8) |
                static_cast<std::uint8_t>(key.pipeline));
        return static_cast<std::size_t>(hash);
    }
};

/**
 * @brief 인스턴스 하나의 데이터이다 (4-D1).
 *
 * 배치 키에 포함되지 않는 per-instance 값만 담는다. 변환은 World/Clip 공간
 * 모두 모델 행렬로 들어가며, 공간 구분은 BatchKey에 있다.
 *
 * 5-A2부터 base color factor는 재질 uniform 배열이 담당한다. color는 정점 입력
 * 레이아웃(stride 80바이트) 호환을 위해 유지하지만 셰이더는 사용하지 않는다.
 */
struct alignas(16) InstanceData {
    /// @brief 오브젝트 변환이다.
    math::Mat4 transform{};

    /// @brief 레이아웃 호환용 색이다. 5-A2 셰이더는 재질 배열의 색을 쓴다.
    math::Vec4 color{};
};

/// @brief 같은 BatchKey로 묶인 인스턴스 범위이다.
struct Batch {
    /// @brief 이 배치의 키이다.
    BatchKey key{};

    /// @brief BatchList::instances()에서 이 배치의 첫 인덱스이다.
    std::size_t firstInstance{0};

    /// @brief 이 배치에 속한 인스턴스 수이다.
    std::size_t instanceCount{0};
};

/**
 * @brief visible 목록에서 만든 배치 목록이다 (4-D1).
 *
 * 배치는 첫 등장 순서로 나열하고, 배치 안의 인스턴스는 visible(월드) 순서를
 * 유지한다. 배치별 인스턴스는 instances() 안에서 연속된 범위로 저장되므로
 * 4-D3에서 배치 하나를 instanced draw 하나로 그릴 수 있다.
 *
 * @note 값 타입이다. Engine이 프레임 사이에 재사용하고 capacity를 유지한다.
 * @note Thread safety: thread-safe하지 않다. 만드는 스레드와 소비하는 스레드가
 *       같아야 한다.
 */
class BatchList final {
public:
    /// @brief 목록을 비운다. capacity와 재사용 버퍼는 유지한다.
    void clear() noexcept;

    /// @brief 담긴 배치 수이다.
    [[nodiscard]]
    std::size_t batchCount() const noexcept;

    /// @brief 담긴 전체 인스턴스 수이다. 배치 전후 visible 수와 같아야 한다.
    [[nodiscard]]
    std::size_t instanceCount() const noexcept;

    /// @brief 첫 등장 순서대로 정렬된 배치 목록이다.
    [[nodiscard]]
    std::span<const Batch> batches() const noexcept;

    /// @brief 배치별로 연속 저장된 인스턴스 목록이다.
    [[nodiscard]]
    std::span<const InstanceData> instances() const noexcept;

    /// @brief 한 배치에 속한 인스턴스 범위를 반환한다.
    [[nodiscard]]
    std::span<const InstanceData> instancesOf(const Batch& batch) const noexcept;

    /**
     * @brief 배치당 인스턴스 수의 중앙값을 반환한다.
     *
     * 배치가 없으면 0.0이다. even 개수이면 가운데 두 값의 평균이다.
     * 내부 스크래치 버퍼를 재사용하므로 프레임마다 새로 할당하지 않는다.
     */
    [[nodiscard]]
    double medianInstancesPerDraw() const;

private:
    struct TableSlot {
        BatchKey key{};
        std::size_t batchIndex{0};
        std::uint32_t stamp{0};
    };

    [[nodiscard]]
    std::size_t findOrAddBatch(const BatchKey& key);

    void rehash(std::size_t newCapacity);

    void ensureTable(std::size_t nextBatchCount);

    std::vector<Batch> batches_;
    std::vector<InstanceData> instances_;
    std::vector<std::uint32_t> objectBatches_;
    std::vector<std::size_t> cursors_;
    std::vector<TableSlot> table_;
    std::uint32_t stamp_{1};
    mutable std::vector<std::size_t> medianScratch_;

    friend void buildBatches(std::span<const WorldObject* const> visible, BatchList& output);
};

/**
 * @brief 컬링된 visible 목록에서 배치 목록을 만든다 (4-D1).
 *
 * 입력 순서를 유지하며 첫 등장 순서로 배치를 만들고, 각 배치 안에서는 입력
 * 순서를 그대로 유지한다. 같은 입력이면 배치 수·순서·인스턴스 순서가
 * 결정적이다. visible 집합을 바꾸지 않는다.
 *
 * @param[in]  visible 컬링 결과의 visible 오브젝트 목록.
 * @param[out] output  채울 배치 목록. 먼저 비운 뒤 다시 채운다.
 */
void buildBatches(std::span<const WorldObject* const> visible, BatchList& output);

} // namespace nxt::renderer
