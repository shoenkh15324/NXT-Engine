#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/mesh/mesh.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief Phase 1의 단위 삼각형과 2-A4의 업로드 메시를 그리는 패스이다.
 *
 * World 오브젝트는 모두 같은 단위 삼각형 정점을 공유하고 변환·색만 push constant로
 * 넘긴다. 업로드 메시는 GpuMesh의 정점·인덱스 버퍼를 묶어 indexed draw로 그린다.
 *
 * @note 수명을 가진 객체다. 디바이스보다 먼저 만들어지고 디바이스보다 먼저
 *       파괴되어야 한다.
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 */
class TrianglePass {
public:
    /**
     * @brief 파이프라인과 단위 삼각형 정점 버퍼를 만들고 그릴 준비를 한다.
     *
     * @param[in] device         파이프라인을 만들 디바이스. 이 객체보다 오래 산다.
     * @param[in] colorFormat    색 부착물의 형식. RenderPassDesc::colorFormat과 같아야 한다.
     * @param[in] depthFormat    깊이 부착물의 형식. RenderPassDesc::depthFormat과 같아야 한다.
     * @param[in] vertexShader   버텍스 단계 SPIR-V 워드 배열.
     * @param[in] fragmentShader 프래그먼트 단계 SPIR-V 워드 배열.
     * @param[in] textureLayout  base color 텍스처의 descriptor set layout. 이 객체보다 오래 산다.
     * @param[in] frameUniformLayout 프레임 공통 uniform의 descriptor set layout. 이 객체보다 오래 산다.
     */
    TrianglePass(const rhi::Device& device, rhi::Format colorFormat, rhi::Format depthFormat,
                 std::span<const std::uint32_t> vertexShader, std::span<const std::uint32_t> fragmentShader,
                 const rhi::DescriptorSetLayout& textureLayout, const rhi::DescriptorSetLayout& frameUniformLayout);

    /**
     * @brief 파이프라인과 정점 버퍼를 해제한다.
     *
     * GPU가 아직 쓰고 있을 수 있으므로 device.waitIdle() 뒤에 부른다 (frame.md §9).
     */
    ~TrianglePass();

    /**
     * @brief 파이프라인과 정점 버퍼를 해제한다. 여러 번 불러도 안전하다.
     *
     * 파이프라인 layout이 descriptor set layout을 참조하므로, set layout을
     * 파괴하기 전에 호출해야 한다.
     */
    void destroy() noexcept;

    TrianglePass(const TrianglePass&) = delete;
    TrianglePass& operator=(const TrianglePass&) = delete;
    TrianglePass(TrianglePass&&) = delete;
    TrianglePass& operator=(TrianglePass&&) = delete;

    /**
     * @brief 오브젝트를 기록한다.
     *
     * 오브젝트마다 base color descriptor set을 묶는다. 텍스처 핸들이 무효이거나
     * 레지스트리에 없으면 fallbackSet을 묶고 `useTexture = 0`으로 넘겨 프래그먼트가
     * 샘플링을 건너뛰게 한다. 프레임 공통 uniform set은 파이프라인을 묶을 때 함께
     * 묶는다.
     *
     * @param[in,out] encoder        기록 중인 command buffer의 창구.
     * @param[in]     target         부착물 · 크기 · clear 값.
     * @param[in]     objects        draw 순서대로 정렬된 오브젝트 목록.
     * @param[in]     frameUniformSet 이번 프레임의 뷰·투영 uniform set.
     * @param[in]     meshes         GPU Mesh 핸들 레지스트리.
     * @param[in]     textures       GPU Texture 핸들 레지스트리.
     * @param[in]     fallbackTexture 텍스처 없는 오브젝트의 set을 채울 1x1 텍스처.
     */
    void record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                std::span<const WorldObject* const> objects, const rhi::DescriptorSet& frameUniformSet,
                const MeshRegistry& meshes, const TextureRegistry& textures, TextureHandle fallbackTexture) const;

private:
    /// @brief 정점 stride와 속성 배치, descriptor layout으로 파이프라인을 만든다.
    [[nodiscard]]
    rhi::GraphicsPipeline createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                         rhi::Format colorFormat, rhi::Format depthFormat, std::uint32_t vertexStride,
                                         std::span<const rhi::VertexAttribute> attributes,
                                         const rhi::DescriptorSetLayout& textureLayout,
                                         const rhi::DescriptorSetLayout& frameUniformLayout) const;

    /// @brief 단위 삼각형 정점 세 개를 담은 정점 버퍼를 만든다.
    void createUnitTriangle();

    /// @brief 파이프라인과 버퍼를 만들 디바이스. 이 객체보다 오래 산다.
    const rhi::Device& device_;

    /// @brief 단위 삼각형을 그리는 파이프라인이다. 생성자에서 만든다.
    rhi::GraphicsPipeline pipeline_{};

    /// @brief 업로드 메시를 그리는 파이프라인이다. 정점 stride가 다르다.
    rhi::GraphicsPipeline indexedPipeline_{};

    /// @brief 모든 오브젝트가 공유하는 단위 삼각형 정점 버퍼이다.
    rhi::BufferAllocation vertexBuffer_{};
};

} // namespace nxt::renderer
