#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/passes/volumetric/transfer_function_model.hpp>
#include <nxt/renderer/world/scene_proxy.hpp>
#include <nxt/ui/ui_types.hpp>
#include <span>

namespace nxt::renderer {

/**
 * @brief RHI 타입을 짧게 쓰기 위한 별칭이다.
 *
 * 헤더에서 using namespace를 전개하면 이 헤더를 include하는 모든 TU에 rhi의 이름이
 * 풀린다. 공개 계약인 헤더에서는 별칭 하나만 노출하고 타입은 rhi::로 한정한다.
 */
namespace rhi = ::nxt::graphics::rhi;

struct SceneProxy;
class BatchList;

/// @brief 후처리 HDR 중간 색 형식이다.
inline constexpr rhi::Format kHdrColorFormat = rhi::Format::R32G32B32A32Sfloat;

/// @brief 환경 프리셋이다 (4-A5). 3 키가 순환한다.
enum class EnvironmentPreset : std::uint8_t {
    Dark,
    Neutral,
    Scientific,
};

/// @brief 프리셋을 로그·JSON에 쓸 이름으로 바꾼다.
[[nodiscard]]
const char* environmentPresetName(EnvironmentPreset preset) noexcept;

/// @brief 배경 스카이박스 방식이다 (5-D1).
enum class SkyboxMode : std::uint8_t {
    Procedural, ///< 4-A5 절차적 하늘이다.
    Cubemap,    ///< pre-filtered environment cubemap이다.
    Off,        ///< 배경 스카이를 그리지 않는다.
};

/// @brief 스카이박스 모드를 로그·CLI에 쓸 이름으로 바꾼다.
[[nodiscard]]
const char* skyboxModeName(SkyboxMode mode) noexcept;

/**
 * @brief 볼륨 전송 함수(tf) 프리셋 별칭이다 (6-B3, 6-C3에서 프리셋 확장).
 *
 * EnvironmentPreset과 같은 자리에 두는 이유는 렌더러·엔진·CLI가 공유하는
 * 프레임 계약이기 때문이다. 실제 프리셋 정의·이름·키는
 * transfer_function_model.hpp가 단일 출처이다.
 */
using VolumeTransferPreset = TransferFunctionPreset;

/// @brief 전송 함수 프리셋 수이다. 프리셋 열거 순서와 같다.
inline constexpr std::uint32_t kVolumeTransferPresetCount = kTransferFunctionPresetCount;

/// @brief 전송 함수 프리셋을 로그·CLI에 쓸 이름으로 바꾼다.
[[nodiscard]]
const char* volumeTransferPresetName(VolumeTransferPreset preset) noexcept;

/// @brief 프레임 레인 timestamp query 배치이다 (4-C4, 5-D5).
inline constexpr std::uint32_t kTimestampFrameBegin = 0;
inline constexpr std::uint32_t kTimestampFrameEnd = 1;
inline constexpr std::uint32_t kTimestampShadowBegin = 2;
inline constexpr std::uint32_t kTimestampShadowEnd = 3;
inline constexpr std::uint32_t kTimestampIblBegin = 4;
inline constexpr std::uint32_t kTimestampIblEnd = 5;
inline constexpr std::uint32_t kTimestampPostProcessBegin = 6;
inline constexpr std::uint32_t kTimestampPostProcessEnd = 7;
inline constexpr std::uint32_t kTimestampVolumetricBegin = 8;
inline constexpr std::uint32_t kTimestampVolumetricEnd = 9;
inline constexpr std::uint32_t kFrameTimestampCount = 10;

/**
 * @brief 이번 프레임의 기본 환경 상태이다 (4-A5).
 *
 * 시작값은 RenderFeatures에서 오고, 실행 중 1/2/3 전환은 Engine이 갱신해
 * 매 프레임 이 값으로 넘긴다. gridScale은 시작 설정(--grid-scale)만으로 정해진다.
 */
struct EnvironmentSettings {
    /// @brief 배경 스카이박스 방식이다.
    SkyboxMode skybox = SkyboxMode::Cubemap;

    /// @brief 기준면 그리드를 그릴지 여부이다.
    bool grid = true;

    /// @brief 하늘·그리드 색 프리셋이다.
    EnvironmentPreset preset = EnvironmentPreset::Dark;

    /// @brief minor 칸 한 변의 길이(미터)이다. major 칸은 이 값의 10배다.
    float gridScale = 1.0f;
};

/**
 * @brief 한 프레임 동안만 사는 렌더러 쪽 임시 상태이다.
 *
 * 프레임을 넘어 살아남는 것(월드, GPU 핸들, 메시)은 World가 들고, 이번 프레임을 그리는
 * 동안에만 쓰고 버리는 것을 이 구조체가 든다 (scene_world.md §5). 컬링 결과인
 * visible 목록과 카메라의 뷰·투영 행렬을 든다.
 *
 * engine이 넘긴 engine::FrameTarget을 renderer의 어휘로 옮긴 값이다. 의존 방향이
 * engine → renderer라서 renderer는 engine을 include할 수 없고, 그 변환은 두 계층을
 * 잇는 쪽(engine 또는 앱)이 한다.
 *
 * @note 값 타입이다. 매 프레임 스택에 만들고 제출이 끝나면 버린다.
 * @note Thread safety: thread-safe하지 않다. 기록하는 스레드 하나만 쓴다.
 */
struct FrameContext {
    /// @brief 이번 프레임의 색 부착물이다. 보통 swapchain 이미지의 view이다.
    rhi::ImageView color;

    /**
     * @brief color view가 가리키는 실제 이미지이다.
     *
     * view 핸들로는 이미지를 되찾을 수 없어 카피 패스의 blit 대상처럼 이미지
     * 핸들이 필요한 패스를 위해 함께 넘긴다. 보통 swapchain.image(imageIndex)이다.
     */
    rhi::Image colorImage;

    /// @brief color의 픽셀 형식이다. RenderPassDesc::colorFormat과 같은 값이다.
    rhi::Format colorFormat = rhi::Format::Undefined;

    /// @brief 이번 프레임의 깊이 부착물이다. 프레임 루프가 만든 깊이 view이다.
    rhi::ImageView depth;

    /// @brief depth view가 가리키는 실제 이미지이다. 그리드 패스의 깊이 배리어 대상이다.
    rhi::Image depthImage;

    /// @brief depth의 픽셀 형식이다. 파이프라인을 만들 때 쓴 값과 같아야 한다.
    rhi::Format depthFormat = rhi::Format::Undefined;

    /// @brief 렌더 영역의 크기이다. 두 부착물의 크기와 같아야 한다.
    rhi::Extent2D extent;

    /// @brief 이번 프레임의 레인 인덱스이다. FrameTarget::frameIndex와 같다.
    ///        지연 파괴와 후속 패스가 프레임 단위 자원을 고르는 데 쓴다.
    std::uint32_t frameIndex = 0;

    /// @brief 제출된 지금까지의 프레임 번호이다 (6-A3). 레인과 달리 단조 증가한다.
    ///        프레임 사이에 상태를 잇는 링 슬롯(입자 상태 체이닝)을 고르는 데 쓴다.
    std::uint64_t frameNumber = 0;

    /// @brief 이번 프레임 레인의 timestamp query pool이다 (4-C4). 미지원이면 pool이 무효하다.
    rhi::TimestampQueryPool timestamps{};

    /// @brief 이번 프레임의 월드 -> 뷰 변환이다. World 공간 오브젝트에만 적용한다.
    math::Mat4 view{};

    /// @brief 이번 프레임의 뷰 -> clip 변환이다. World 공간 오브젝트에만 적용한다.
    math::Mat4 projection{};

    /// @brief 이번 프레임의 기본 환경 상태이다 (4-A5).
    EnvironmentSettings environment{};

    /// @brief 이번 프레임의 볼륨 전송 함수 프리셋 라벨이다 (6-B3). 시작값은 RenderFeatures에서
    ///        오고 실행 중 4 키 전환은 Engine이 갱신해 매 프레임 이 값으로 넘긴다.
    VolumeTransferPreset volumeTransfer = VolumeTransferPreset::BlueRed;

    /// @brief 활성 전송 함수가 색을 볼륨 텍스처 GBA에서 읽을지 여부이다 (6-C3).
    ///        GPU LUT가 현재 활성 모델을 담으므로 셰이더는 이 플래그와 LUT만 본다.
    bool volumeTransferTexelColor = false;

    /**
     * @brief 이번 프레임에 그릴 visible 오브젝트 목록이다.
     *
     * Engine이 buildDrawList()로 채운 DrawList의 뷰를 넘긴다. 비어 있으면
     * clear만 하고 draw는 기록하지 않는다.
     *
     * @note World의 오브젝트를 가리킨다. World를 수정하지 않는 동안, 이번
     *       프레임 동안만 유효하다.
     */
    std::span<const SceneProxy* const> drawList{};

    /**
     * @brief 이번 프레임에 만든 배치 목록이다 (4-D1).
     *
     * 컬링 결과에서 만든 배치 목록을 가리킨다. 인스턴싱이 꺼져 있으면 nullptr이다.
     * 4-D3부터 instanced draw 기록이 이 목록을 소비한다.
     *
     * @note Engine이 소유한 BatchList를 가리킨다. 이번 프레임 동안만 유효하다.
     */
    const BatchList* batchList{nullptr};

    /// @brief 뷰 공간에서 표면 -> 광원 방향 단위 벡터이다.
    math::Vec3 lightDirection{0.408f, 0.816f, 0.408f};

    /// @brief 월드 공간에서 표면 -> 광원 방향 단위 벡터이다.
    math::Vec3 lightDirectionWorld{0.408f, 0.816f, 0.408f};

    /// @brief 선형 RGB 최종 광원 색이다 (color x intensity).
    math::Vec3 lightColor{1.0f, 1.0f, 1.0f};

    /// @brief 상수 ambient 조도이다 (선형 RGB).
    math::Vec3 ambient{0.03f, 0.03f, 0.03f};

    /// @brief 월드 공간 카메라 위치이다.
    math::Vec3 cameraPosition{0.0f, 0.0f, 0.0f};

    /// @brief per-object draw를 RHI drawMulti 번들로 기록할지 여부이다.
    bool multiDraw{false};

    /// @brief per-object draw를 간접 버퍼 기반 drawIndirect 경로로 기록할지 여부이다.
    bool indirect{false};

    /// @brief 구간별 다중 간접 draw와 오브젝트 레코드 storage buffer를 사용할지 여부이다 (5-C5).
    bool multiIndirect{false};

    /// @brief GPU 컬링 경로를 사용할지 여부이다 (5-C4).
    bool gpuCull{false};

    /// @brief CPU 프러스텀 컬링을 켤지 여부이다 (5-C4 GPU 컬링 셰이더가 같은 조건을 쓴다).
    bool cullingEnabled{true};

    /// @brief GPU 컬링 입력으로 올릴 전체 월드 오브젝트 목록이다 (5-C4).
    std::span<const SceneProxy> worldObjects{};

    /// @brief 이번 프레임에 그릴 중립 UI draw 데이터이다. nullptr이면 UI 패스를 건너뛴다.
    const ui::UiDrawData* uiDrawData{nullptr};
};

/**
 * @brief 프레임 임시 상태에 clear 색을 붙여 render pass 기술자로 만든다.
 *
 * 패스는 rhi::RenderPassDesc만 받으므로(rhi.md §10), 어느 부착물에 그릴지 아는 쪽이
 * 이 변환을 한 번만 한다. clear 색은 렌더러의 정책이므로 여기서 정하지 않고 호출자가
 * 넘긴다.
 *
 * @param[in] context    이번 프레임의 부착물과 크기.
 * @param[in] clearColor 색 부착물을 지울 때 채울 색.
 * @return 두 부착물과 크기, clear 색을 채운 기술자. clearDepth는 기본값(1.0)이다.
 */
[[nodiscard]]
rhi::RenderPassDesc makeRenderPassDesc(const FrameContext& context, rhi::ClearColor clearColor) noexcept;

/**
 * @brief offscreen 원본을 swapchain으로 raw copy할 때 채널 순서를 바꿔야 하는지 반환이다.
 *
 * 8비트 RGBA offscreen을 BGRA swapchain으로 그대로 복사하는 기존 경로에서만 true이다.
 * HDR 부동점 중간 버퍼는 선형 RGB 그대로 후처리에 전달하므로 스왑하지 않는다.
 */
[[nodiscard]]
bool needsChannelSwap(rhi::Format targetFormat, rhi::Format contextFormat) noexcept;

} // namespace nxt::renderer
