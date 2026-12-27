#include <nxt/core/jobs/parallel.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/renderer/scene/draw_list.hpp>

namespace nxt::renderer {

void DrawList::clear() noexcept {
    objects_.clear();
}

void DrawList::add(const WorldObject& object) {
    objects_.push_back(&object);
}

std::size_t DrawList::size() const noexcept {
    return objects_.size();
}

bool DrawList::empty() const noexcept {
    return objects_.empty();
}

std::span<const WorldObject* const> DrawList::objects() const noexcept {
    return std::span<const WorldObject* const>{objects_.data(), objects_.size()};
}

void buildDrawList(const World& world, const math::Frustum& frustum, bool cullingEnabled, DrawList& output) {
    output.clear();

    const math::Frustum clipFrustum = math::Frustum::clipSpace();

    for (const WorldObject& object : world.objects()) {
        if (!cullingEnabled) {
            output.add(object);
            continue;
        }

        const math::Frustum& active = (object.space == ObjectSpace::World) ? frustum : clipFrustum;

        if (math::intersects(object.bounds, active)) {
            output.add(object);
        }
    }
}

void buildDrawList(const World& world, const math::Frustum& frustum, bool cullingEnabled, jobs::Scheduler& scheduler,
                   std::vector<DrawListChunk>& chunks, DrawList& output) {
    output.clear();

    const std::span<const WorldObject> objects = world.objects();
    const std::size_t chunkCount = jobs::parallelForChunkCount(scheduler.workerCount(), objects.size());
    if (chunkCount == 0) {
        return;
    }

    // 슬롯은 프레임을 넘겨 재사용한다. 원소 수가 줄어도 버리지 않아 다음에 다시
    // 할당하지 않는다. 이번 프레임에 쓰지 않는 뒤쪽 슬롯은 그대로 둔다.
    if (chunks.size() < chunkCount) {
        chunks.resize(chunkCount);
    }
    for (std::size_t chunk = 0; chunk < chunkCount; ++chunk) {
        chunks[chunk].list.clear();
    }

    const math::Frustum clipFrustum = math::Frustum::clipSpace();

    jobs::parallelFor(scheduler, 0, objects.size(), [&](std::size_t chunk, std::size_t begin, std::size_t end) {
        DrawList& visible = chunks[chunk].list;
        for (std::size_t index = begin; index < end; ++index) {
            const WorldObject& object = objects[index];
            if (!cullingEnabled) {
                visible.add(object);
                continue;
            }

            const math::Frustum& active = (object.space == ObjectSpace::World) ? frustum : clipFrustum;

            if (math::intersects(object.bounds, active)) {
                visible.add(object);
            }
        }
    });

    // 완료 순서가 아니라 청크 순서대로 합친다. 청크는 월드 순서의 연속 구간이므로
    // 결과도 월드 순서가 된다.
    for (std::size_t chunk = 0; chunk < chunkCount; ++chunk) {
        for (const WorldObject* object : chunks[chunk].list.objects()) {
            output.add(*object);
        }
    }
}

} // namespace nxt::renderer
