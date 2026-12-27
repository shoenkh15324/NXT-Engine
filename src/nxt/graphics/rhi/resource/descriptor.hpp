#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/common/enums.hpp>
#include <nxt/graphics/rhi/common/handle.hpp>
#include <nxt/graphics/rhi/resource/buffer.hpp>
#include <nxt/graphics/rhi/resource/image.hpp>
#include <nxt/graphics/rhi/resource/sampler.hpp>
#include <span>

namespace nxt::graphics::rhi {

class Device;

/// @brief DescriptorSetLayout을 구분하는 빈 태그이다.
struct DescriptorSetLayoutTag {};

/// @brief DescriptorPool을 구분하는 빈 태그이다.
struct DescriptorPoolTag {};

/// @brief DescriptorSet을 구분하는 빈 태그이다.
struct DescriptorSetTag {};

/// @brief set 안의 binding 하나가 무엇을 받는지 나타낸다.
using DescriptorSetLayout = ResourceHandle<DescriptorSetLayoutTag>;

/// @brief set을 발급·회수하는 pool이다.
using DescriptorPool = ResourceHandle<DescriptorPoolTag>;

/// @brief 셰이더가 실제로 읽는 set 하나이다.
using DescriptorSet = ResourceHandle<DescriptorSetTag>;

/**
 * @brief set 안의 binding 하나이다.
 *
 * binding 번호는 shader의 `layout(set = N, binding = M)`과 같아야 하고,
 * stage는 그 리소스를 읽는 단계다. 3-A3은 set 1에 uniform buffer 하나를 둔다.
 */
struct DescriptorBinding {
    /// @brief set 안의 binding 번호이다.
    std::uint32_t binding = 0;

    /// @brief 이 binding이 받는 리소스 종류이다.
    DescriptorType type = DescriptorType::CombinedImageSampler;

    /// @brief 이 binding을 읽는 셰이더 단계이다.
    ShaderStage stage = ShaderStage::Fragment;

    /// @brief 이 binding이 담는 descriptor 배열 요소 수이다. 1이면 단일 descriptor이다.
    std::uint32_t count = 1;
};

/**
 * @brief descriptor set layout을 만드는 설정이다.
 *
 * @note bindings는 createDescriptorSetLayout()이 반환할 때까지만 유효하면 된다.
 *       Vulkan은 생성 호출에서 값을 복사한다.
 */
struct DescriptorSetLayoutDesc {
    /// @brief set을 이루는 binding들이다. 비어 있으면 안 된다.
    std::span<const DescriptorBinding> bindings;
};

/**
 * @brief descriptor set layout을 만든다.
 *
 * layout은 파이프라인 layout과 set 할당 양쪽에서 쓰인다. 호출자가 소유하며
 * 그 layout을 쓰는 파이프라인보다 오래 살아야 한다.
 *
 * @param[in] device layout을 만들 디바이스.
 * @param[in] desc   binding 목록.
 * @return 만들어진 layout.
 */
[[nodiscard]]
DescriptorSetLayout createDescriptorSetLayout(const Device& device, const DescriptorSetLayoutDesc& desc);

/**
 * @brief descriptor set layout을 해제한다.
 *
 * 이 layout으로 만든 set과 이 layout을 쓰는 파이프라인을 먼저 해제한다.
 *
 * @param[in] device layout을 만든 디바이스.
 * @param[in] layout 해제할 layout.
 */
void destroyDescriptorSetLayout(const Device& device, const DescriptorSetLayout& layout);

/**
 * @brief descriptor pool을 만드는 설정이다.
 *
 * 종류별로 0보다 큰 개수만 Vulkan pool 크기에 넣는다. 5-B3은 compute
 * storage buffer descriptor를 위해 storageBuffers를 함께 받는다.
 */
struct DescriptorPoolDesc {
    /// @brief pool이 발급할 수 있는 set 수이다. 1 이상이어야 한다.
    std::uint32_t maxSets = 0;

    /// @brief combined image sampler descriptor 수이다.
    std::uint32_t combinedImageSamplers = 0;

    /// @brief uniform buffer descriptor 수이다. 3-A3의 프레임 uniform이 쓴다.
    std::uint32_t uniformBuffers = 0;

    /// @brief storage buffer descriptor 수이다. 5-B3 compute 입력·출력이 쓴다.
    std::uint32_t storageBuffers = 0;

    /// @brief storage image descriptor 개수 (5-C3 compute 출력).
    std::uint32_t storageImages = 0;
};

/**
 * @brief descriptor pool을 만든다.
 *
 * pool은 freeDescriptorSet()을 허용하도록 만든다. 텍스처를 해제할 때 set을
 * 하나씩 돌려주기 때문이다.
 *
 * @param[in] device pool을 만들 디바이스.
 * @param[in] desc   최대 set 수와 종류별 descriptor 수.
 * @return 만들어진 pool.
 */
[[nodiscard]]
DescriptorPool createDescriptorPool(const Device& device, const DescriptorPoolDesc& desc);

/**
 * @brief descriptor pool을 해제한다.
 *
 * 발급한 set을 모두 반환한 뒤에 부른다. 남아 있으면 Vulkan이 거부한다.
 *
 * @param[in] device pool을 만든 디바이스.
 * @param[in] pool   해제할 pool.
 */
void destroyDescriptorPool(const Device& device, const DescriptorPool& pool);

/**
 * @brief pool에서 set 하나를 발급한다.
 *
 * @param[in] device set을 만들 디바이스.
 * @param[in] pool   set을 발급할 pool. 이 set보다 오래 산다.
 * @param[in] layout 발급할 set의 모양.
 * @return 발급된 set. 기록 전에는 셰이더가 읽을 수 없다.
 */
[[nodiscard]]
DescriptorSet allocateDescriptorSet(const Device& device, const DescriptorPool& pool,
                                    const DescriptorSetLayout& layout);

/**
 * @brief set을 pool로 돌려준다.
 *
 * 이 set을 참조하는 제출이 모두 끝난 뒤에만 부른다. 무효 핸들이면 아무것도 하지 않는다.
 *
 * @param[in] device set을 발급한 디바이스.
 * @param[in] pool   set을 발급한 pool.
 * @param[in] set    돌려줄 set.
 */
void freeDescriptorSet(const Device& device, const DescriptorPool& pool, const DescriptorSet& set);

/**
 * @brief set의 한 binding에 image view와 sampler를 묶는다.
 *
 * set은 기록 전에만 갱신한다. 프레임이 사용 중인 set을 다시 쓰면 그 제출의
 * 결과를 보장할 수 없다 — 2-B3은 set을 만든 직후 한 번만 기록한다.
 *
 * @param[in] device  set을 만든 디바이스.
 * @param[in] set     갱신할 set.
 * @param[in] binding combined image sampler binding 번호.
 * @param[in] view         셰이더가 읽을 image view. layout이 ShaderReadOnlyOptimal이어야 한다.
 * @param[in] sampler      그 view를 읽는 방식.
 * @param[in] arrayElement descriptor 배열 안의 요소 번호이다. 단일 binding이면 0이다.
 */
void updateCombinedImageSampler(const Device& device, const DescriptorSet& set, std::uint32_t binding,
                                const ImageView& view, const Sampler& sampler, std::uint32_t arrayElement = 0);

/**
 * @brief set의 한 binding에 uniform buffer를 묶는다.
 *
 * set은 기록 전에만 갱신한다. 프레임이 사용 중인 set을 다시 쓰면 그 제출의
 * 결과를 보장할 수 없다. 3-A3은 프레임 레인마다 set을 만들어 두고 내용만 바꾼다.
 *
 * @param[in] device  set을 만든 디바이스.
 * @param[in] set     갱신할 set.
 * @param[in] binding uniform buffer binding 번호.
 * @param[in] buffer  셰이더가 읽을 buffer.
 * @param[in] offset       buffer 안에서 읽기 시작할 바이트 오프셋.
 * @param[in] range        읽을 바이트 수. 0이면 안 된다.
 * @param[in] arrayElement descriptor 배열 안의 요소 번호이다. 단일 binding이면 0이다.
 */
void updateUniformBuffer(const Device& device, const DescriptorSet& set, std::uint32_t binding, const Buffer& buffer,
                         std::uint64_t offset, std::uint64_t range, std::uint32_t arrayElement = 0);

/**
 * @brief set의 한 binding에 storage buffer를 묶는다.
 *
 * set은 기록 전에만 갱신한다. 5-B3은 프레임 슬롯마다 set을 만들어 두고 compute
 * 셰이더가 읽고 쓸 storage buffer를 묶는다.
 *
 * @param[in] device  set을 만든 디바이스.
 * @param[in] set     갱신할 set.
 * @param[in] binding storage buffer binding 번호.
 * @param[in] buffer  셰이더가 읽고 쓸 storage buffer.
 * @param[in] offset       buffer 안에서 쓰기 시작할 바이트 오프셋.
 * @param[in] range        접근할 바이트 수. 0이면 안 된다.
 * @param[in] arrayElement descriptor 배열 안의 요소 번호이다. 단일 binding이면 0이다.
 */
void updateStorageBuffer(const Device& device, const DescriptorSet& set, std::uint32_t binding, const Buffer& buffer,
                         std::uint64_t offset, std::uint64_t range, std::uint32_t arrayElement = 0);

/**
 * @brief set의 binding에 storage image view를 묶는다 (5-C3).
 *
 * compute shader가 `layout(set = N, binding = M) uniform image2D`로 읽고 쓸 때 사용한다.
 * image는 ImageUsage::Storage로 만들어야 하며, bind 이후 compute→graphics 배리어로
 * 소비 패스가 layout과 가시성을 맞춘다.
 *
 * @param[in] device  set을 만든 디바이스.
 * @param[in] set     갱신할 descriptor set.
 * @param[in] binding storage image binding 번호.
 * @param[in] view    storage로 쓸 image view.
 */
void updateStorageImage(const Device& device, const DescriptorSet& set, std::uint32_t binding,
                        const ImageView& view);

} // namespace nxt::graphics::rhi
