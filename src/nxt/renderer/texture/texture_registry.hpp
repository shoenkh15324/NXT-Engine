#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/core/handle/handle_manager.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <optional>
#include <vector>

namespace nxt::renderer {

/**
 * @brief 레지스트리가 소유한 GPU 텍스처 수와 논리 바이트 수이다.
 *
 * clear() 뒤 두 값이 모두 0이면 GPU image 소유자가 남지 않았다는 뜻이다.
 */
struct TextureRegistryStats {
    std::size_t count{0};
    std::uint64_t gpuBytes{0};
};

/**
 * @brief GPU Texture 핸들을 소유한다.
 *
 * World·Material은 핸들만 들고, 실제 image와 view는 이 레지스트리가 소유한다.
 * 핸들은 세대를 가지므로 해제 후 이전 핸들은 find()에서 null이 된다.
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
     * @brief GPU 텍스처를 등록하고 핸들을 반환한다.
     *
     * 핸들 슬롯이 고갈되면 넘겨받은 텍스처를 즉시 파괴하고 무효 핸들을
     * 반환한다. 소유권을 넘겼는데 조용히 버리면 GPU image가 새기 때문이다.
     *
     * @param[in] device 등록할 텍스처를 만든 디바이스.
     * @param[in] pool   텍스처의 descriptor set을 발급한 pool.
     * @param[in] texture 넘겨받을 GPU 텍스처.
     * @return 등록에 성공하면 유효 핸들, 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    TextureHandle add(const rhi::Device& device, const rhi::DescriptorPool& pool, GpuTexture texture);

    /// @brief 핸들이 가리키는 텍스처를 반환한다. 없으면 nullptr.
    [[nodiscard]]
    const GpuTexture* find(TextureHandle handle) const noexcept;

    /**
     * @brief 핸들이 가리키는 GPU 텍스처를 해제하고 슬롯을 반납한다.
     *
     * 이 텍스처를 참조하는 제출이 모두 끝난 뒤에 부른다.
     */
    bool remove(const rhi::Device& device, const rhi::DescriptorPool& pool, TextureHandle handle) noexcept;

    /**
     * @brief 모든 GPU 텍스처를 해제한다.
     *
     * GPU가 더 이상 이 image를 읽지 않는 시점에 부른다. pool은 이 호출 뒤에도
     * 살아 있어야 한다.
     */
    void clear(const rhi::Device& device, const rhi::DescriptorPool& pool) noexcept;

    /// @brief 현재 소유한 GPU 텍스처 수와 논리 바이트 수를 반환한다.
    [[nodiscard]]
    TextureRegistryStats stats() const noexcept {
        return TextureRegistryStats{count_, gpuBytes_};
    }

private:
    /// @brief 세대 핸들을 발급·검증한다.
    handle::HandleManager<GpuTextureTag> handles_;

    /// @brief handle.index()와 같은 인덱스에 놓이는 텍스처이다.
    std::vector<std::optional<GpuTexture>> entries_;

    /// @brief stats()가 돌려주는 보유량이다. add/remove/clear에서만 바뀐다.
    std::size_t count_{0};
    std::uint64_t gpuBytes_{0};
};

} // namespace nxt::renderer
