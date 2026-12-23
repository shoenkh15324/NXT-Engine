#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/core/handle/handle_manager.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/descriptor/bindless_heap.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <optional>
#include <vector>

namespace nxt::renderer {

/**
 * @brief 레지스트리가 소유한 GPU 텍스처 수와 논리 바이트 수이다.
 *
 * clear() 뒤 count·reserved·gpuBytes가 모두 0이면 GPU image 소유자가 남지 않았다는 뜻이다.
 */
struct TextureRegistryStats {
    /// @brief 실제 GPU 텍스처 수이다.
    std::size_t count{0};

    /// @brief 아직 채워지지 않은 예약 슬롯 수이다.
    std::size_t reserved{0};

    /// @brief 실제 GPU 텍스처의 논리 바이트 수이다.
    std::uint64_t gpuBytes{0};
};

/**
 * @brief GPU Texture 핸들을 소유한다.
 *
 * World·Material은 핸들만 들고, 실제 image와 view는 이 레지스트리가 소유한다.
 * 핸들은 세대를 가지므로 해제 후 이전 핸들은 find()에서 null이 된다.
 *
 * 비동기 텍스처 로딩을 위해 reserve()로 핸들만 먼저 발급하고, worker 디코딩이
 * 끝난 뒤 fill()로 실제 GpuTexture를 채운다. 예약 상태에서는 find()가 nullptr을
 * 돌려주므로 ScenePass가 1x1 흰색 fallback으로 그린다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 * @note 파괴는 GPU 사용이 끝난 뒤 device.waitIdle() 다음에 한다.
 */
class TextureRegistry {
public:
    TextureRegistry() = default;
    ~TextureRegistry() = default;

    TextureRegistry(const TextureRegistry&) = delete;
    TextureRegistry& operator=(const TextureRegistry&) = delete;

    /**
     * @brief 텍스처 해제 시 bindless 인덱스를 반환할 힙을 연결한다.
     *
     * null이면 인덱스를 반환하지 않는다. 렌더러 생성 직후 한 번 부른다.
     */
    void setBindlessHeap(BindlessHeap* heap) noexcept {
        bindlessHeap_ = heap;
    }

    /**
     * @brief 텍스처 해제 시 per-texture descriptor set을 반환할 pool을 연결한다 (5-A4).
     *
     * null이면 descriptor set을 반환하지 않는다. bindless를 끈 렌더러가 생성 직후
     * 한 번 부른다.
     */
    void setDescriptorPool(const rhi::DescriptorPool* pool) noexcept {
        descriptorPool_ = pool;
    }

    /**
     * @brief GPU 텍스처를 등록하고 핸들을 반환한다.
     *
     * 핸들 슬롯이 고갈되면 넘겨받은 텍스처의 bindless 인덱스를 반환하고
     * 자원을 즉시 파괴한 뒤 무효 핸들을 반환한다.
     *
     * @param[in] device  등록할 텍스처를 만든 디바이스.
     * @param[in] texture 넘겨받을 GPU 텍스처.
     * @return 등록에 성공하면 유효 핸들, 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    TextureHandle add(const rhi::Device& device, GpuTexture texture);

    /// @brief 핸들이 가리키는 텍스처를 반환한다. 없거나 예약 상태면 nullptr.
    [[nodiscard]]
    const GpuTexture* find(TextureHandle handle) const noexcept;

    /**
     * @brief GPU 텍스처를 채우지 않고 핸들 슬롯만 예약한다.
     *
     * 반환된 핸들은 즉시 WorldObject::texture에 넣을 수 있다. fill() 전에는
     * find()가 nullptr이므로 단색 fallback으로 그려진다.
     *
     * @return 예약된 핸들. 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    TextureHandle reserve();

    /**
     * @brief 예약된 슬롯에 GPU 텍스처를 채운다.
     *
     * 핸들이 stale이거나 이미 채워져 있으면 넘겨받은 텍스처를 즉시 파괴하고
     * false를 반환한다.
     *
     * @param[in] device  텍스처를 만든 디바이스.
     * @param[in] handle  reserve()가 돌려준 핸들.
     * @param[in] texture 채울 GPU 텍스처. 소유권을 넘긴다.
     * @return 채웠으면 true, 실패하면 false.
     */
    [[nodiscard]]
    bool fill(const rhi::Device& device, TextureHandle handle, GpuTexture texture);

    /// @brief 핸들이 살아 있는 슬롯을 가리키는지 반환한다. 예약 상태도 true이다.
    [[nodiscard]]
    bool contains(TextureHandle handle) const noexcept;

    /**
     * @brief 핸들이 가리키는 GPU 텍스처를 해제하고 슬롯을 반납한다.
     *
     * 예약 상태의 핸들이면 예약만 취소한다. 실제 텍스처라면 GPU 자원을 파괴한다.
     * 이 텍스처를 참조하는 제출이 모두 끝난 뒤에 부른다.
     */
    bool remove(const rhi::Device& device, TextureHandle handle) noexcept;

    /**
     * @brief 핸들을 무효화하고 GPU Texture를 파괴하지 않고 꺼내 반환한다.
     *
     * 예약 슬롯이면 예약만 취소하고 nullopt을 반환한다. 실제 image/view 파괴와
     * bindless 인덱스 반환은 호출자가 ResourceDeletion으로 마지막 GPU 사용 뒤로 미룬다 (2-C4).
     *
     * @return 꺼낸 GPU Texture. 예약 슬롯이거나 핸들이 없으면 nullopt.
     */
    [[nodiscard]]
    std::optional<GpuTexture> detach(TextureHandle handle) noexcept;

    /**
     * @brief 모든 GPU 텍스처를 해제하고 bindless 인덱스를 반환한다.
     *
     * GPU가 더 이상 이 image를 읽지 않는 시점에 부른다.
     */
    void clear(const rhi::Device& device) noexcept;

    /// @brief 현재 소유한 GPU 텍스처 수, 예약 수, 논리 바이트 수를 반환한다.
    [[nodiscard]]
    TextureRegistryStats stats() const noexcept {
        return TextureRegistryStats{count_, reserved_, gpuBytes_};
    }

private:
    /// @brief 텍스처의 bindless 인덱스를 반환하고 GPU 자원을 파괴한다.
    void releaseTexture(const rhi::Device& device, GpuTexture& texture) noexcept;

    /// @brief 인덱스를 반환할 힙이다. 없으면 인덱스만 버린다.
    BindlessHeap* bindlessHeap_{nullptr};

    /// @brief per-texture descriptor set을 반환할 pool이다. bindless 경로에서는 null이다.
    const rhi::DescriptorPool* descriptorPool_{nullptr};

    /// @brief 세대 핸들을 발급·검증한다.
    handle::HandleManager<GpuTextureTag> handles_;

    /// @brief handle.index()와 같은 인덱스에 놓이는 텍스처이다.
    std::vector<std::optional<GpuTexture>> entries_;

    /// @brief 실제 GPU 텍스처 수이다.
    std::size_t count_{0};

    /// @brief 아직 채워지지 않은 예약 슬롯 수이다.
    std::size_t reserved_{0};

    /// @brief 실제 GPU 텍스처의 논리 바이트 수이다.
    std::uint64_t gpuBytes_{0};
};

} // namespace nxt::renderer
