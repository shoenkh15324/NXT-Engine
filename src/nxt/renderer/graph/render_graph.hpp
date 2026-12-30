#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief 자원에 대한 접근 방식을 나타내는 usage이다.
 *
 * 읽기 쪽(Sampled, DepthRead, StorageRead, TransferSrc)과 쓰기 쪽
 * (ColorAttachment, DepthWrite, StorageWrite, TransferDst)으로 나뉜다.
 * 패스 선언에서 읽기 목록에 쓰기 usage를 넣거나 반대면 컴파일이 거부한다.
 *
 * `Present`와 `Undefined`는 패스가 하는 접근이 아니라 가져온 자원이 프레임
 * 시작·끝에 놓이는 상태이다. `Present`는 present 대기 layout, `Undefined`는 아직
 * 한 번도 기록하지 않은 이미지를 뜻하며 둘 다 패스의 읽기·쓰기 목록에는 쓸 수 없다.
 */
enum class ResourceUsage : std::uint8_t {
    ColorAttachment,
    DepthRead,
    DepthWrite,
    Sampled,
    TransferSrc,
    TransferDst,
    StorageRead,
    StorageWrite,
    /// @brief 프레임 밖 소유자에게 제시 가능한 상태로 돌려준다. 패스 접근이 아니다.
    Present,
    /// @brief 아직 기록하지 않은 가져온 자원의 프레임 시작 상태이다 (5-D3). 패스 접근이 아니다.
    Undefined,
};

/// @brief usage가 읽기 쪽인지 반환한다.
[[nodiscard]]
bool isReadUsage(ResourceUsage usage) noexcept;

/**
 * @brief 그래프에 등록된 자원을 가리키는 참조이다.
 *
 * 등록 순서를 인덱스로 돌고 있다. 유효하지 않으면 compile()이 거부한다.
 */
struct ResourceRef {
    static constexpr std::size_t kInvalidIndex = static_cast<std::size_t>(-1);

    std::size_t index{kInvalidIndex};

    [[nodiscard]]
    constexpr bool valid() const noexcept {
        return index != kInvalidIndex;
    }
};

/**
 * @brief transient 자원의 서술이다.
 *
 * 실제 할당은 하지 않으며 4-A2의 프레임 로컬 풀이 이 서술을 키로 쓴다.
 */
struct ResourceDesc {
    std::string name;
    rhi::Format format{rhi::Format::Undefined};
    rhi::Extent2D extent{};
    std::uint32_t mipLevels{1};
    /// @brief 배열 레이어 수이다. 큐브맵은 6이다 (5-D3).
    std::uint32_t arrayLayers{1};
};

/// @brief 패스가 자원에 접근하는 방식 하나이다.
struct ResourceAccess {
    ResourceRef resource{};
    ResourceUsage usage{ResourceUsage::Sampled};
};

/**
 * @brief 패스 실행 중 자기 자원의 실제 이미지·뷰를 찾는 창구이다.
 *
 * transient 자원의 실제 할당은 그래프 실행이 소유하므로, 콜백은 이 창구로만
 * 이미지·뷰를 얻는다. 프레임 밖으로 핸들을 내보내지 않는 계약을 지키기 위해서다.
 */
struct PassResources {
    /// @brief 참조에 해당하는 이미지를 돌려준다. 없으면 무효 핸들이다.
    std::function<rhi::Image(ResourceRef)> image;

    /// @brief 참조에 해당하는 뷰를 돌려준다. 없으면 무효 핸들이다.
    std::function<rhi::ImageView(ResourceRef)> view;
};

/**
 * @brief 패스 실행 콜백이다.
 *
 * 그래프 실행(4-A3)이 패스를 순서대로 호출한다. 콜백은 begin/end를 포함해
 * 패스 기록을 스스로 책임진다. transient 자원은 PassResources로 찾는다.
 */
using PassCallback =
    std::function<void(rhi::CommandEncoder& encoder, const FrameContext& context, const PassResources& resources)>;

/// @brief 패스 하나에 대한 선언이다.
/// @brief 패스가 기록될 command encoder 도메인이다 (5-C3).
enum class PassDomain : std::uint8_t {
    Graphics, ///< 그래픽스 command encoder.
    Compute,  ///< 별도 compute command encoder. compute 큐 또는 그래픽스 큐로 제출된다.
};

struct PassDesc {
    std::string name;
    std::vector<ResourceAccess> reads;
    std::vector<ResourceAccess> writes;
    /// @brief 실행 콜백이다. 선언만 하는 테스트에서는 비워 둘 수 있다.
    std::optional<PassCallback> callback;
    /// @brief 패스를 기록할 도메인이다. 기본값은 그래픽스다.
    PassDomain domain{PassDomain::Graphics};
};

/**
 * @brief 자원이 쓰이는 패스 범위이다.
 *
 * firstPass와 lastPass는 선언 인덱스이다. 실행 순서는 passPlans가 정한다.
 */
struct ResourceLifetime {
    ResourceRef resource{};
    std::size_t firstPass{0};
    std::size_t lastPass{0};
    bool transient{false};
};

/**
 * @brief 패스 앞에서 자원 하나에 걸 배리어이다.
 *
 * from이 없으면 첫 사용이라 Undefined에서 시작한다.
 */
struct BarrierStep {
    ResourceRef resource{};
    std::optional<ResourceUsage> from;
    ResourceUsage to{ResourceUsage::Sampled};
};

/// @brief 패스 하나에 적용할 배리어 계획이다.
struct PassBarrierPlan {
    std::size_t passIndex{0};
    std::vector<BarrierStep> barriers;
};

/// @brief 컴파일이 거부하는 원인이다.
enum class GraphError : std::uint8_t {
    None = 0,
    UnknownResource, ///< 등록되지 않은 자원을 참조했다.
    InvalidUsage,    ///< 읽기·쓰기 목록에 맞지 않는 usage를 썼다.
    DuplicateWrite,  ///< 같은 자원을 두 번 쓴다.
    MissingProducer, ///< 가져오지 않은 자원을 읽기만 하고 쓴 패스가 없다.
    Cycle,           ///< 의존성 순환이 있다.
};

/**
 * @brief 컴파일 결과이다.
 *
 * 성공하면 passOrder에 패스 인덱스가 실행 순서대로 들어간다.
 * 실패하면 error와 함께 사람이 읽을 수 있는 detail을 남긴다.
 */
struct CompileResult {
    GraphError error{GraphError::None};
    std::string detail;
    std::vector<std::size_t> passOrder;
    /// @brief 성공했을 때만 채운다. 자원별 첫·마지막 사용 패스이다.
    std::vector<ResourceLifetime> lifetimes;
    /// @brief 성공했을 때만 채운다. 실행 순서대로 패스별 배리어이다.
    std::vector<PassBarrierPlan> passPlans;
    /**
     * @brief 성공했을 때만 채운다. 모든 패스 뒤에 기록할 마무리 전이이다.
     *
     * present처럼 패스 접근으로 표현하지 않는 종료 상태로 보낸다. 실행 순서는
     * 자원 등록 순서이다.
     */
    std::vector<BarrierStep> finalBarriers;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == GraphError::None;
    }
};

class TransientPool;

/**
 * @brief 패스·자원 선언을 받아 실행 순서를 확정하는 렌더 그래프이다.
 *
 * 선언과 실행은 분리한다. 이 클래스는 선언을 쌓고 compile()으로 검증·정렬만
 * 하며, 실제 기록은 4-A3의 실행 단계가 맡는다. transient 자원의 실제 할당과
 * 배리어는 4-A2에서 이 서술 위에 얹는다.
 *
 * @note thread-safe하지 않다. 선언과 컴파일은 한 스레드에서 한다.
 */
class RenderGraph {
public:
    /**
     * @brief 그래프 밖에서 만든 자원을 가져온다(persistent).
     *
     * @param[in] name         자원 이름. 비어 있으면 거부한다.
     * @param[in] view         가져올 이미지 뷰. 4-A1에서는 유효성을 검사하지 않는다.
     * @param[in] format       이미지 형식. Undefined면 거부한다.
     * @param[in] initialUsage 프레임 시작 시점의 상태이다. Present면 제시 대기 layout,
     *                         Undefined면 아직 기록하지 않은 이미지에서 시작한다 (5-D3).
     * @param[in] finalUsage   모든 패스 뒤에 돌려줄 상태이다. 없으면 마무리 전이를 만들지 않는다.
     * @param[in] mipLevels   배리어가 덮을 밉 단계 수이다. 0이면 거부한다 (5-D3).
     * @param[in] arrayLayers 배리어가 덮을 배열 레이어 수이다. 큐브맵은 6이다. 0이면 거부한다 (5-D3).
     * @return 등록된 참조. 이름이 비었거나 중복이거나 형식이 없거나 밉·레이어 수가 0이면 std::nullopt이다.
     */
    [[nodiscard]]
    std::optional<ResourceRef> importResource(std::string name, rhi::ImageView view, rhi::Format format,
                                              ResourceUsage initialUsage = ResourceUsage::ColorAttachment,
                                              std::optional<ResourceUsage> finalUsage = std::nullopt,
                                              std::uint32_t mipLevels = 1, std::uint32_t arrayLayers = 1);

    /**
     * @brief 그래프가 만들 transient 자원을 선언한다.
     *
     * @return 등록된 참조. 이름이 비었거나 중복이거나, 형식이 Undefined이거나,
     *         크기가 0이거나, 밉 수가 0이면 std::nullopt이다.
     */
    [[nodiscard]]
    std::optional<ResourceRef> createResource(ResourceDesc desc);

    /**
     * @brief 패스 선언을 목록 끝에 더하고 그 인덱스를 반환한다.
     *
     * 선언 단계에서는 검증하지 않는다. 참조·usage·중복 검증은 compile()이 한다.
     */
    [[nodiscard]]
    std::size_t addPass(PassDesc desc);

    /**
     * @brief 선언을 검증하고 패스 순서를 확정한다.
     *
     * 의존성은 "읽는 패스 ← 쓴 패스" 방향으로 만들고, 준비된 패스 중에서는
     * 선언 순서가 가장 작은 것을 먼저 꺼낸다. 같은 선언은 항상 같은 순서를 낸다.
     */
    [[nodiscard]]
    CompileResult compile() const;

    /**
     * @brief 컴파일된 그래프를 순서대로 실행한다.
     *
     * 패스별로 배리어를 기록한 뒤 콜백을 호출한다. 목적지가 첨부 사용
     * (ColorAttachment, DepthWrite)인 배리어는 렌더 패스 시작이 전이를
     * 맡으므로 기록하지 않는다. transient 자원은 실행 시작에 풀에서 꺼내
     * 쓰고, 끝나면 전부 돌려준다. transient가 아닌 자원의 이미지는
     * resolveImage가 돌려준다. 콜백은 PassResources로 자기 자원의 이미지와
     * 뷰를 찾는다. 모든 패스 뒤에는 마무리 배리어(finalBarriers)를 기록해
     * 가져온 자원을 선언된 종료 상태로 돌려준다.
     *
     * @pre compiled.ok()이다.
     */
    void execute(rhi::CommandEncoder& encoder, const FrameContext& context, const CompileResult& compiled,
                 TransientPool& pool, const std::function<rhi::Image(ResourceRef)>& resolveImage) const;

    /**
     * @brief 컴퓨트 패스를 별도 encoder에 기록하며 그래프를 실행한다.
     *
     * computeEncoder가 nullptr이면 모든 패스를 그래픽스 encoder에 기록한다.
     * 이 경로는 compute 패스를 먼저 제출하고 그래픽스 제출이 세마포어로 기다리는
     * 5-C3 실행 계약을 위한 것이다.
     */
    void execute(rhi::CommandEncoder& graphicsEncoder, rhi::CommandEncoder* computeEncoder,
                 const FrameContext& context, const CompileResult& compiled, TransientPool& pool,
                 const std::function<rhi::Image(ResourceRef)>& resolveImage) const;

    /// @brief 선언된 패스 수를 반환한다.
    [[nodiscard]]
    std::size_t passCount() const noexcept;

    /// @brief 등록된 자원 수를 반환한다.
    [[nodiscard]]
    std::size_t resourceCount() const noexcept;

    /// @brief 선언 인덱스의 패스 이름을 반환한다. 범위를 벗어나면 빈 이름이다.
    [[nodiscard]]
    std::string_view passName(std::size_t passIndex) const noexcept;

private:
    struct ResourceRecord {
        ResourceDesc desc;
        bool imported{false};
        std::optional<rhi::ImageView> view;
        /// @brief 가져온 자원이 프레임 시작 시점에 있다고 간주하는 usage이다.
        ResourceUsage initialUsage{ResourceUsage::ColorAttachment};
        /// @brief 모든 패스 뒤에 돌려줄 usage이다. 없으면 마무리 전이를 만들지 않는다.
        std::optional<ResourceUsage> finalUsage;
    };

    [[nodiscard]]
    bool hasResourceName(const std::string& name) const noexcept;

    /// @brief 참조·usage·중복 쓰기를 검사하고 자원별 생산자 표를 채운다.
    /// @return 실패하면 그 결과를, 성공하면 std::nullopt를 반환한다.
    [[nodiscard]]
    std::optional<CompileResult> validateAccesses(std::vector<std::vector<std::size_t>>& writers) const;

    /// @brief 가져오지 않은 자원을 읽기만 하고 쓴 패스가 없는지 검사한다.
    [[nodiscard]]
    std::optional<CompileResult> validateProducers(const std::vector<std::vector<std::size_t>>& writers) const;

    /// @brief 생산자 표로 위상 정렬한다. 성공하면 order에 실행 순서를 채운다.
    [[nodiscard]]
    std::optional<CompileResult> sortPasses(const std::vector<std::vector<std::size_t>>& writers,
                                            std::vector<std::size_t>& order) const;

    /// @brief 실행 순서에서 자원별 첫·마지막 사용 패스를 센다.
    [[nodiscard]]
    std::vector<ResourceLifetime> buildLifetimes(const std::vector<std::size_t>& order) const;

    /// @brief 실행 순서로 패스별 배리어 계획을 만들고 마무리 전이를 채운다.
    [[nodiscard]]
    std::vector<PassBarrierPlan> buildBarrierPlans(const std::vector<std::size_t>& order,
                                                   std::vector<BarrierStep>& finalBarriers) const;

    std::vector<ResourceRecord> resources_;
    std::vector<PassDesc> passes_;
};

} // namespace nxt::renderer
