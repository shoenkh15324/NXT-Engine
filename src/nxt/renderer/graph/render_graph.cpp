#include <cstdint>
#include <nxt/renderer/graph/render_graph.hpp>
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

std::optional<ResourceRef> RenderGraph::importResource(std::string name, rhi::ImageView view, rhi::Format format) {
    if (name.empty() || (format == rhi::Format::Undefined) || hasResourceName(name)) {
        return std::nullopt;
    }

    ResourceRecord record{};
    record.desc.name = name;
    record.desc.format = format;
    record.imported = true;
    record.view = view;
    resources_.push_back(std::move(record));
    return ResourceRef{.index = resources_.size() - 1};
}

std::optional<ResourceRef> RenderGraph::createResource(ResourceDesc desc) {
    if (desc.name.empty() || (desc.format == rhi::Format::Undefined) || (desc.extent.width == 0) ||
        (desc.extent.width == 0) || (desc.mipLevels == 0) || hasResourceName(desc.name)) {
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

    const auto fail = [&result](GraphError error, std::string detail) {
        result.error = error;
        result.detail = std::move(detail);
        result.passOrder.clear();
        return result;
    };

    const std::size_t resourceCount = resources_.size();
    std::vector<std::optional<std::size_t>> producer(resourceCount);
    std::vector<std::uint32_t> writeCount(resourceCount, 0);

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

    // 가져오지 않은 자원을 읽기만 하고 쓴 패스가 없으면 거부한다.
    for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
        const PassDesc& pass = passes_[passIndex];
        for (const ResourceAccess& access : pass.reads) {
            const std::size_t resourceIndex = access.resource.index;
            if (!resources_[resourceIndex].imported && !producer[resourceIndex].has_value()) {
                return fail(GraphError::MissingProducer, "pass '" + pass.name + "' reads resource '" +
                                                             resources_[resourceIndex].desc.name +
                                                             "' but no pass writes it and it was not imported");
            }
        }
    }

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

    std::vector<std::size_t> order;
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
        std::string detail = "dependency cycle involving:";
        for (std::size_t passIndex = 0; passIndex < passes_.size(); ++passIndex) {
            if (indegree[passIndex] > 0) {
                detail += " '" + passes_[passIndex].name + "'";
            }
        }
        return fail(GraphError::Cycle, detail);
    }

    result.passOrder = std::move(order);
    return result;
}

std::size_t RenderGraph::passCount() const noexcept {
    return passes_.size();
}

std::size_t RenderGraph::resourceCount() const noexcept {
    return resources_.size();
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
