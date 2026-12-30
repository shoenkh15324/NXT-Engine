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
        case ResourceUsage::Present:
            return "Present";
        case ResourceUsage::Undefined:
            return "Undefined";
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
        case ResourceUsage::Present:
            return true;
        case ResourceUsage::ColorAttachment:
        case ResourceUsage::DepthWrite:
        case ResourceUsage::StorageWrite:
        case ResourceUsage::TransferDst:
        case ResourceUsage::Undefined:
            // 초기화되지 않은 상태는 읽기가 아니다. 첫 접근이 항상 배리어를 받게 한다 (5-D3).
            return false;
    }
    return false;
}

std::optional<ResourceRef> RenderGraph::importResource(std::string name, rhi::ImageView view, rhi::Format format,
                                                       ResourceUsage initialUsage,
                                                       std::optional<ResourceUsage> finalUsage,
                                                       std::uint32_t mipLevels, std::uint32_t arrayLayers) {
    if (name.empty() || (format == rhi::Format::Undefined) || (mipLevels == 0) || (arrayLayers == 0) ||
        hasResourceName(name)) {
        return std::nullopt;
    }

    ResourceRecord record{};
    record.desc.name = std::move(name);
    record.desc.format = format;
    record.desc.mipLevels = mipLevels;
    record.desc.arrayLayers = arrayLayers;
    record.imported = true;
    record.view = view;
    record.initialUsage = initialUsage;
    record.finalUsage = finalUsage;
    resources_.push_back(std::move(record));
    return ResourceRef{.index = resources_.size() - 1};
}

std::optional<ResourceRef> RenderGraph::createResource(ResourceDesc desc) {
    if (desc.name.empty() || (desc.format == rhi::Format::Undefined) || (desc.extent.width == 0) ||
        (desc.extent.height == 0) || (desc.mipLevels == 0) || (desc.arrayLayers == 0) ||
        hasResourceName(desc.name)) {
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

    std::vector<std::vector<std::size_t>> writers(resources_.size());
    if (const std::optional<CompileResult> failure = validateAccesses(writers)) {
        return *failure;
    }
    if (const std::optional<CompileResult> failure = validateProducers(writers)) {
        return *failure;
    }

    std::vector<std::size_t> order;
    if (const std::optional<CompileResult> failure = sortPasses(writers, order)) {
        return *failure;
    }

    result.lifetimes = buildLifetimes(order);
    result.passPlans = buildBarrierPlans(order, result.finalBarriers);
    result.passOrder = std::move(order);
    return result;
}

std::optional<CompileResult> RenderGraph::validateAccesses(std::vector<std::vector<std::size_t>>& writers) const {
    const std::size_t resourceCount = resources_.size();
    writers.assign(resourceCount, {});
    std::vector<std::optional<ResourceUsage>> firstWriteUsage(resourceCount);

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
            if (access.usage == ResourceUsage::Present) {
                return fail(GraphError::InvalidUsage,
                            "pass '" + pass.name + "' reads resource '" + resources_[access.resource.index].desc.name +
                                "' as Present, which is a frame state and not a pass access");
            }
            if (access.usage == ResourceUsage::Undefined) {
                return fail(GraphError::InvalidUsage,
                            "pass '" + pass.name + "' reads resource '" + resources_[access.resource.index].desc.name +
                                "' as Undefined, which is a frame state and not a pass access");
            }
            if (!isReadUsage(access.usage)) {
                return fail(GraphError::InvalidUsage, "pass '" + pass.name + "' reads resource '" +
                                                          resources_[access.resource.index].desc.name +
                                                          "' with write usage " + usageName(access.usage));
            }
        }

        std::set<std::size_t> writtenThisPass;
        for (const ResourceAccess& access : pass.writes) {
            if (!access.resource.valid() || (access.resource.index >= resourceCount)) {
                return fail(GraphError::UnknownResource, "pass '" + pass.name + "' refers to unknown resource #" +
                                                             std::to_string(access.resource.index));
            }
            if (access.usage == ResourceUsage::Present) {
                return fail(GraphError::InvalidUsage,
                            "pass '" + pass.name + "' writes resource '" + resources_[access.resource.index].desc.name +
                                "' as Present, which is a frame state and not a pass access");
            }
            if (access.usage == ResourceUsage::Undefined) {
                return fail(GraphError::InvalidUsage,
                            "pass '" + pass.name + "' writes resource '" + resources_[access.resource.index].desc.name +
                                "' as Undefined, which is a frame state and not a pass access");
            }
            if (isReadUsage(access.usage)) {
                return fail(GraphError::InvalidUsage, "pass '" + pass.name + "' writes resource '" +
                                                          resources_[access.resource.index].desc.name +
                                                          "' with read usage " + usageName(access.usage));
            }
            const std::size_t resourceIndex = access.resource.index;
            if (!writtenThisPass.insert(resourceIndex).second) {
                return fail(GraphError::DuplicateWrite, "pass '" + pass.name + "' writes resource '" +
                                                             resources_[resourceIndex].desc.name + "' twice");
            }
            std::vector<std::size_t>& resourceWriters = writers[resourceIndex];
            if (!resourceWriters.empty()) {
                // 색 부착물끼리는 선언 순서대로 이어지는 것으로 허용한다 (4-A5).
                const bool sequentialAttachments = (access.usage == ResourceUsage::ColorAttachment) &&
                                                   (firstWriteUsage[resourceIndex] == ResourceUsage::ColorAttachment);
                if (!sequentialAttachments) {
                    const std::string firstWriter = passes_[resourceWriters.front()].name;
                    return fail(GraphError::DuplicateWrite, "resource '" + resources_[resourceIndex].desc.name +
                                                                "' is written by both '" + firstWriter + "' and '" +
                                                                pass.name + "'");
                }
            } else {
                firstWriteUsage[resourceIndex] = access.usage;
            }
            resourceWriters.push_back(passIndex);
        }
    }

    return std::nullopt;
}

std::optional<CompileResult> RenderGraph::validateProducers(
    const std::vector<std::vector<std::size_t>>& writers) const {
    // 가져오지 않은 자원을 읽기만 하고 쓴 패스가 없으면 거부한다.
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        const PassDesc& pass = passes_[passIndex];
        for (const ResourceAccess& access : pass.reads) {
            const std::size_t resourceIndex = access.resource.index;
            if (!resources_[resourceIndex].imported && writers[resourceIndex].empty()) {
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

std::optional<CompileResult> RenderGraph::sortPasses(const std::vector<std::vector<std::size_t>>& writers,
                                                     std::vector<std::size_t>& order) const {
    // 생산자 → 소비자 간선을 만들고, 자기 자신에 대한 간선은 빼고 센다.
    std::set<std::pair<std::size_t, std::size_t>> edges;
    std::vector<std::vector<std::size_t>> outgoing(passes_.size());
    std::vector<std::size_t> indegree(passes_.size(), 0);
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        for (const ResourceAccess& access : passes_[passIndex].reads) {
            for (const std::size_t writerIndex : writers[access.resource.index]) {
                if (writerIndex == passIndex) {
                    continue;
                }
                if (edges.emplace(writerIndex, passIndex).second) {
                    outgoing[writerIndex].push_back(passIndex);
                    indegree[passIndex] += 1;
                }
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

std::vector<PassBarrierPlan> RenderGraph::buildBarrierPlans(const std::vector<std::size_t>& order,
                                                            std::vector<BarrierStep>& finalBarriers) const {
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

    // 모든 패스 뒤에 가져온 자원을 선언된 종료 상태로 돌려준다. present 대기로
    // 끝내야 swapchain 이미지를 그대로 제시할 수 있다.
    for (std::size_t resourceIndex = 0; resourceIndex < resourceCount; ++resourceIndex) {
        const ResourceRecord& record = resources_[resourceIndex];
        if (!record.finalUsage.has_value()) {
            continue;
        }

        const std::optional<LastAccess> last = lastByResource[resourceIndex];
        if (last.has_value() && (last->usage == *record.finalUsage)) {
            continue;
        }

        BarrierStep step{};
        step.resource = ResourceRef{.index = resourceIndex};
        if (last.has_value()) {
            step.from = last->usage;
        }
        step.to = *record.finalUsage;
        finalBarriers.push_back(step);
    }

    return plans;
}

std::size_t RenderGraph::passCount() const noexcept {
    return passes_.size();
}

std::size_t RenderGraph::resourceCount() const noexcept {
    return resources_.size();
}

std::string_view RenderGraph::passName(std::size_t passIndex) const noexcept {
    if (passIndex >= passes_.size()) {
        return {};
    }
    return passes_[passIndex].name;
}

void RenderGraph::execute(rhi::CommandEncoder& encoder, const FrameContext& context, const CompileResult& compiled,
                          TransientPool& pool, const std::function<rhi::Image(ResourceRef)>& resolveImage) const {
    execute(encoder, nullptr, context, compiled, pool, resolveImage);
}

void RenderGraph::execute(rhi::CommandEncoder& graphicsEncoder, rhi::CommandEncoder* computeEncoder,
                          const FrameContext& context, const CompileResult& compiled, TransientPool& pool,
                          const std::function<rhi::Image(ResourceRef)>& resolveImage) const {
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
            .arrayLayers = record.desc.arrayLayers,
        };
        acquired[lifetime.resource.index] = &pool.acquire(key);
    }

    // 콜백이 자기 자원의 실제 이미지·뷰를 찾는 창구이다. 가져온 자원은 뷰를
    // 그대로, transient 자원은 이번 실행에서 꺼낸 할당을 돌려준다.
    const auto resolveImageFor = [this, &acquired, &resolveImage](ResourceRef ref) -> rhi::Image {
        if (!ref.valid() || (ref.index >= resources_.size())) {
            return {};
        }
        if (resources_[ref.index].imported) {
            return resolveImage(ref);
        }
        const auto acquiredIt = acquired.find(ref.index);
        return (acquiredIt != acquired.end()) ? acquiredIt->second->allocation.image : rhi::Image{};
    };
    const auto resolveViewFor = [this, &acquired](ResourceRef ref) -> rhi::ImageView {
        if (!ref.valid() || (ref.index >= resources_.size())) {
            return {};
        }
        const ResourceRecord& record = resources_[ref.index];
        if (record.imported) {
            return record.view.value_or(rhi::ImageView{});
        }
        const auto acquiredIt = acquired.find(ref.index);
        return (acquiredIt != acquired.end()) ? acquiredIt->second->view : rhi::ImageView{};
    };
    const PassResources passResources{.image = resolveImageFor, .view = resolveViewFor};

    const auto recordBarrier = [this, &resolveImageFor](rhi::CommandEncoder& target, const BarrierStep& step,
                                                       bool computeQueue) {
        const ResourceRecord& record = resources_[step.resource.index];
        const rhi::Image image = resolveImageFor(step.resource);
        NXT_ASSERT_MSG(image.valid(), "배리어를 걸 이미지를 찾지 못했다.");
        if (image.valid()) {
            recordImageBarrier(target, image, step, record.desc.mipLevels, record.desc.arrayLayers, computeQueue);
        }
    };

    for (const PassBarrierPlan& plan : compiled.passPlans) {
        const PassDesc& pass = passes_[plan.passIndex];
        const bool targetCompute = (pass.domain == PassDomain::Compute) && (computeEncoder != nullptr);
        rhi::CommandEncoder& target = targetCompute ? *computeEncoder : graphicsEncoder;

        for (const BarrierStep& step : plan.barriers) {
            // 첨부 사용으로 들어가는 전이는 렌더 패스 시작이 맡는다.
            if ((step.to == ResourceUsage::ColorAttachment) || (step.to == ResourceUsage::DepthWrite)) {
                continue;
            }
            recordBarrier(target, step, targetCompute);
        }

        if (!pass.callback.has_value()) {
            NXT_LOG_ERROR(Renderer, Graph, "graph pass '{}' has no execution callback", pass.name);
            NXT_ASSERT_MSG(false, "그래프 패스에 실행 콜백이 없다.");
            continue;
        }
        (*pass.callback)(target, context, passResources);
    }

    // 모든 패스 뒤 마무리 전이이다. present 대기로 돌려주면 뒤의 렌더 패스가
    // 없으므로 첨부 사용으로 건너뛰는 규칙을 적용하지 않고 그대로 기록한다.
    for (const BarrierStep& step : compiled.finalBarriers) {
        recordBarrier(graphicsEncoder, step, false);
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
