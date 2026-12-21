#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/frame_context.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <optional>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief 씬 패스 생성 설정이다.
 */
struct ScenePassDesc {
    /// @brief 색 부착물의 형식.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief offscreen 색 부착물의 형식이다. 다르면 그 형식의 파이프라인도 만들어 둔다.
    rhi::Format offscreenColorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식. RenderPassDesc::depthFormat과 같아야 한다.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief 깊이 테스트·쓰기를 켤지 여부. false면 draw 순서가 앞뒤를 정한다.
    bool depthEnabled{false};

    /// @brief 버텍스 단계 SPIR-V 워드 배열. 계약 검증에 실패하면 assert한다.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 프래그먼트 단계 SPIR-V 워드 배열. 계약 검증에 실패하면 assert한다.
    std::span<const std::uint32_t> fragmentShader;
};

/**
 * @brief 씬 패스 기록에 필요한 레지스트리 묶음이다.
 *
 * 소유권은 Renderer에 있고, 기록하는 동안만 빌려 쓴다.
 */
struct ScenePassResources {
    /// @brief GPU Mesh 핸들 레지스트리.
    const MeshRegistry& meshes;

    /// @brief GPU Texture 핸들 레지스트리.
    const TextureRegistry& textures;

    /// @brief 텍스처 없는 오브젝트의 set을 채울 1x1 텍스처.
    TextureHandle fallbackTexture;

    /// @brief 그림자 샘플링 descriptor set이다 (set 2).
    rhi::DescriptorSet shadowParamsSet{};
};

/**
 * @brief 씬 패스가 마지막 record()에서 한 바인딩·생성 횟수이다 (4-B2).
 */
struct ScenePassStats {
    /// @brief 그린 오브젝트 수이다.
    std::size_t draws{0};

    /// @brief 재질(base color 텍스처) set을 bind한 횟수이다. set이 바뀔 때만 센다.
    std::size_t materialBinds{0};

    /// @brief 프레임 공통 uniform set을 bind한 횟수이다. 파이프라인이 바뀔 때만 센다.
    std::size_t frameSetBinds{0};

    /// @brief record() 안에서 만든 파이프라인 수이다. 계약상 0이다.
    std::size_t pipelineCreations{0};
};

/**
 * @brief 월드·클립 공간 오브젝트를 현재 프레임 부착물에 그리는 메인 씬 패스이다.
 *
 * descriptor set은 두 층이다 (4-B2). set 0은 프레임 공통 uniform(카메라·조명)이고
 * 슬롯을 kFrameUniformSlots개 두어 레인별로 하나씩 쓴다. set 1은 재질의 base color
 * 텍스처 한 장이다. 텍스처 set은 업로드 직후 한 번만 기록하므로 프레임 중에는
 * bind만 한다. 재질 스칼라(색·metallic·roughness)는 push constant로 넘긴다.
 *
 * 오브젝트별 변환·색은 push constant로 넘기고, GPU 메시는 indexed draw를, 메시가
 * 없는 오브젝트는 공유 단위 삼각형 폴백을 쓴다.
 *
 * 파이프라인은 상태 키로 캐시한다. 생성자에서 두 종류(UnitTriangle,
 * IndexedMesh)를 한 번씩 만들고, 기록 중에는 만들지 않는다.
 *
 * @note 수명을 가진 객체다. 디바이스보다 먼저 만들어지고 디바이스보다 먼저
 *       파괴되어야 한다.
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 */
class ScenePass {
public:
    /**
     * @param[in] device        파이프라인과 버퍼를 만들 디바이스.
     * @param[in] desc          부착물 형식·깊이 여부·셰이더 묶음.
     * @param[in] textureLayout base color 텍스처의 descriptor set layout. 이 객체보다 오래 산다.
     */
    ScenePass(const rhi::Device& device, const ScenePassDesc& desc, const rhi::DescriptorSetLayout& textureLayout,
              const rhi::DescriptorSetLayout& shadowParamsLayout);

    /**
     * @brief 파이프라인과 정점 버퍼를 해제한다.
     *
     * GPU가 아직 쓰고 있을 수 있으므로 device.waitIdle() 뒤에 부른다.
     */
    ~ScenePass();

    /**
     * @brief 파이프라인과 정점 버퍼를 해제한다. 여러 번 불러도 안전하다.
     *
     * 파이프라인 layout이 descriptor set layout을 참조하므로, set layout을
     * 파괴하기 전에 호출해야 한다.
     */
    void destroy() noexcept;

    ScenePass(const ScenePass&) = delete;
    ScenePass& operator=(const ScenePass&) = delete;
    ScenePass(ScenePass&&) = delete;
    ScenePass& operator=(ScenePass&&) = delete;

    /**
     * @brief 이번 프레임의 visible 오브젝트를 기록한다.
     *
     * 프레임 공통 uniform을 레인 슬롯에 복사해 set 0을 한 번 bind하고, 오브젝트마다
     * base color descriptor set을 set 1로 bind한다. 텍스처 핸들이 무효이거나
     * 레지스트리에 없으면 fallbackSet을 묶고 `useTexture = 0`으로 넘겨 프래그먼트가
     * 샘플링을 건너뛰게 한다.
     *
     * @param[in,out] encoder   기록 중인 command buffer의 창구.
     * @param[in]     target    부착물 · 크기 · clear 값.
     * @param[in]     context   이번 프레임의 visible 목록과 뷰·투영 행렬.
     * @param[in]     resources 메시·텍스처 레지스트리와 fallback 텍스처 묶음.
     */
    void record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, const FrameContext& context,
                const ScenePassResources& resources) const;

    /**
     * @brief 이 패스를 그래프 노드로 선언한다.
     *
     * 색·깊이 부착물에 대한 쓰기와, 그림자 맵이 있으면 그 샘플링 읽기를 선언한다 (4-C3).
     * 텍스처·uniform descriptor는 렌더러가 소유하는 persistent 자원이므로 그래프
     * 접근 선언에 넣지 않는다.
     *
     * @param[in] shadowMap 그림자 맵 참조이다. 없으면 읽기를 선언하지 않는다.
     * @param[in] callback  실행 때 호출할 기록 콜백이다.
     * @return 선언된 패스 인덱스이다.
     */
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                        std::optional<ResourceRef> shadowMap, PassCallback callback) const;

    /// @brief 만들어 둔 파이프라인 수를 반환한다. 생성자 뒤에는 종류 수와 같다.
    [[nodiscard]]
    std::size_t pipelineCount() const noexcept;

    /**
     * @brief 지금까지 프레임 공통 uniform set에 기록한 descriptor 수이다.
     *
     * 생성 때 슬롯마다 한 번 기록하고, 프레임을 기록할 때는 늘지 않는다.
     */
    [[nodiscard]]
    std::size_t descriptorUpdates() const noexcept;

    /// @brief 마지막 record()의 바인딩·생성 통계이다.
    [[nodiscard]]
    ScenePassStats lastStats() const noexcept;

private:
    enum class PipelineKind : std::uint8_t {
        UnitTriangle,
        IndexedMesh,
    };

    /// @brief 파이프라인 캐시 키이다. 재질 변형이 생기면 여기에 키를 더한다.
    struct PipelineKey {
        PipelineKind kind{PipelineKind::UnitTriangle};
        rhi::Format colorFormat{rhi::Format::Undefined};
        rhi::Format depthFormat{rhi::Format::Undefined};
        bool depthEnabled{false};

        [[nodiscard]]
        bool operator<(const PipelineKey& other) const noexcept {
            if (kind != other.kind) {
                return kind < other.kind;
            }
            if (colorFormat != other.colorFormat) {
                return static_cast<std::uint32_t>(colorFormat) < static_cast<std::uint32_t>(other.colorFormat);
            }
            if (depthFormat != other.depthFormat) {
                return static_cast<std::uint32_t>(depthFormat) < static_cast<std::uint32_t>(other.depthFormat);
            }
            return depthEnabled < other.depthEnabled;
        }
    };

    /// @brief 형식별 파이프라인 키를 만든다. record()에서는 target 형식으로 고른다.
    [[nodiscard]]
    PipelineKey keyFor(PipelineKind kind, rhi::Format colorFormat) const noexcept {
        const PipelineKey& base = (kind == PipelineKind::UnitTriangle) ? unitKey_ : indexedKey_;
        PipelineKey key = base;
        key.colorFormat = colorFormat;
        return key;
    }

    /// @brief 키에 맞는 파이프라인을 만들거나 캐시에서 꺼낸다. 기록 중에는 부르지 않는다.
    [[nodiscard]]
    rhi::GraphicsPipeline getOrCreatePipeline(const PipelineKey& key, const rhi::Shader& vertexShader,
                                              const rhi::Shader& fragmentShader,
                                              const rhi::DescriptorSetLayout& textureLayout,
                                              const rhi::DescriptorSetLayout& shadowParamsLayout);

    /// @brief 키에 맞는 캐시된 파이프라인을 찾는다. 없으면 nullptr이다.
    [[nodiscard]]
    const rhi::GraphicsPipeline* findPipeline(const PipelineKey& key) const noexcept;

    /// @brief 정점 stride와 속성 배치, descriptor layout으로 파이프라인을 만든다.
    [[nodiscard]]
    rhi::GraphicsPipeline createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                         const PipelineKey& key, std::uint32_t vertexStride,
                                         std::span<const rhi::VertexAttribute> attributes,
                                         const rhi::DescriptorSetLayout& textureLayout,
                                         const rhi::DescriptorSetLayout& shadowParamsLayout) const;

    /// @brief 프레임 공통 uniform의 layout·pool·슬롯을 만든다. 생성자에서만 부른다.
    void createFrameUniforms();

    /// @brief 단위 삼각형 정점 세 개를 담은 정점 버퍼를 만든다.
    void createUnitTriangle();

    /// @brief 파이프라인과 버퍼를 만들 디바이스. 이 객체보다 오래 산다.
    const rhi::Device& device_;

    /// @brief 메시 없는 오브젝트가 쓰는 파이프라인 키이다.
    PipelineKey unitKey_;

    /// @brief 업로드 메시가 쓰는 파이프라인 키이다.
    PipelineKey indexedKey_;

    /// @brief 상태 키로 만든 파이프라인이다. 생성자에서만 채운다.
    std::map<PipelineKey, rhi::GraphicsPipeline> pipelines_;

    /// @brief 파이프라인을 만든 누적 횟수이다. record() 안에서 늘면 계약 위반이다.
    std::size_t pipelineCreations_{0};

    /// @brief 모든 오브젝트가 공유하는 단위 삼각형 정점 버퍼이다.
    rhi::BufferAllocation vertexBuffer_{};

    /// @brief 프레임 공통 uniform block의 descriptor set layout이다. 파이프라인이 참조한다.
    rhi::DescriptorSetLayout frameUniformLayout_{};

    /// @brief 프레임 공통 uniform set을 발급하는 pool이다.
    rhi::DescriptorPool frameUniformPool_{};

    /// @brief 레인 슬롯별 프레임 공통 uniform buffer이다.
    std::array<rhi::BufferAllocation, kFrameUniformSlots> frameUniformBuffers_{};

    /// @brief 레인 슬롯별 프레임 공통 uniform descriptor set이다.
    std::array<rhi::DescriptorSet, kFrameUniformSlots> frameUniformSets_{};

    /// @brief 슬롯별 상시 매핑 주소이다. 생성 때 매핑하고 소멸 때 푼다.
    std::array<void*, kFrameUniformSlots> frameUniformMapped_{};

    /// @brief 프레임 공통 uniform set에 기록한 누적 descriptor 수이다.
    std::size_t frameSetUpdates_{0};

    /// @brief 마지막 record()의 통계이다. record()가 const라 mutable이다.
    mutable ScenePassStats lastStats_{};
};

} // namespace nxt::renderer
