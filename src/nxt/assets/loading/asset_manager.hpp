#pragma once

#include <deque>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_dataset.hpp>
#include <nxt/assets/types/cpu_image.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/handle/handle_manager.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace nxt::assets {

/**
 * @brief 자산 타입별 세대 핸들과 오류 타입이다.
 *
 * AssetManager의 템플릿 메서드는 이 traits로 슬롯 테이블을 고른다.
 * 새 Payload 타입을 추가하려면 이 traits만 전문화하면 된다.
 */
template <typename Asset>
struct AssetTraits;

template <>
struct AssetTraits<CpuMesh> {
    using Handle = MeshHandle;
    using Error = gltf::GltfError;
    static constexpr Error kNone = Error::None;
};

template <>
struct AssetTraits<CpuImage> {
    using Handle = TextureHandle;
    using Error = texture::TextureError;
    static constexpr Error kNone = Error::None;
};

template <>
struct AssetTraits<CpuDataset> {
    using Handle = DatasetHandle;
    using Error = dataset::DatasetError;
    static constexpr Error kNone = Error{};
};

/**
 * @brief 살아 있는 요청과 CPU 데이터가 차지하는 양이다.
 *
 * 종료 시 모든 값이 0이면 AssetManager가 결과·경로 소유권을 남기지 않았다는 뜻이다.
 */
struct AssetManagerStats {
    std::size_t liveRequests{0};
    std::size_t cpuReady{0};
    std::uint64_t cpuBytes{0};

    /// @brief 살아 있는 텍스처 요청 수이다.
    std::size_t liveTextureRequests{0};

    /// @brief CpuReady 상태인 이미지 수이다.
    std::size_t cpuImages{0};

    /// @brief CpuReady 이미지가 차지하는 픽셀 바이트 수이다.
    std::uint64_t cpuImageBytes{0};

    /// @brief 살아 있는 데이터셋 요청 수이다.
    std::size_t liveDatasetRequests{0};

    /// @brief CpuReady 상태인 데이터셋 수이다.
    std::size_t cpuDatasets{0};

    /// @brief CpuReady 데이터셋이 차지하는 샘플 바이트 수이다.
    std::uint64_t cpuDatasetBytes{0};
};

/**
 * @brief CPU 메시·이미지 요청과 결과를 슬롯·세대 핸들로 소유한다.
 *
 * 각 요청은 `Queued -> Loading -> CpuReady` 또는 `Failed`로만 진행한다.
 * CpuReady는 CPU 데이터가 준비됐다는 뜻이며, GPU 업로드·draw 가능 상태는
 * renderer/world가 별도로 관리한다. 이 클래스에는 GPU 상태를 두지 않는다.
 *
 * 메시와 텍스처는 서로 다른 핸들·슬롯을 쓰므로 텍스처 실패가 메시 요청을
 * 실패시키지 않는다. 요청 경로와 오류는 같은 슬롯에 남아 실패를 원래 요청과
 * 연결해 보고할 수 있다.
 *
 * 모든 메서드는 자산 타입을 템플릿 인자로 받는다.
 * - 메시: `request<CpuMesh>(path)`, `complete<CpuMesh>(handle, std::move(mesh))`
 * - 이미지: `request<CpuImage>(path)`, `complete<CpuImage>(handle, std::move(image))`
 *
 * resolve()가 돌려주는 포인터는 unload 전까지 유효하다. 슬롯은 std::deque에
 * 있어 새 요청 추가로 기존 포인터가 재할당되지 않는다.
 *
 * @note Thread safety: thread-safe하지 않다. 소유 스레드에서만 호출한다.
 *       worker의 완료는 이벤트로 전달하고, 소유 스레드가 complete()/fail()을
 *       호출한다.
 */
class AssetManager {
public:
    /**
     * @brief 새 CPU 자산 요청을 Queued 상태로 등록한다.
     *
     * 슬롯이 고갈되면 invalid 핸들을 반환한다.
     * 경로 검증은 로더의 책임이다.
     *
     * @param[in] path `content/` 기준 상대 경로.
     */
    template <typename Asset>
    [[nodiscard]]
    typename AssetTraits<Asset>::Handle request(std::string path) {
        return table<Asset>().request(std::move(path));
    }

    /// @brief Queued 요청을 Loading으로 옮긴다. 상태가 맞지 않으면 false.
    template <typename Asset>
    [[nodiscard]]
    bool beginLoad(typename AssetTraits<Asset>::Handle handle) noexcept {
        return table<Asset>().beginLoad(handle);
    }

    /**
     * @brief Loading 요청을 CpuReady로 완료하고 CPU 데이터 소유권을 넘겨받는다.
     *
     * Loading이 아니거나 핸들이 stale이면 데이터를 받지 않고 false를 반환한다.
     */
    template <typename Asset>
    [[nodiscard]]
    bool complete(typename AssetTraits<Asset>::Handle handle, Asset data) {
        return table<Asset>().complete(handle, std::move(data));
    }

    /// @brief Queued/Loading 요청을 Failed로 끝낸다. None 오류는 거부한다.
    template <typename Asset>
    [[nodiscard]]
    bool fail(typename AssetTraits<Asset>::Handle handle, typename AssetTraits<Asset>::Error error) noexcept {
        return table<Asset>().fail(handle, error);
    }

    /**
     * @brief 요청을 해제하고 세대를 올린다.
     *
     * 이후 같은 핸들의 resolve/state/complete/unload는 모두 거부된다.
     * 슬롯은 다음 request()에서 새 세대로 재사용될 수 있다.
     */
    template <typename Asset>
    [[nodiscard]]
    bool unload(typename AssetTraits<Asset>::Handle handle) noexcept {
        return table<Asset>().unload(handle);
    }

    /// @brief CpuReady인 요청의 CPU 데이터를 반환한다. 아니면 nullptr.
    template <typename Asset>
    [[nodiscard]]
    const Asset* resolve(typename AssetTraits<Asset>::Handle handle) const noexcept {
        return table<Asset>().resolve(handle);
    }

    /// @brief 살아 있는 요청의 상태를 반환한다. stale 핸들이면 nullopt.
    template <typename Asset>
    [[nodiscard]]
    std::optional<AssetState> state(typename AssetTraits<Asset>::Handle handle) const noexcept {
        return table<Asset>().state(handle);
    }

    /// @brief Failed 요청의 오류를 반환한다. 그 외에는 nullopt.
    template <typename Asset>
    [[nodiscard]]
    std::optional<typename AssetTraits<Asset>::Error> error(typename AssetTraits<Asset>::Handle handle) const noexcept {
        return table<Asset>().error(handle);
    }

    /// @brief 살아 있는 요청의 경로를 반환한다. stale 핸들이면 빈 view.
    template <typename Asset>
    [[nodiscard]]
    std::string_view path(typename AssetTraits<Asset>::Handle handle) const noexcept {
        return table<Asset>().path(handle);
    }

    /**
     * @brief 요청의 소유권을 설정한다.
     *
     * stale 핸들이면 무시하고 false를 반환한다.
     *
     * @param[in] handle   대상 요청 핸들.
     * @param[in] ownership 설정할 소유권.
     * @return 설정했으면 true, 핸들이 stale이면 false.
     */
    template <typename Asset>
    [[nodiscard]]
    bool setOwnership(typename AssetTraits<Asset>::Handle handle, AssetOwnership ownership) noexcept {
        return table<Asset>().setOwnership(handle, ownership);
    }

    /**
     * @brief 요청의 소유권을 반환한다.
     *
     * stale 핸들이면 App을 반환한다.
     */
    template <typename Asset>
    [[nodiscard]]
    AssetOwnership ownershipOf(typename AssetTraits<Asset>::Handle handle) const noexcept {
        return table<Asset>().ownershipOf(handle);
    }

    /**
     * @brief 지정한 소유권을 가진 모든 요청을 해제한다.
     *
     * 해제된 요청 수를 반환한다. 이 메서드를 호출한 뒤에는 해당 핸들의
     * resolve/state/unload는 모두 거부된다.
     *
     * @param[in] ownership 해제할 소유권 종류.
     * @return 해제된 요청 수.
     */
    [[nodiscard]]
    std::size_t unloadByOwnership(AssetOwnership ownership) noexcept {
        return meshes_.unloadByOwnership(ownership) + textures_.unloadByOwnership(ownership) +
               datasets_.unloadByOwnership(ownership);
    }

    /**
     * @brief 살아 있는 요청·CPU 데이터 보유량을 반환한다.
     *
     * unload() 뒤에는 해당 요청의 몫이 즉시 빠진다. 종료 검증은 이 값이
     * 전부 0인지로 확인한다.
     */
    [[nodiscard]]
    AssetManagerStats stats() const noexcept {
        return AssetManagerStats{
            meshes_.liveCount(),   meshes_.readyCount(),   meshes_.bytes(),
            textures_.liveCount(), textures_.readyCount(), textures_.bytes(),
            datasets_.liveCount(), datasets_.readyCount(), datasets_.bytes(),
        };
    }

private:
    /**
     * @brief 한 자산 종류의 슬롯·세대·보유량을 소유한다.
     *
     * @tparam Tag      핸들 종류를 구분하는 태그.
     * @tparam Payload  CpuMesh·CpuImage 같은 CPU 결과 타입.
     * @tparam Error    해당 자산의 오류 enum.
     * @tparam kNone    "오류 없음" 값. fail()이 이 값을 거부한다.
     */
    template <typename Tag, typename Payload, typename Error, Error kNone>
    class SlotTable {
    public:
        using Handle = nxt::core::handle::Handle<Tag>;

        [[nodiscard]]
        Handle request(std::string path) {
            const Handle handle = handles_.create();
            if (!handle.valid()) {
                return handle;
            }

            const std::size_t index = handle.index();
            if (slots_.size() <= index) {
                slots_.resize(index + 1);
            }

            Slot& slot = slots_[index];
            slot = Slot{};
            slot.path = std::move(path);
            slot.state = AssetState::Queued;
            slot.error = kNone;
            ++liveCount_;
            return handle;
        }

        [[nodiscard]]
        bool beginLoad(Handle handle) noexcept {
            Slot* slot = find(handle);
            if ((slot == nullptr) || (slot->state != AssetState::Queued)) {
                return false;
            }

            slot->state = AssetState::Loading;
            return true;
        }

        [[nodiscard]]
        bool complete(Handle handle, Payload payload) {
            Slot* slot = find(handle);
            if ((slot == nullptr) || (slot->state != AssetState::Loading)) {
                return false;
            }

            slot->payload = std::move(payload);
            slot->error = kNone;
            slot->state = AssetState::CpuReady;
            bytes_ += slot->payload.byteSize();
            ++readyCount_;
            return true;
        }

        [[nodiscard]]
        bool fail(Handle handle, Error error) noexcept {
            if (error == kNone) {
                return false;
            }

            Slot* slot = find(handle);
            if (slot == nullptr) {
                return false;
            }

            if ((slot->state != AssetState::Queued) && (slot->state != AssetState::Loading)) {
                return false;
            }

            slot->payload = Payload{};
            slot->error = error;
            slot->state = AssetState::Failed;
            return true;
        }

        [[nodiscard]]
        bool unload(Handle handle) noexcept {
            if (!handles_.contains(handle)) {
                return false;
            }

            const std::size_t index = handle.index();
            if (index >= slots_.size()) {
                return false;
            }

            if (!handles_.destroy(handle)) {
                return false;
            }

            Slot& slot = slots_[index];
            if (slot.state == AssetState::CpuReady) {
                NXT_ASSERT(readyCount_ > 0);
                NXT_ASSERT(bytes_ >= slot.payload.byteSize());
                --readyCount_;
                bytes_ -= slot.payload.byteSize();
            }
            slot = Slot{};

            NXT_ASSERT(liveCount_ > 0);
            --liveCount_;
            return true;
        }

        [[nodiscard]]
        const Payload* resolve(Handle handle) const noexcept {
            const Slot* slot = find(handle);
            if ((slot == nullptr) || (slot->state != AssetState::CpuReady)) {
                return nullptr;
            }

            return &slot->payload;
        }

        [[nodiscard]]
        std::optional<AssetState> state(Handle handle) const noexcept {
            const Slot* slot = find(handle);
            if (slot == nullptr) {
                return std::nullopt;
            }

            return slot->state;
        }

        [[nodiscard]]
        std::optional<Error> error(Handle handle) const noexcept {
            const Slot* slot = find(handle);
            if ((slot == nullptr) || (slot->state != AssetState::Failed)) {
                return {};
            }

            return slot->error;
        }

        [[nodiscard]]
        std::string_view path(Handle handle) const noexcept {
            const Slot* slot = find(handle);
            if (slot == nullptr) {
                return {};
            }

            return slot->path;
        }

        [[nodiscard]]
        bool setOwnership(Handle handle, AssetOwnership ownership) noexcept {
            Slot* slot = find(handle);
            if (slot == nullptr) {
                return false;
            }

            slot->ownership = ownership;
            return true;
        }

        [[nodiscard]]
        AssetOwnership ownershipOf(Handle handle) const noexcept {
            const Slot* slot = find(handle);
            if (slot == nullptr) {
                return AssetOwnership::App;
            }

            return slot->ownership;
        }

        /// @brief 지정한 소유권을 가진 모든 슬롯을 해제한다.
        [[nodiscard]]
        std::size_t unloadByOwnership(AssetOwnership ownership) noexcept {
            std::size_t count = 0;

            // 인덱스 역순으로 순회한다. 해제 후 슬롯 인덱스가 재사용될 수
            // 있으므로, 역순으로 처리하면 이미 처리한 인덱스에 영향을 주지 않는다.
            for (std::size_t index = slots_.size(); index > 0; --index) {
                Slot& slot = slots_[index - 1];

                // 소유권이 일치하지 않으면 건너뛴다.
                if (slot.ownership != ownership) {
                    continue;
                }

                // 해당 인덱스의 핸들이 살아 있는지 확인한다.
                const std::uint32_t slotIndex = static_cast<std::uint32_t>(index - 1);
                const std::uint32_t generation = handles_.generationOf(slotIndex);
                if (generation == nxt::core::handle::kInvalidIndex) {
                    continue;
                }

                const Handle handle = Handle::make(slotIndex, generation);
                if (!handles_.contains(handle)) {
                    continue;
                }

                if (unload(handle)) {
                    ++count;
                }
            }

            return count;
        }

        [[nodiscard]]
        std::size_t liveCount() const noexcept {
            return liveCount_;
        }

        [[nodiscard]]
        std::size_t readyCount() const noexcept {
            return readyCount_;
        }

        [[nodiscard]]
        std::uint64_t bytes() const noexcept {
            return bytes_;
        }

    private:
        struct Slot {
            std::string path;
            AssetState state{AssetState::Queued};
            Error error{kNone};
            AssetOwnership ownership{AssetOwnership::App};
            Payload payload;
        };

        [[nodiscard]]
        Slot* find(Handle handle) noexcept {
            if (!handles_.contains(handle)) {
                return nullptr;
            }

            const std::size_t index = handle.index();
            if (index >= slots_.size()) {
                return nullptr;
            }

            return &slots_[index];
        }

        [[nodiscard]]
        const Slot* find(Handle handle) const noexcept {
            if (!handles_.contains(handle)) {
                return nullptr;
            }

            const std::size_t index = handle.index();
            if (index >= slots_.size()) {
                return nullptr;
            }

            return &slots_[index];
        }

        nxt::core::handle::HandleManager<Tag> handles_;

        /// 참조 안정성 때문에 deque를 쓴다. 자세한 이유는 클래스 주석 참고.
        std::deque<Slot> slots_;

        std::size_t liveCount_{0};
        std::size_t readyCount_{0};
        std::uint64_t bytes_{0};
    };

    template <typename Asset>
    [[nodiscard]]
    auto& table() noexcept {
        if constexpr (std::is_same_v<Asset, CpuMesh>) {
            return meshes_;
        } else if constexpr (std::is_same_v<Asset, CpuImage>) {
            return textures_;
        } else {
            static_assert(std::is_same_v<Asset, CpuDataset>, "AssetManager: unsupported asset type");
            return datasets_;
        }
    }

    template <typename Asset>
    [[nodiscard]]
    const auto& table() const noexcept {
        if constexpr (std::is_same_v<Asset, CpuMesh>) {
            return meshes_;
        } else if constexpr (std::is_same_v<Asset, CpuImage>) {
            return textures_;
        } else {
            static_assert(std::is_same_v<Asset, CpuDataset>, "AssetManager: unsupported asset type");
            return datasets_;
        }
    }

    SlotTable<MeshTag, CpuMesh, gltf::GltfError, gltf::GltfError::None> meshes_;
    SlotTable<TextureTag, CpuImage, texture::TextureError, texture::TextureError::None> textures_;
    SlotTable<DatasetTag, CpuDataset, dataset::DatasetError, dataset::DatasetError{}> datasets_;
};

} // namespace nxt::assets
