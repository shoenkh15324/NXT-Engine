#include <algorithm>
#include <doctest/doctest.h>
#include <nxt/renderer/graph/render_graph.hpp>
#include <ostream>
#include <string_view>

namespace {

using nxt::renderer::BarrierStep;
using nxt::renderer::CompileResult;
using nxt::renderer::GraphError;
using nxt::renderer::PassDesc;
using nxt::renderer::PassDomain;
using nxt::renderer::RenderGraph;
using nxt::renderer::ResourceAccess;
using nxt::renderer::ResourceDesc;
using nxt::renderer::ResourceRef;
using nxt::renderer::ResourceUsage;

namespace rhi = ::nxt::graphics::rhi;

[[nodiscard]]
ResourceRef importColor(RenderGraph& graph, const char* name) {
    const auto resource = graph.importResource(name, rhi::ImageView{}, rhi::Format::R32G32B32Sfloat);
    REQUIRE(resource.has_value());
    return *resource;
}

[[nodiscard]]
ResourceRef createTransient(RenderGraph& graph, const char* name) {
    const auto resource = graph.createResource(ResourceDesc{
        .name = name,
        .format = rhi::Format::R32G32B32Sfloat,
        .extent = {.width = 64, .height = 64},
        .mipLevels = 1,
    });
    REQUIRE(resource.has_value());
    return *resource;
}

[[nodiscard]]
std::size_t addPass(RenderGraph& graph, const char* name, std::vector<ResourceAccess> reads,
                    std::vector<ResourceAccess> writes) {
    return graph.addPass(PassDesc{.name = name, .reads = std::move(reads), .writes = std::move(writes)});
}

} // namespace

TEST_CASE("소비자를 먼저 선언해도 생산자를 먼저 컴파일한다") {
    RenderGraph graph;
    const ResourceRef buffer = createTransient(graph, "buffer");

    const std::size_t consumer = addPass(graph, "consumer", {{buffer, ResourceUsage::Sampled}}, {});
    const std::size_t producer = addPass(graph, "producer", {}, {{buffer, ResourceUsage::StorageWrite}});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 2);
    CHECK(result.passOrder[0] == producer);
    CHECK(result.passOrder[1] == consumer);
}

TEST_CASE("독립 패스는 선언 순서를 유지하고 컴파일은 결정적이다") {
    RenderGraph graph;
    const ResourceRef color = importColor(graph, "color");

    (void)addPass(graph, "first", {}, {{color, ResourceUsage::ColorAttachment}});
    const ResourceRef buffer = createTransient(graph, "buffer");
    (void)addPass(graph, "second", {}, {{buffer, ResourceUsage::StorageWrite}});
    (void)addPass(graph, "third", {{buffer, ResourceUsage::Sampled}}, {});

    const CompileResult first = graph.compile();
    REQUIRE(first.ok());
    // first와 second는 의존성이 없어 선언 순서대로, third는 second 뒤에 온다.
    REQUIRE(first.passOrder.size() == 3);
    CHECK(first.passOrder[0] == 0);
    CHECK(first.passOrder[1] == 1);
    CHECK(first.passOrder[2] == 2);

    const CompileResult second = graph.compile();
    REQUIRE(second.ok());
    CHECK(second.passOrder == first.passOrder);
}

TEST_CASE("다이아몬드 의존성은 간선을 지키며 선언 순서로 동률을 깬다") {
    RenderGraph graph;
    const ResourceRef r1 = createTransient(graph, "r1");
    const ResourceRef r2 = createTransient(graph, "r2");
    const ResourceRef r3 = createTransient(graph, "r3");

    // 선언 순서: D(0), C(1), B(2), A(3). A→B→D, A→C→D 의존성이다.
    (void)addPass(graph, "D", {{r2, ResourceUsage::Sampled}, {r3, ResourceUsage::Sampled}}, {});
    (void)addPass(graph, "C", {{r1, ResourceUsage::Sampled}}, {{r3, ResourceUsage::StorageWrite}});
    (void)addPass(graph, "B", {{r1, ResourceUsage::Sampled}}, {{r2, ResourceUsage::StorageWrite}});
    (void)addPass(graph, "A", {}, {{r1, ResourceUsage::StorageWrite}});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 4);
    CHECK(result.passOrder[0] == 3); // A
    CHECK(result.passOrder[1] == 1); // C (B보다 선언이 앞)
    CHECK(result.passOrder[2] == 2); // B
    CHECK(result.passOrder[3] == 0); // D
}

TEST_CASE("순환 의존성은 거부된다") {
    RenderGraph graph;
    const ResourceRef r1 = createTransient(graph, "r1");
    const ResourceRef r2 = createTransient(graph, "r2");

    (void)addPass(graph, "A", {{r2, ResourceUsage::Sampled}}, {{r1, ResourceUsage::StorageWrite}});
    (void)addPass(graph, "B", {{r1, ResourceUsage::Sampled}}, {{r2, ResourceUsage::StorageWrite}});

    const CompileResult result = graph.compile();
    CHECK(result.error == GraphError::Cycle);
    CHECK_FALSE(result.detail.empty());
}

TEST_CASE("생산자 없는 읽기는 거부되고 가져온 자원은 읽을 수 있다") {
    RenderGraph graph;
    const ResourceRef transient = createTransient(graph, "transient");
    const ResourceRef imported = importColor(graph, "imported");

    (void)addPass(graph, "reader", {{transient, ResourceUsage::Sampled}}, {});

    const CompileResult missing = graph.compile();
    CHECK(missing.error == GraphError::MissingProducer);

    RenderGraph importedGraph;
    const ResourceRef importedOnly = importColor(importedGraph, "imported");
    (void)addPass(importedGraph, "reader", {{importedOnly, ResourceUsage::Sampled}}, {});
    CHECK(importedGraph.compile().ok());
}

TEST_CASE("중복 쓰기는 거부되고 색 부착물 순차 쓰기는 허용된다") {
    RenderGraph graph;
    const ResourceRef color = importColor(graph, "color");

    const std::size_t first = addPass(graph, "first", {}, {{color, ResourceUsage::ColorAttachment}});
    const std::size_t second = addPass(graph, "second", {}, {{color, ResourceUsage::ColorAttachment}});

    // 색 부착물끼리는 선언 순서대로 이어지는 것으로 허용한다 (4-A5).
    const CompileResult sequential = graph.compile();
    REQUIRE(sequential.ok());
    REQUIRE(sequential.passOrder.size() == 2);
    CHECK(sequential.passOrder[0] == first);
    CHECK(sequential.passOrder[1] == second);

    RenderGraph selfGraph;
    const ResourceRef own = createTransient(selfGraph, "own");
    (void)addPass(selfGraph, "self", {}, {{own, ResourceUsage::StorageWrite}, {own, ResourceUsage::StorageWrite}});
    CHECK(selfGraph.compile().error == GraphError::DuplicateWrite);
}

TEST_CASE("알 수 없는 자원과 잘못된 usage는 거부된다") {
    RenderGraph graph;
    (void)addPass(graph, "unknown", {{ResourceRef{.index = 999}, ResourceUsage::Sampled}}, {});
    CHECK(graph.compile().error == GraphError::UnknownResource);

    RenderGraph usageGraph;
    const ResourceRef buffer = createTransient(usageGraph, "buffer");
    (void)addPass(usageGraph, "badRead", {{buffer, ResourceUsage::ColorAttachment}}, {});
    CHECK(usageGraph.compile().error == GraphError::InvalidUsage);
}

TEST_CASE("자원 등록은 잘못된 서술을 거부한다") {
    RenderGraph graph;
    CHECK_FALSE(graph.createResource(ResourceDesc{}).has_value());

    const auto created = graph.createResource(ResourceDesc{
        .name = "buffer",
        .format = rhi::Format::R32G32B32Sfloat,
        .extent = {.width = 64, .height = 64},
    });
    REQUIRE(created.has_value());

    // 같은 이름은 두 번 등록할 수 없다.
    CHECK_FALSE(graph
                    .createResource(ResourceDesc{
                        .name = "buffer",
                        .format = rhi::Format::R32G32B32Sfloat,
                        .extent = {.width = 32, .height = 32},
                    })
                    .has_value());
    CHECK_FALSE(graph.importResource("buffer", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat).has_value());

    // 높이가 0이면 거부한다 (너비 검사와 별개인지 확인).
    CHECK_FALSE(graph
                    .createResource(ResourceDesc{
                        .name = "flat",
                        .format = rhi::Format::R32G32B32Sfloat,
                        .extent = {.width = 64, .height = 0},
                    })
                    .has_value());
}

TEST_CASE("자기 자원을 읽고 쓰는 패스는 순환으로 보지 않는다") {
    RenderGraph graph;
    const ResourceRef buffer = createTransient(graph, "buffer");

    (void)addPass(graph, "self", {{buffer, ResourceUsage::StorageRead}}, {{buffer, ResourceUsage::StorageWrite}});

    CHECK(graph.compile().ok());
}

TEST_CASE("쓰기에서 읽기로 넘어갈 때 배리어를 만들고 수명을 센다") {
    RenderGraph graph;
    const ResourceRef buffer = createTransient(graph, "buffer");

    const std::size_t producer = addPass(graph, "producer", {}, {{buffer, ResourceUsage::StorageWrite}});
    const std::size_t consumer = addPass(graph, "consumer", {{buffer, ResourceUsage::Sampled}}, {});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passPlans.size() == 2);
    REQUIRE(result.passPlans[0].barriers.size() == 1);
    CHECK_FALSE(result.passPlans[0].barriers[0].from.has_value());
    CHECK(result.passPlans[0].barriers[0].to == ResourceUsage::StorageWrite);
    REQUIRE(result.passPlans[1].barriers.size() == 1);
    CHECK(result.passPlans[1].barriers[0].from == std::optional<ResourceUsage>{ResourceUsage::StorageWrite});
    CHECK(result.passPlans[1].barriers[0].to == ResourceUsage::Sampled);

    REQUIRE(result.lifetimes.size() == 1);
    CHECK(result.lifetimes[0].resource.index == buffer.index);
    CHECK(result.lifetimes[0].firstPass == producer);
    CHECK(result.lifetimes[0].lastPass == consumer);
    CHECK(result.lifetimes[0].transient);
}

TEST_CASE("같은 usage로 연속해서 읽으면 배리어가 없다") {
    RenderGraph graph;
    const ResourceRef color =
        graph.importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat, ResourceUsage::Sampled).value();

    (void)addPass(graph, "first", {{color, ResourceUsage::Sampled}}, {});
    (void)addPass(graph, "second", {{color, ResourceUsage::Sampled}}, {});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passPlans.size() == 2);
    CHECK(result.passPlans[0].barriers.empty());
    CHECK(result.passPlans[1].barriers.empty());
}

TEST_CASE("환경 패스처럼 색을 이어 쓰고 그리드는 깊이를 읽는다") {
    RenderGraph graph;
    const ResourceRef color = importColor(graph, "color");
    const ResourceRef depth =
        graph.importResource("depth", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat, ResourceUsage::DepthWrite)
            .value();

    const std::size_t sky = addPass(graph, "sky", {}, {{color, ResourceUsage::ColorAttachment}});
    const std::size_t scene =
        addPass(graph, "scene", {}, {{color, ResourceUsage::ColorAttachment}, {depth, ResourceUsage::DepthWrite}});
    const std::size_t grid =
        addPass(graph, "grid", {{depth, ResourceUsage::DepthRead}}, {{color, ResourceUsage::ColorAttachment}});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 3);
    CHECK(result.passOrder[0] == sky);
    CHECK(result.passOrder[1] == scene);
    CHECK(result.passOrder[2] == grid);

    REQUIRE(result.passPlans.size() == 3);
    CHECK(result.passPlans[2].passIndex == grid);
    bool foundDepthBarrier = false;
    for (const BarrierStep& step : result.passPlans[2].barriers) {
        if ((step.resource.index == depth.index) &&
            (step.from == std::optional<ResourceUsage>{ResourceUsage::DepthWrite}) &&
            (step.to == ResourceUsage::DepthRead)) {
            foundDepthBarrier = true;
        }
    }
    CHECK(foundDepthBarrier);
}

TEST_CASE("첨부가 아닌 자원의 중복 쓰기와 혼합 쓰기는 거부된다") {
    RenderGraph graph;
    const ResourceRef buffer = createTransient(graph, "buffer");
    (void)addPass(graph, "first", {}, {{buffer, ResourceUsage::StorageWrite}});
    (void)addPass(graph, "second", {}, {{buffer, ResourceUsage::StorageWrite}});
    CHECK(graph.compile().error == GraphError::DuplicateWrite);

    RenderGraph mixedGraph;
    const ResourceRef color = importColor(mixedGraph, "color");
    (void)addPass(mixedGraph, "first", {}, {{color, ResourceUsage::ColorAttachment}});
    (void)addPass(mixedGraph, "second", {}, {{color, ResourceUsage::StorageWrite}});
    CHECK(mixedGraph.compile().error == GraphError::DuplicateWrite);
}

TEST_CASE("다중 패스는 offscreen을 거쳐 swapchain을 present 상태로 돌려준다") {
    RenderGraph graph;
    const ResourceRef swapchain = graph
                                      .importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat,
                                                      ResourceUsage::Present, ResourceUsage::Present)
                                      .value();
    const ResourceRef depth =
        graph.importResource("depth", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat, ResourceUsage::DepthWrite)
            .value();
    const ResourceRef offscreen = createTransient(graph, "sceneColor");

    // 카피 패스를 먼저 선언해도 의존성 때문에 씬 패스 뒤에 와야 한다 (4-A4).
    const std::size_t copy =
        addPass(graph, "copy", {{offscreen, ResourceUsage::TransferSrc}}, {{swapchain, ResourceUsage::TransferDst}});
    const std::size_t scene =
        addPass(graph, "scene", {}, {{offscreen, ResourceUsage::ColorAttachment}, {depth, ResourceUsage::DepthWrite}});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 2);
    CHECK(result.passOrder[0] == scene);
    CHECK(result.passOrder[1] == copy);
    CHECK(graph.passName(scene) == "scene");
    CHECK(graph.passName(copy) == "copy");
    CHECK(graph.passName(9999).empty());

    REQUIRE(result.passPlans.size() == 2);
    CHECK(result.passPlans[0].passIndex == scene);
    CHECK(result.passPlans[1].passIndex == copy);

    const auto findBarrier = [](const nxt::renderer::PassBarrierPlan& plan, ResourceRef resource) {
        for (const BarrierStep& step : plan.barriers) {
            if (step.resource.index == resource.index) {
                return &step;
            }
        }
        return static_cast<const BarrierStep*>(nullptr);
    };

    // 씬 패스 앞에서는 첨부 전이를 렌더 패스 시작이 맡으므로 계획만 남는다.
    const BarrierStep* offscreenWrite = findBarrier(result.passPlans[0], offscreen);
    REQUIRE(offscreenWrite != nullptr);
    CHECK(offscreenWrite->to == ResourceUsage::ColorAttachment);

    // 카피 패스 앞에서는 offscreen이 transfer 읽기로, swapchain이 transfer 쓰기로 넘어간다.
    const BarrierStep* offscreenRead = findBarrier(result.passPlans[1], offscreen);
    REQUIRE(offscreenRead != nullptr);
    CHECK(offscreenRead->from == std::optional<ResourceUsage>{ResourceUsage::ColorAttachment});
    CHECK(offscreenRead->to == ResourceUsage::TransferSrc);
    const BarrierStep* swapchainWrite = findBarrier(result.passPlans[1], swapchain);
    REQUIRE(swapchainWrite != nullptr);
    CHECK(swapchainWrite->from == std::optional<ResourceUsage>{ResourceUsage::Present});
    CHECK(swapchainWrite->to == ResourceUsage::TransferDst);

    // 모든 패스 뒤 swapchain 색은 present 대기 상태로 돌아간다.
    REQUIRE(result.finalBarriers.size() == 1);
    CHECK(result.finalBarriers[0].resource.index == swapchain.index);
    CHECK(result.finalBarriers[0].from == std::optional<ResourceUsage>{ResourceUsage::TransferDst});
    CHECK(result.finalBarriers[0].to == ResourceUsage::Present);

    // transient 색은 씬 패스에서 카피 패스까지만 산다.
    const auto lifetimeIt = std::find_if(result.lifetimes.begin(), result.lifetimes.end(),
                                         [offscreen](const nxt::renderer::ResourceLifetime& lifetime) {
                                             return lifetime.resource.index == offscreen.index;
                                         });
    REQUIRE(lifetimeIt != result.lifetimes.end());
    CHECK(lifetimeIt->transient);
    CHECK(lifetimeIt->firstPass == scene);
    CHECK(lifetimeIt->lastPass == copy);
}

TEST_CASE("Present는 패스 접근으로 거부된다") {
    RenderGraph readGraph;
    const ResourceRef readColor = readGraph
                                      .importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat,
                                                      ResourceUsage::Present, ResourceUsage::Present)
                                      .value();
    (void)addPass(readGraph, "badRead", {{readColor, ResourceUsage::Present}}, {});
    CHECK(readGraph.compile().error == GraphError::InvalidUsage);

    RenderGraph writeGraph;
    const ResourceRef writeColor = writeGraph
                                       .importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat,
                                                       ResourceUsage::Present, ResourceUsage::Present)
                                       .value();
    (void)addPass(writeGraph, "badWrite", {}, {{writeColor, ResourceUsage::Present}});
    CHECK(writeGraph.compile().error == GraphError::InvalidUsage);
}

TEST_CASE("마지막 사용이 종료 상태와 같으면 마무리 배리어가 없다") {
    RenderGraph graph;
    const ResourceRef color = graph
                                  .importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32Sfloat,
                                                  ResourceUsage::ColorAttachment, ResourceUsage::ColorAttachment)
                                  .value();

    (void)addPass(graph, "scene", {}, {{color, ResourceUsage::ColorAttachment}});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    CHECK(result.finalBarriers.empty());
}

TEST_CASE("그림자 맵은 shadow→scene 순서와 DepthWrite→Sampled 배리어를 만든다") {
    RenderGraph graph;
    const ResourceRef shadowMap = graph
                                      .importResource("shadowMap", rhi::ImageView{}, rhi::Format::D32SFloatS8Uint,
                                                      ResourceUsage::Sampled, ResourceUsage::Sampled)
                                      .value();
    const ResourceRef color = importColor(graph, "color");
    const ResourceRef depth =
        graph.importResource("depth", rhi::ImageView{}, rhi::Format::D32SFloatS8Uint, ResourceUsage::DepthWrite)
            .value();

    // scene을 먼저 선언해도 shadow가 생산자이므로 앞에 온다.
    const std::size_t scene = addPass(graph, "scene", {{shadowMap, ResourceUsage::Sampled}},
                                      {{color, ResourceUsage::ColorAttachment}, {depth, ResourceUsage::DepthWrite}});
    const std::size_t shadow = addPass(graph, "shadow", {}, {{shadowMap, ResourceUsage::DepthWrite}});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 2);
    CHECK(result.passOrder[0] == shadow);
    CHECK(result.passOrder[1] == scene);

    REQUIRE(result.passPlans.size() == 2);
    CHECK(result.passPlans[0].passIndex == shadow);
    CHECK(result.passPlans[1].passIndex == scene);

    const auto findBarrier = [](const nxt::renderer::PassBarrierPlan& plan, ResourceRef resource) {
        for (const BarrierStep& step : plan.barriers) {
            if (step.resource.index == resource.index) {
                return &step;
            }
        }
        return static_cast<const BarrierStep*>(nullptr);
    };

    // 그림자 패스 앞 전이는 렌더 패스 시작(DepthWrite 목적지)이 맡도록 계획만 된다.
    const BarrierStep* shadowWrite = findBarrier(result.passPlans[0], shadowMap);
    REQUIRE(shadowWrite != nullptr);
    CHECK(shadowWrite->from == std::optional<ResourceUsage>{ResourceUsage::Sampled});
    CHECK(shadowWrite->to == ResourceUsage::DepthWrite);

    // 씬 패스 앞에서 DepthWrite → Sampled 배리어가 계획된다.
    const BarrierStep* sceneRead = findBarrier(result.passPlans[1], shadowMap);
    REQUIRE(sceneRead != nullptr);
    CHECK(sceneRead->from == std::optional<ResourceUsage>{ResourceUsage::DepthWrite});
    CHECK(sceneRead->to == ResourceUsage::Sampled);

    // 마지막 사용이 종료 상태(Sampled)와 같아 마무리 배리어는 없다.
    CHECK(result.finalBarriers.empty());

    const auto lifetimeIt = std::find_if(result.lifetimes.begin(), result.lifetimes.end(),
                                         [shadowMap](const nxt::renderer::ResourceLifetime& lifetime) {
                                             return lifetime.resource.index == shadowMap.index;
                                         });
    REQUIRE(lifetimeIt != result.lifetimes.end());
    CHECK_FALSE(lifetimeIt->transient);
    CHECK(lifetimeIt->firstPass == shadow);
    CHECK(lifetimeIt->lastPass == scene);
}

TEST_CASE("Undefined로 가져온 자원은 첫 쓰기에서 전이를 받고 Sampled로 끝난다 (5-D3)") {
    RenderGraph graph;
    const ResourceRef ibl = graph
                                .importResource("iblIrradiance", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat,
                                                ResourceUsage::Undefined, ResourceUsage::Sampled, 1, 6)
                                .value();

    const std::size_t generation = addPass(graph, "iblIrradiance", {}, {{ibl, ResourceUsage::StorageWrite}});
    const std::size_t scene = addPass(graph, "scene", {{ibl, ResourceUsage::Sampled}}, {});

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 2);
    CHECK(result.passOrder[0] == generation);
    CHECK(result.passOrder[1] == scene);

    REQUIRE(result.passPlans.size() == 2);
    REQUIRE(result.passPlans[0].barriers.size() == 1);
    CHECK(result.passPlans[0].barriers[0].from == std::optional<ResourceUsage>{ResourceUsage::Undefined});
    CHECK(result.passPlans[0].barriers[0].to == ResourceUsage::StorageWrite);
    REQUIRE(result.passPlans[1].barriers.size() == 1);
    CHECK(result.passPlans[1].barriers[0].from == std::optional<ResourceUsage>{ResourceUsage::StorageWrite});
    CHECK(result.passPlans[1].barriers[0].to == ResourceUsage::Sampled);

    // 마지막 사용이 종료 상태(Sampled)와 같으므로 마무리 배리어는 없다.
    CHECK(result.finalBarriers.empty());
}

TEST_CASE("Undefined는 패스 접근으로 거부된다 (5-D3)") {
    RenderGraph readGraph;
    const ResourceRef readColor =
        readGraph.importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat, ResourceUsage::Undefined)
            .value();
    (void)addPass(readGraph, "badRead", {{readColor, ResourceUsage::Undefined}}, {});
    CHECK(readGraph.compile().error == GraphError::InvalidUsage);

    RenderGraph writeGraph;
    const ResourceRef writeColor =
        writeGraph.importResource("color", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat, ResourceUsage::Undefined)
            .value();
    (void)addPass(writeGraph, "badWrite", {}, {{writeColor, ResourceUsage::Undefined}});
    CHECK(writeGraph.compile().error == GraphError::InvalidUsage);
}

TEST_CASE("가져오기·생성은 밉·레이어 수 메타데이터를 검증한다 (5-D3)") {
    RenderGraph graph;
    CHECK_FALSE(graph
                    .importResource("zeroMips", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat,
                                    ResourceUsage::Sampled, std::nullopt, 0, 6)
                    .has_value());
    CHECK_FALSE(graph
                    .importResource("zeroLayers", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat,
                                    ResourceUsage::Sampled, std::nullopt, 1, 0)
                    .has_value());
    // 큐브맵 가져오기: 밉 5·레이어 6은 IBL pre-filtered 큐브맵과 같은 모양이다.
    CHECK(graph
              .importResource("cube", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat, ResourceUsage::Sampled,
                              std::nullopt, 5, 6)
              .has_value());
    CHECK_FALSE(graph
                    .createResource(ResourceDesc{
                        .name = "zeroLayerTransient",
                        .format = rhi::Format::R32G32B32A32Sfloat,
                        .extent = {.width = 64, .height = 64},
                        .arrayLayers = 0,
                    })
                    .has_value());
}

TEST_CASE("compute 갱신 패스는 Sampled→StorageWrite→Sampled 배리어를 계획한다 (6-A1)") {
    RenderGraph graph;
    const ResourceRef density = graph
                                    .importResource("volumeDensity", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat,
                                                    ResourceUsage::Sampled, ResourceUsage::Sampled)
                                    .value();

    const std::size_t update = graph.addPass(PassDesc{
        .name = "particleVolumeUpdate",
        .reads = {},
        .writes = {{density, ResourceUsage::StorageWrite}},
        .callback = std::nullopt,
        .domain = PassDomain::Compute,
    });
    const std::size_t consume = graph.addPass(PassDesc{
        .name = "volumeConsumer",
        .reads = {{density, ResourceUsage::Sampled}},
        .writes = {},
    });

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 2);
    CHECK(result.passOrder[0] == update);
    CHECK(result.passOrder[1] == consume);

    REQUIRE(result.passPlans.size() == 2);
    REQUIRE(result.passPlans[0].barriers.size() == 1);
    CHECK(result.passPlans[0].barriers[0].from == std::optional<ResourceUsage>{ResourceUsage::Sampled});
    CHECK(result.passPlans[0].barriers[0].to == ResourceUsage::StorageWrite);
    REQUIRE(result.passPlans[1].barriers.size() == 1);
    CHECK(result.passPlans[1].barriers[0].from == std::optional<ResourceUsage>{ResourceUsage::StorageWrite});
    CHECK(result.passPlans[1].barriers[0].to == ResourceUsage::Sampled);
    CHECK(result.finalBarriers.empty());
}

TEST_CASE("compute 결과 소비 그래픽스 패스는 compute 뒤에서 배리어를 받는다 (6-A2)") {
    RenderGraph graph;
    const ResourceRef density = graph
                                    .importResource("volumeDensity", rhi::ImageView{}, rhi::Format::R32G32B32A32Sfloat,
                                                    ResourceUsage::Sampled, ResourceUsage::Sampled)
                                    .value();
    const ResourceRef color = importColor(graph, "color");
    const ResourceRef depth =
        graph.importResource("depth", rhi::ImageView{}, rhi::Format::D32SFloatS8Uint, ResourceUsage::DepthWrite)
            .value();

    // 소비자를 생산자보다 먼저 선언해도 그래프가 compute를 먼저 실행해야 한다.
    const std::size_t scene = addPass(graph, "scene", {},
                                      {{color, ResourceUsage::ColorAttachment}, {depth, ResourceUsage::DepthWrite}});
    const std::size_t consume = addPass(
        graph, "particleVolumeRender", {{density, ResourceUsage::Sampled}, {depth, ResourceUsage::DepthRead}},
        {{color, ResourceUsage::ColorAttachment}});
    const std::size_t update = graph.addPass(PassDesc{
        .name = "particleVolumeUpdate",
        .reads = {},
        .writes = {{density, ResourceUsage::StorageWrite}},
        .callback = std::nullopt,
        .domain = PassDomain::Compute,
    });

    const CompileResult result = graph.compile();
    REQUIRE(result.ok());
    REQUIRE(result.passOrder.size() == 3);
    CHECK(result.passOrder[0] == scene);
    CHECK(result.passOrder[1] == update);
    CHECK(result.passOrder[2] == consume);

    const auto findBarrier = [](const nxt::renderer::PassBarrierPlan& plan, ResourceRef resource) {
        for (const BarrierStep& step : plan.barriers) {
            if (step.resource.index == resource.index) {
                return &step;
            }
        }
        return static_cast<const BarrierStep*>(nullptr);
    };

    const BarrierStep* densityWrite = findBarrier(result.passPlans[1], density);
    REQUIRE(densityWrite != nullptr);
    CHECK(densityWrite->from == std::optional<ResourceUsage>{ResourceUsage::Sampled});
    CHECK(densityWrite->to == ResourceUsage::StorageWrite);

    const BarrierStep* densityRead = findBarrier(result.passPlans[2], density);
    REQUIRE(densityRead != nullptr);
    CHECK(densityRead->from == std::optional<ResourceUsage>{ResourceUsage::StorageWrite});
    CHECK(densityRead->to == ResourceUsage::Sampled);

    const BarrierStep* depthRead = findBarrier(result.passPlans[2], depth);
    REQUIRE(depthRead != nullptr);
    CHECK(depthRead->from == std::optional<ResourceUsage>{ResourceUsage::DepthWrite});
    CHECK(depthRead->to == ResourceUsage::DepthRead);
    CHECK(result.finalBarriers.empty());
}
