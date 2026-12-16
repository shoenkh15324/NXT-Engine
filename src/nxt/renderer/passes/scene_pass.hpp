#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/frame_context.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief 씬 패스 생성 설정이다.
 */
struct ScenePassDesc {
    /// @brief 색 부착물의 형식.
    rhi::Format colorFormat{rhi::Format::Undefined};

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
};

/**
 * @brief 월드·클립 공간 오브젝트를 현재 프레임 부착물에 그리는 메인 씬 패스이다.
 *
 * 패스 계약은 `renderer/passes/render_pass.hpp`에 둔다. 호출자가 만든
 * `rhi::RenderPassDesc`를 받아 begin/end를 기록하고, 부착물 이미지는 만들지
 * 않는다. 오브젝트별 변환·색은 push constant로 넘기고, base color 텍스처는
 * 오브젝트마다 descriptor set을 묶는다. GPU 메시는 indexed draw를, 메시가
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
    ScenePass(const rhi::Device& device, const ScenePassDesc& desc,
              const rhi::DescriptorSetLayout& textureLayout);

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
     * 오브젝트마다 base color descriptor set을 묶는다. 텍스처 핸들이 무효이거나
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
     * 색·깊이 부착물에 대한 쓰기만 선언한다. 텍스처 descriptor는 렌더러가
     * 소유하는 persistent 자원이므로 그래프 접근 선언에 넣지 않는다.
     *
     * @param[in] callback 실행 때 호출할 기록 콜백이다.
     * @return 선언된 패스 인덱스이다.
     */
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                        PassCallback callback) const;

    /// @brief 만들어 둔 파이프라인 수를 반환한다. 생성자 뒤에는 종류 수와 같다.
    [[nodiscard]]
    std::size_t pipelineCount() const noexcept;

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

    /// @brief 키에 맞는 파이프라인을 만들거나 캐시에서 꺼낸다. 기록 중에는 부르지 않는다.
    [[nodiscard]]
    rhi::GraphicsPipeline getOrCreatePipeline(const PipelineKey& key, const rhi::Shader& vertexShader,
                                              const rhi::Shader& fragmentShader,
                                              const rhi::DescriptorSetLayout& textureLayout);

    /// @brief 키에 맞는 캐시된 파이프라인을 찾는다. 없으면 nullptr이다.
    [[nodiscard]]
    const rhi::GraphicsPipeline* findPipeline(const PipelineKey& key) const noexcept;

    /// @brief 정점 stride와 속성 배치, descriptor layout으로 파이프라인을 만든다.
    [[nodiscard]]
    rhi::GraphicsPipeline createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                         const PipelineKey& key, std::uint32_t vertexStride,
                                         std::span<const rhi::VertexAttribute> attributes,
                                         const rhi::DescriptorSetLayout& textureLayout) const;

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

    /// @brief 모든 오브젝트가 공유하는 단위 삼각형 정점 버퍼이다.
    rhi::BufferAllocation vertexBuffer_{};
};

} // namespace nxt::renderer
