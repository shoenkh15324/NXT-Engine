#include <cstdint>
#include <map>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/graph/transient_pool.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

[[nodiscard]]
const char* usageName(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::ColorAttachment:
            return "ColorAttachment";
        case ResourceUsage::DepthRead:
            return "DepthRead";
        case ResourceUsage::DepthWrite:
            return "DepthWrite";
        case ResourceUsage::Sampled:
            return "Sampled";
        case ResourceUsage::TransferSrc:
            return "TransferSrc";
        case ResourceUsage::TransferDst:
            return "TransferDst";
        case ResourceUsage::StorageRead:
            return "StorageRead";
        case ResourceUsage::StorageWrite:
            return "StorageWrite";
    }
    return "Unknown";
}

} // namespace

bool isReadUsage(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::Sampled:
        case ResourceUsage::DepthRead:
        case ResourceUsage::StorageRead:
        case ResourceUsage::TransferSrc:
            return true;
        case ResourceUsage::ColorAttachment:
        case ResourceUsage::DepthWrite:
        case ResourceUsage::StorageWrite:
        case ResourceUsage::TransferDst:
            return false;
    }
    return false;
}

std::optional<ResourceRef> RenderGraph::importResource(std::string name, rhi::ImageView view, rhi::Format format,
                                                       ResourceUsage initialUsage) {
    if (name.empty() || (format == rhi::Format::Undefined) || hasResourceName(name)) {
        return std::nullopt;
    }

    ResourceRecord record{};
    record.desc.name = name;
    record.desc.format = format;
    record.imported = true;
    record.view = view;
    record.initialUsage = initialUsage;
    resources_.push_back(std::move(record));
    return ResourceRef{.index = resources_.size() - 1};
}

std::optional<ResourceRef> RenderGraph::createResource(ResourceDesc desc) {
    if (desc.name.empty() || (desc.format == rhi::Format::Undefined) || (desc.extent.width == 0) ||
        (desc.extent.height == 0) || (desc.mipLevels == 0) || hasResourceName(desc.name)) {
        return std::nullopt;
    }

    ResourceRecord record{};
    record.desc = std::move(desc);
    record.imported = false;
    resources_.push_back(std::move(record));
    return ResourceRef{.index = resources_.size() - 1};
}

std::size_t RenderGraph::addPass(PassDesc desc) {
    passes_.push_back(std::move(desc));
    return passes_.size() - 1;
}

CompileResult RenderGraph::compile() const {
    CompileResult result{};

    std::vector<std::optional<std::size_t>> producer(resources_.size());
    if (const std::optional<CompileResult> failure = validateAccesses(producer)) {
        return *failure;
    }
    if (const std::optional<CompileResult> failure = validateProducers(producer)) {
        return *failure;
    }

    std::vector<std::size_t> order;
    if (const std::optional<CompileResult> failure = sortPasses(producer, order)) {
        return *failure;
    }

    result.lifetimes = buildLifetimes(order);
    result.passPlans = buildBarrierPlans(order);
    result.passOrder = std::move(order);
    return result;
}

std::optional<CompileResult> RenderGraph::validateAccesses(
    std::vector<std::optional<std::size_t>>& producer) const {
    const std::size_t resourceCount = resources_.size();
    producer.assign(resourceCount, std::nullopt);
    std::vector<std::uint32_t> writeCount(resourceCount, 0);

    const auto fail = [](GraphError error, std::string detail) {
        CompileResult failure{};
        failure.error = error;
        failure.detail = std::move(detail);
        return failure;
    };

    // 참조·usage·중복 쓰기를 선언 순서대로 검사한다.
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        const PassDesc& pass = passes_[passIndex];

        for (const ResourceAccess& access : pass.reads) {
            if (!access.resource.valid() || (access.resource.index >= resourceCount)) {
                return fail(GraphError::UnknownResource, "pass '" + pass.name + "' refers to unknown resource #" +
                                                             std::to_string(access.resource.index));
            }
            if (!isReadUsage(access.usage)) {
                return fail(GraphError::InvalidUsage, "pass '" + pass.name + "' reads resource '" +
                                                          resources_[access.resource.index].desc.name +
                                                          "' with write usage " + usageName(access.usage));
            }
        }

        for (const ResourceAccess& access : pass.writes) {
            if (!access.resource.valid() || (access.resource.index >= resourceCount)) {
                return fail(GraphError::UnknownResource, "pass '" + pass.name + "' refers to unknown resource #" +
                                                             std::to_string(access.resource.index));
            }
            if (isReadUsage(access.usage)) {
                return fail(GraphError::InvalidUsage, "pass '" + pass.name + "' writes resource '" +
                                                          resources_[access.resource.index].desc.name +
                                                          "' with read usage " + usageName(access.usage));
            }
            const std::size_t resourceIndex = access.resource.index;
            if (writeCount[resourceIndex] > 0) {
                const std::string firstWriter =
                    producer[resourceIndex].has_value() ? passes_[*producer[resourceIndex]].name : std::string{};
                return fail(GraphError::DuplicateWrite, "resource '" + resources_[resourceIndex].desc.name +
                                                            "' is written by both '" + firstWriter + "' and '" +
                                                            pass.name + "'");
            }
            writeCount[resourceIndex] += 1;
            producer[resourceIndex] = passIndex;
        }
    }

    return std::nullopt;
}

std::optional<CompileResult> RenderGraph::validateProducers(
    const std::vector<std::optional<std::size_t>>& producer) const {
    // 가져오지 않은 자원을 읽기만 하고 쓴 패스가 없으면 거부한다.
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        const PassDesc& pass = passes_[passIndex];
        for (const ResourceAccess& access : pass.reads) {
            const std::size_t resourceIndex = access.resource.index;
            if (!resources_[resourceIndex].imported && !producer[resourceIndex].has_value()) {
                CompileResult failure{};
                failure.error = GraphError::MissingProducer;
                failure.detail = "pass '" + pass.name + "' reads resource '" + resources_[resourceIndex].desc.name +
                                 "' but no pass writes it and it was not imported";
                return failure;
            }
        }
    }
    return std::nullopt;
}

std::optional<CompileResult> RenderGraph::sortPasses(const std::vector<std::optional<std::size_t>>& producer,
                                                     std::vector<std::size_t>& order) const {
    // 생산자 → 소비자 간선을 만들고, 자기 자신에 대한 간선은 빼고 센다.
    std::set<std::pair<std::size_t, std::size_t>> edges;
    std::vector<std::vector<std::size_t>> outgoing(passes_.size());
    std::vector<std::size_t> indegree(passes_.size(), 0);
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        for (const ResourceAccess& access : passes_[passIndex].reads) {
            const std::optional<std::size_t> producerIndex = producer[access.resource.index];
            if (!producerIndex.has_value() || (*producerIndex == passIndex)) {
                continue;
            }
            if (edges.emplace(*producerIndex, passIndex).second) {
                outgoing[*producerIndex].push_back(passIndex);
                indegree[passIndex] += 1;
            }
        }
    }

    // Kahn 위상 정렬. 준비된 패스 중 선언 순서가 가장 작은 것을 먼저 꺼낸다.
    std::set<std::size_t> ready;
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        if (indegree[passIndex] == 0) {
            ready.insert(passIndex);
        }
    }

    order.clear();
    order.reserve(passes_.size());
    while (!ready.empty()) {
        const std::size_t next = *ready.begin();
        ready.erase(ready.begin());
        order.push_back(next);
        for (const std::size_t consumer : outgoing[next]) {
            indegree[consumer] -= 1;
            if (indegree[consumer] == 0) {
                ready.insert(consumer);
            }
        }
    }

    if (order.size() != passes_.size()) {
        CompileResult failure{};
        failure.error = GraphError::Cycle;
        failure.detail = "dependency cycle involving:";
        for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
            if (indegree[passIndex] > 0) {
                failure.detail += " '" + passes_[passIndex].name + "'";
            }
        }
        return failure;
    }

    return std::nullopt;
}

std::vector<ResourceLifetime> RenderGraph::buildLifetimes(const std::vector<std::size_t>& order) const {
    const std::size_t resourceCount = resources_.size();
    std::vector<std::optional<std::size_t>> firstPassByResource(resourceCount);
    std::vector<std::optional<std::size_t>> lastPassByResource(resourceCount);

    for (const std::size_t passIndex : order) {
        const PassDesc& pass = passes_[passIndex];
        const auto touch = [&firstPassByResource, &lastPassByResource, passIndex](const ResourceAccess& access) {
            const std::size_t resourceIndex = access.resource.index;
            if (!firstPassByResource[resourceIndex].has_value()) {
                firstPassByResource[resourceIndex] = passIndex;
            }
            lastPassByResource[resourceIndex] = passIndex;
        };
        for (const ResourceAccess& access : pass.reads) {
            touch(access);
        }
        for (const ResourceAccess& access : pass.writes) {
            touch(access);
        }
    }

    std::vector<ResourceLifetime> lifetimes;
    for (std::size_t resourceIndex = 0; resourceIndex < resourceCount; ++resourceIndex) {
        if (firstPassByResource[resourceIndex].has_value()) {
            lifetimes.push_back(ResourceLifetime{
                .resource = ResourceRef{.index = resourceIndex},
                .firstPass = *firstPassByResource[resourceIndex],
                .lastPass = *lastPassByResource[resourceIndex],
                .transient = !resources_[resourceIndex].imported,
            });
        }
    }
    return lifetimes;
}

std::vector<PassBarrierPlan> RenderGraph::buildBarrierPlans(const std::vector<std::size_t>& order) const {
    struct LastAccess {
        ResourceUsage usage{ResourceUsage::Sampled};
        bool wasWrite{false};
    };

    const std::size_t resourceCount = resources_.size();
    std::vector<std::optional<LastAccess>> lastByResource(resourceCount);
    for (std::size_t resourceIndex = 0; resourceIndex < resourceCount; ++resourceIndex) {
        const ResourceRecord& record = resources_[resourceIndex];
        if (record.imported) {
            lastByResource[resourceIndex] = LastAccess{
                .usage = record.initialUsage,
                .wasWrite = !isReadUsage(record.initialUsage),
            };
        }
    }

    std::vector<PassBarrierPlan> plans;
    plans.reserve(order.size());
    for (const std::size_t passIndex : order) {
        const PassDesc& pass = passes_[passIndex];
        PassBarrierPlan plan{};
        plan.passIndex = passIndex;

        // 이번 패스가 닿는 자원의 목적 usage를 모은다. 쓰기가 읽기를 덮는다.
        std::map<std::size_t, LastAccess> touched;
        for (const ResourceAccess& access : pass.reads) {
            touched.emplace(access.resource.index, LastAccess{.usage = access.usage, .wasWrite = false});
        }
        for (const ResourceAccess& access : pass.writes) {
            touched[access.resource.index] = LastAccess{.usage = access.usage, .wasWrite = true};
        }

        for (const auto& [resourceIndex, destination] : touched) {
            const std::optional<LastAccess> previous = lastByResource[resourceIndex];
            const bool needsBarrier =
                !previous.has_value() || (previous->usage != destination.usage) || previous->wasWrite;
            if (needsBarrier) {
                BarrierStep step{};
                step.resource = ResourceRef{.index = resourceIndex};
                if (previous.has_value()) {
                    step.from = previous->usage;
                }
                step.to = destination.usage;
                plan.barriers.push_back(step);
            }
        }
        for (const auto& [resourceIndex, destination] : touched) {
            lastByResource[resourceIndex] = destination;
        }

        plans.push_back(std::move(plan));
    }
    return plans;
}

std::size_t RenderGraph::passCount() const noexcept {
    return passes_.size();
}

std::size_t RenderGraph::resourceCount() const noexcept {
    return resources_.size();
}

void RenderGraph::execute(rhi::CommandEncoder& encoder, const FrameContext& context, const CompileResult& compiled,
                          TransientPool& pool, const std::function<rhi::Image(ResourceRef)>& resolveImage) const {
    NXT_ASSERT_MSG(compiled.ok(), "그래프 실행에는 성공한 컴파일 결과가 필요하다.");
    if (!compiled.ok()) {
        return;
    }

    // transient 자원은 실행 시작에 한 번에 꺼낸다. 수명 안에서는 돌려주지 않는다.
    std::map<std::size_t, TransientAllocation*> acquired;
    for (const ResourceLifetime& lifetime : compiled.lifetimes) {
        if (!lifetime.transient) {
            continue;
        }
        const ResourceRecord& record = resources_[lifetime.resource.index];

        std::vector<ResourceUsage> usages;
        for (const PassDesc& pass : passes_) {
            for (const ResourceAccess& access : pass.reads) {
                if (access.resource.index == lifetime.resource.index) {
                    usages.push_back(access.usage);
                }
            }
            for (const ResourceAccess& access : pass.writes) {
                if (access.resource.index == lifetime.resource.index) {
                    usages.push_back(access.usage);
                }
            }
        }

        const TransientPoolKey key{
            .format = record.desc.format,
            .extent = record.desc.extent,
            .mipLevels = record.desc.mipLevels,
            .usage = imageUsageFlagsFor(usages),
        };
        acquired[lifetime.resource.index] = &pool.acquire(key);
    }

    for (const PassBarrierPlan& plan : compiled.passPlans) {
        for (const BarrierStep& step : plan.barriers) {
            // 첨부 사용으로 들어가는 전이는 렌더 패스 시작이 맡는다.
            if ((step.to == ResourceUsage::ColorAttachment) || (step.to == ResourceUsage::DepthWrite)) {
                continue;
            }

            const ResourceRecord& record = resources_[step.resource.index];
            rhi::Image image{};
            if (!record.imported) {
                const auto acquiredIt = acquired.find(step.resource.index);
                if (acquiredIt != acquired.end()) {
                    image = acquiredIt->second->allocation.image;
                }
            } else {
                image = resolveImage(step.resource);
            }
            NXT_ASSERT_MSG(image.valid(), "배리어를 걸 이미지를 찾지 못했다.");
            if (image.valid()) {
                recordImageBarrier(encoder, image, step, record.desc.mipLevels);
            }
        }

        const PassDesc& pass = passes_[plan.passIndex];
        if (!pass.callback.has_value()) {
            NXT_LOG_ERROR(Renderer, Graph, "graph pass '{}' has no execution callback", pass.name);
            NXT_ASSERT_MSG(false, "그래프 패스에 실행 콜백이 없다.");
            continue;
        }
        (*pass.callback)(encoder, context);
    }

    pool.releaseAll();
}

bool RenderGraph::hasResourceName(const std::string& name) const noexcept {
    for (const ResourceRecord& record : resources_) {
        if (record.desc.name == name) {
            return true;
        }
    }
    return false;
}

} // namespace nxt::renderer
