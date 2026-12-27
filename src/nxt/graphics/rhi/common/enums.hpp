#pragma once

#include <cstdint>

namespace nxt::graphics::rhi {

/**
 * @brief 이미지의 픽셀을 저장하는 형식이다.
 *
 * 이름은 Vulkan 명세의 VkFormat를 그대로 옮긴 것이다. 비트가 어떻게 놓였는지가
 * 이름에 드러나므로 형식을 고를 때 추측할 필요가 없다. 번역 계층을 두지 않는
 * 이유는 rhi.md §3의 thin RHI 결정에 따른다.
 */
enum class Format : std::uint8_t {
    /// @brief 형식이 없거나 아직 정해지지 않았다. VkFormat::eUndefined에 대응한다.
    Undefined = 0,
    /// @brief 8비트씩 R, G, B, A 순서의 정규화 값. 범위는 [0, 1].
    R8G8B8A8Unorm,
    /// @brief 8비트씩 R, G, B, A 순서이며 sRGB 감응 곡선을 거친 값.
    ///
    /// `assets::texture::TexturePixelFormat::Rgba8Srgb`를 GPU로 올릴 때 쓴다.
    R8G8B8A8Srgb,
    /// @brief 8비트씩 B, G, R, A 순서의 정규화 값. 범위는 [0, 1].
    ///
    /// Win32 스왑체인이 기본으로 주는 형식이다.
    B8G8R8A8Unorm,
    /// @brief 8비트씩 B, G, R, A 순서이며 sRGB 감응 곡선을 거친 값.
    B8G8R8A8Srgb,
    /// @brief 깊이 전용 32비트 부동소수점.
    D32SFloat,
    /// @brief 깊이 24비트 정규화와 스텐실 8비트.
    D24UnormS8Uint,
    /// @brief 깊이 32비트 부동소수점과 스텐실 8비트.
    D32SFloatS8Uint,
    /// @brief 32비트 부동소수점 두 개. 정점 속성에 쓴다. 범위는 [0, 1]이 아니다.
    R32G32Sfloat,
    /// @brief 32비트 부동소수점 세 개. 정점 위치에 쓴다. 범위는 [0, 1]이 아니다.
    R32G32B32Sfloat,
    /// @brief 32비트 부동소수점 네 개. 정점 속성에 쓴다. 범위는 [0, 1]이 아니다.
    R32G32B32A32Sfloat,
};

/**
 * @brief push constant를 읽는 셰이더 단계이다.
 *
 * Phase 1은 버텍스 단계에서 오브젝트 변환과 색을 읽는다. 프래그먼트 단계는
 * 버텍스에서 넘긴 값을 보간해 쓰므로 push constant 범위에 넣지 않는다.
 */
enum class ShaderStage : std::uint8_t {
    /// @brief 버텍스 셰이더 단계이다.
    Vertex = 0,

    /// @brief 프래그먼트 셰이더 단계이다.
    Fragment,

    /// @brief 두 단계 모두이다. push constant를 두 단계가 함께 읽을 때 쓴다.
    VertexFragment,

    /// @brief compute 셰이더 단계이다. compute pipeline과 dispatch가 쓴다.
    Compute,
};

/**
 * @brief 스왑체인 이미지를 화면에 제시하는 방식이다.
 *
 * 기본값은 Fifo다 (frame.md §5). 지연이 문제가 될 때만 Mailbox로 바꾼다.
 */
enum class PresentMode : std::uint8_t {
    /// @brief 표시 신호에 맞춰 제시한다. 지연이 생기지만 화면이 찢어지지 않는다.
    Fifo = 0,
    /// @brief Fifo와 같지만 지연을 조금 줄인다.
    FifoRelaxed,
    /// @brief 가장 최근 이미지를 즉시 제시한다. 지연이 낮지만 VSync가 없다.
    Mailbox,
    /// @brief 즉시 제시한다. 지연이 가장 낮고 화면이 찢어질 수 있다.
    Immediate,
};

/**
 * @brief 렌더 패스가 시작될 때 attachment 내용을 어떻게 할지 정한다.
 */
enum class LoadOp : std::uint8_t {
    /// @brief 기존 내용을 유지한다.
    Load = 0,
    /// @brief clear 값으로 덮어쓴다.
    Clear,
    /// @brief 내용을 보존할 필요가 없으므로 건드리지 않는다.
    DontCare,
};

/**
 * @brief 렌더 패스가 끝난 뒤 attachment 내용을 어떻게 할지 정한다.
 */
enum class StoreOp : std::uint8_t {
    /// @brief 결과를 남긴다.
    Store = 0,
    /// @brief 결과를 남길 필요가 없으므로 버린다.
    DontCare,
};

/**
 * @brief 정점을 이어 붙여 만드는 기본 도형의 종류이다.
 */
enum class Topology : std::uint8_t {
    /// @brief 정점 하나마다 점 하나.
    PointList = 0,
    /// @brief 정점 두 개마다 선분 하나.
    LineList,
    /// @brief 정점을 차례로 이어 선분 여러 개.
    LineStrip,
    /// @brief 정점 세 개마다 삼각형 하나. NXT의 기본값이다.
    TriangleList,
    /// @brief 정점을 차례로 이어 삼각형 여러 개.
    TriangleStrip,
};

/**
 * @brief 인덱스 버퍼의 원소 하나가 몇 바이트인지 나타낸다.
 */
enum class IndexType : std::uint8_t {
    /// @brief 원소당 16비트 부호 없는 정수.
    U16 = 0,
    /// @brief 원소당 32비트 부호 없는 정수.
    U32,
};

/**
 * @brief 텍스처를 샘플링할 때 텍셀 사이를 채우는 방식이다.
 *
 * VkFilter를 옮긴 것이다. 2-B는 base color 텍스처 하나만 다루므로 두 값이면 충분한다.
 */
enum class Filter : std::uint8_t {
    /// @brief 가장 가까운 텍셀을 쓴다.
    Nearest = 0,
    /// @brief 주변 텍셀을 가증 평균한다.
    Linear,
};

/**
 * @brief 두 밉 단계 사이를 고르는 방식이다.
 *
 * VkSamplerMipmapMode를 옮긴 것이다. Nearest는 가까운 한 단계를, Linear는 두 단계를
 * 섞는다. 2-B2가 만든 밉 체인을 실제로 활용하는 값은 Linear다.
 */
enum class MipmapMode : std::uint8_t {
    /// @brief 가까운 한 밉 단계를 쓴다.
    Nearest = 0,
    /// @brief 두 밉 단계를 선형 보간한다.
    Linear,
};

/**
 * @brief UV가 [0, 1] 밖으로 나갈 때 읽는 방식이다.
 *
 * VkSamplerAddressMode를 옮겼다. 2-B는 base color 텍스처의 기본값인 Repeat만 쓰고,
 * 나머지는 후속 단계가 쓴다.
 */
enum class AddressMode : std::uint8_t {
    /// @brief 반대쪽 끝과 이어 붙인다.
    Repeat = 0,
    /// @brief 반대쪽 끝과 이어 붙이되 방향을 뒤집는다.
    MirroredRepeat,
    /// @brief 가장자리 텍셀을 늘린다.
    ClampToEdge,
};

/**
 * @brief descriptor 하나가 셰이더에 무엇을 넘기는지 나타낸다.
 *
 * 2-B3은 combined image sampler, 3-A3은 uniform buffer, 5-B3은 compute용
 * storage buffer를 쓴다. 저장 이미지는 필요해질 때 추가한다.
 */
enum class DescriptorType : std::uint8_t {
    /// @brief sampler와 image view를 함께 묶은 텍스처 바인딩이다.
    CombinedImageSampler = 0,

    /// @brief 셰이더가 읽는 uniform buffer 바인딩이다. 3-A3의 카메라 행렬이 쓴다.
    UniformBuffer,

    /// @brief 셰이더가 읽고 쓰는 storage buffer 바인딩이다. 5-B3 compute 입력·출력이 쓴다.
    StorageBuffer,

    /// @brief 이미지에서 읽고 쓰는 storage image 바인딩이다 (5-C3 compute 출력).
    StorageImage,
};

/**
 * @brief buffer barrier에서 동기화할 파이프라인 단계이다.
 *
 * 업로드·렌더링 전이에 더해 5-B3 compute 작성과 간접 draw 읽기 단계를 둔다.
 */
enum class PipelineStage : std::uint8_t {
    /// @brief 단계를 지정하지 않는다.
    None = 0,
    /// @brief buffer copy가 일어나서 전송 단계이다.
    Transfer,
    /// @brief 이전 작업과의 실행 의존성을 만들지 않는 시작점이다.
    ///
    /// Undefined layout에서 나가는 첫 barrier처럼 이전 접근이 없는 전이에 쓴다.
    TopOfPipe,
    /// @brief 정점·인덱스를 읽는 단계이다.
    VertexInput,
    /// @brief 버텍스 셰이더가 storage buffer를 읽는 단계이다 (5-C5).
    VertexShader,
    /// @brief 프래그먼트 셰이더가 텍스처를 읽는 단계이다.
    FragmentShader,
    /// @brief 색상 부착물 출력(color attachment write) 단계이다.
    ColorAttachmentOutput,
    /// @brief 깊이 테스트·쓰기 단계이다.
    LateFragmentTests,
    /// @brief 모든 단계 이후이다. Present 전이의 도착 단계로 쓴다.
    BottomOfPipe,
    /// @brief compute 셰이더 실행 단계이다. 5-B3 compute 작성 뒤 배리어에 쓴다.
    ComputeShader,
    /// @brief 간접 draw 인수를 읽는 단계이다. GPU 작성 인수의 가시성을 맞춘다.
    DrawIndirect,
};

/// @brief buffer barrier에서 맞출 접근 종류이다.
enum class Access : std::uint8_t {
    /// @brief 접근을 지정하지 않는다.
    None = 0,
    /// @brief 전송 단계의 쓰기이다.
    TransferWrite,
    /// @brief 전송 단계의 읽기이다. mipmap blit의 원본 읽기에 쓴다.
    TransferRead,
    /// @brief 정점 속성 읽기이다.
    VertexAttributeRead,
    /// @brief 인덱스 읽기이다.
    IndexRead,
    /// @brief 셰이더가 텍스처를 읽는다.
    ShaderRead,
    /// @brief 색상 부착물 쓰기이다.
    ColorAttachmentWrite,
    /// @brief 깊이·스텐실 부착물 읽기이다.
    DepthStencilAttachmentRead,
    /// @brief 깊이·스텐실 부착물 쓰기이다.
    DepthStencilAttachmentWrite,
    /// @brief 셰이더 쓰기이다. 저장 이미지·storage buffer 쓰기에 쓴다.
    ShaderWrite,
    /// @brief 간접 draw 인수 읽기이다. drawIndirect가 인수를 소비할 때 쓴다.
    IndirectCommandRead,
};

/**
 * @brief 삼각형의 면을 어느 쪽에서 볼 때 버릴지 정한다.
 *
 * VkCullModeFlagBits를 옮긴 것이다. NXT는 면 하나만 버린다 — 앞뒤를 동시에
 * 버리는 조합은 쓰지 않는다.
 */
enum class CullMode : std::uint8_t {
    /// @brief 어느 면도 버리지 않는다. 파이프라인을 만들 때는 빈 플래그가 된다.
    None = 0,
    /// @brief 앞면을 버린다.
    Front,
    /// @brief 뒷면을 버린다. NXT의 기본값이다.
    Back,
};

/// @brief 정점이 감기는 두 방향 중 어느 쪽을 앞면으로 볼지 정한다.
enum class FrontFace : std::uint8_t {
    /// @brief 반시계 방향으로 감긴 면을 앞면으로 본다. Vulkan의 기본값이다.
    CounterClockwise = 0,
    /// @brief 시계 방향으로 감긴 면을 앞면으로 본다.
    Clockwise,
};

/**
 * @brief 버퍼를 어떤 용도로 쓸지 나타내는 비트 집합이다.
 *
 * VkBufferUsageFlagBits를 옮긴 것이다. backend 구현부가 vk 플래그로 번역한다.
 */
enum class BufferUsage : std::uint32_t {
    /// @brief 용도를 지정하지 않는다. 읽지도 쓰지도 않는다.
    None = 0,
    /// @brief 정점 버퍼로 쓴다.
    Vertex = 1u << 0,
    /// @brief 인덱스 버퍼로 쓴다.
    Index = 1u << 1,
    /// @brief 셰이더의 균일 상수로 쓴다.
    Uniform = 1u << 2,
    /// @brief 셰이더의 저장 버퍼로 쓴다.
    Storage = 1u << 3,
    /// @brief 다른 리소스로 복사하는 원본이다.
    TransferSrc = 1u << 4,
    /// @brief 다른 리소스로 복사되는 대상이다.
    TransferDst = 1u << 5,
    /// @brief 간접 draw 인수 버퍼로 쓴다.
    Indirect = 1u << 6,
};

/**
 * @brief 두 용도를 합친다.
 */
[[nodiscard]]
constexpr BufferUsage operator|(BufferUsage lhs, BufferUsage rhs) noexcept {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(lhs) | static_cast<std::uint32_t>(rhs));
}

/// @brief 기존 용도에 더한다.
constexpr BufferUsage& operator|=(BufferUsage& lhs, BufferUsage rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

/**
 * @brief 이미지를 어떤 용도로 쓸지 나타내는 비트 집합이다.
 *
 * VkImageUsageFlagBits를 옮긴 것이다. backend 구현부가 vk 플래그로 번역한다.
 * 비트 위치는 BufferUsage와 같게 두었다 — 두 집합을 오갈 때 어느 비트가 전송인지
 * 다시 세지 않아도 된다.
 */
enum class ImageUsage : std::uint32_t {
    /// @brief 용도를 지정하지 않는다. 읽지도 쓰지도 않는다.
    None = 0,
    /// @brief 색 부착물로 쓴다.
    ColorAttachment = 1u << 0,
    /// @brief 깊이·스텐실 부착물로 쓴다.
    DepthStencilAttachment = 1u << 1,
    /// @brief 셰이더에서 텍스처로 읽는다.
    Sampled = 1u << 2,
    /// @brief 셰이더에서 저장 이미지로 읽고 쓴다.
    Storage = 1u << 3,
    /// @brief 다른 리소스로 복사하는 원본이다.
    TransferSrc = 1u << 4,
    /// @brief 다른 리소스로 복사되는 대상이다.
    TransferDst = 1u << 5,
};

/// @brief 두 용도를 합친다.
[[nodiscard]]
constexpr ImageUsage operator|(ImageUsage lhs, ImageUsage rhs) noexcept {
    return static_cast<ImageUsage>(static_cast<std::uint32_t>(lhs) | static_cast<std::uint32_t>(rhs));
}

/// @brief 기존 용도에 더한다.
constexpr ImageUsage& operator|=(ImageUsage& lhs, ImageUsage rhs) noexcept {
    lhs = lhs | rhs;
    return lhs;
}

/// @brief image barrier가 다루는 측면이다.
enum class ImageAspect : std::uint8_t {
    /// @brief 색 측면이다.
    Color,
    /// @brief 깊이 측면이다.
    Depth,
};

/**
 * @brief image가 GPU에서 어떤 layout으로 쓰이는지 나타낸다.
 *
 * 2-B2는 업로드·밉 생성·셰이더 읽기에 필요한 네 가지만 표현한다.
 * render pass attachment layout은 기존처럼 render pass가 소유한다.
 */
enum class ImageLayout : std::uint8_t {
    /// @brief 아직 layout이 정해지지 않았다. 첫 전이의 oldLayout이다.
    Undefined = 0,
    /// @brief 전송 복사의 대상이다.
    TransferDstOptimal,
    /// @brief 전송 복사·blit의 원본이다.
    TransferSrcOptimal,
    /// @brief 셰이더가 텍스처로 읽는다.
    ShaderReadOnlyOptimal,
    /// @brief 색 부착물로 쓴다.
    ColorAttachmentOptimal,
    /// @brief 깊이·스텐실 부착물로 쓴다.
    DepthStencilAttachmentOptimal,
    /// @brief 셰이더가 읽고 쓸 수 있는 일반 layout이다. 저장 이미지용이다.
    General,
    /// @brief 제시 대기 상태이다. render pass의 final layout이다.
    PresentSrc,
};

/**
 * @brief 깊이 테스트가 새 조각의 깊이를 버퍼의 값과 비교하는 방법이다.
 *
 * VkCompareOp를 그대로 옮겼다. 깊이 테스트가 켜져 있으면 비교에 통과한 조각만
 * 색 부착물에 쓰이고, 통과한 조각의 깊이는 DepthState::writeEnabled에 따라 버퍼를
 * 갱신한다.
 *
 * NXT의 관례는 작은 z가 앞이다 — clip 공간에서 z가 작을수록 카메라에 가깝다.
 * 그래서 기본값인 Less가 "앞에 있는 것이 이긴다"를 뜻한다.
 */
enum class CompareOp : std::uint8_t {
    /// @brief 항상 실패한다. 테스트를 끄려면 이 값이 아니라 testEnabled를 끈다.
    Never = 0,
    /// @brief 새 깊이가 버퍼보다 작을 때 통과한다.
    Less,
    /// @brief 새 깊이가 버퍼와 같을 때 통과한다.
    Equal,
    /// @brief 새 깊이가 버퍼보다 작거나 같을 때 통과한다.
    LessOrEqual,
    /// @brief 새 깊이가 버퍼보다 클 때 통과한다.
    Greater,
    /// @brief 새 깊이가 버퍼와 다를 때 통과한다.
    NotEqual,
    /// @brief 새 깊이가 버퍼보다 크거나 같을 때 통과한다.
    GreaterOrEqual,
    /// @brief 항상 통과한다. 나중에 그린 것이 앞에 온다.
    Always,
};

} // namespace nxt::graphics::rhi
