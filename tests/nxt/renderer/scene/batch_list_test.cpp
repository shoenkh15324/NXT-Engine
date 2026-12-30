#include <algorithm>
#include <doctest/doctest.h>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/scene/batch_list.hpp>
#include <span>
#include <vector>

namespace {

namespace renderer = ::nxt::renderer;
namespace math = ::nxt::math;

renderer::SceneProxy makeObject(renderer::MeshHandle mesh, renderer::TextureHandle texture, float metallic,
                                float roughness, renderer::ObjectSpace space, math::Vec3 color, float tag) {
    renderer::SceneProxy object{};
    object.model(0, 3) = tag;
    object.color = color;
    object.texture = texture;
    object.mesh = mesh;
    object.space = space;
    object.metallic = metallic;
    object.roughness = roughness;
    return object;
}

std::span<const renderer::WorldObject* const> toVisible(const std::vector<renderer::SceneProxy>& storage,
                                                        std::vector<const renderer::WorldObject*>& visible) {
    visible.clear();
    visible.reserve(storage.size());
    for (const renderer::SceneProxy& object : storage) {
        visible.push_back(&object);
    }
    return visible;
}

} // namespace

TEST_CASE("배치는 첫 등장 순서로 만들고 배치 안 월드 순서를 유지한다 (4-D1)") {
    const renderer::MeshHandle meshA = renderer::MeshHandle::make(0, 1);
    const renderer::MeshHandle meshB = renderer::MeshHandle::make(1, 1);
    const renderer::TextureHandle texture1 = renderer::TextureHandle::make(0, 1);
    const renderer::TextureHandle texture2 = renderer::TextureHandle::make(1, 1);

    std::vector<renderer::SceneProxy> storage;
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 1.0f));
    storage.push_back(
        makeObject(meshB, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{0.0f, 1.0f, 0.0f}, 2.0f));
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 3.0f));
    storage.push_back(
        makeObject(meshA, texture2, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 1.0f, 0.0f}, 4.0f));
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 5.0f));

    std::vector<const renderer::WorldObject*> visible;
    renderer::BatchList list;
    renderer::buildBatches(toVisible(storage, visible), list);

    REQUIRE(list.batchCount() == 3);
    REQUIRE(list.instanceCount() == 5);
    CHECK(list.batchCount() == list.batches().size());
    CHECK(list.instanceCount() == storage.size());

    CHECK(list.batches()[0].key.mesh == meshA);
    CHECK(list.batches()[0].key.texture == texture1);
    CHECK(list.batches()[0].instanceCount == 3);
    CHECK(list.batches()[1].key.mesh == meshB);
    CHECK(list.batches()[1].instanceCount == 1);
    CHECK(list.batches()[2].key.texture == texture2);
    CHECK(list.batches()[2].instanceCount == 1);

    const std::span<const renderer::InstanceData> batch0 = list.instancesOf(list.batches()[0]);
    REQUIRE(batch0.size() == 3);
    CHECK(batch0[0].transform(0, 3) == doctest::Approx(1.0f));
    CHECK(batch0[1].transform(0, 3) == doctest::Approx(3.0f));
    CHECK(batch0[2].transform(0, 3) == doctest::Approx(5.0f));
    CHECK(batch0[0].color.x == doctest::Approx(1.0f));
    CHECK(batch0[1].color.x == doctest::Approx(1.0f));
    CHECK(batch0[2].color.x == doctest::Approx(1.0f));
    CHECK(batch0[2].color.w == doctest::Approx(1.0f));
}

TEST_CASE("배치 키는 색을 포함하고 메시·재질·파이프라인 상태를 구분한다 (5-A2)") {
    const renderer::MeshHandle meshA = renderer::MeshHandle::make(0, 1);
    const renderer::MeshHandle meshB = renderer::MeshHandle::make(1, 1);
    const renderer::TextureHandle texture1 = renderer::TextureHandle::make(0, 1);
    const renderer::TextureHandle texture2 = renderer::TextureHandle::make(1, 1);

    std::vector<renderer::SceneProxy> storage;
    // 같은 키, 같은 색 -> 같은 배치
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 1.0f));
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 2.0f));
    // 색만 다름 -> 다른 배치
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{0.0f, 1.0f, 0.0f}, 3.0f));
    // metallic / roughness / texture / mesh / space / pipeline 분리
    storage.push_back(
        makeObject(meshA, texture1, 0.2f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 4.0f));
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.9f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 5.0f));
    storage.push_back(
        makeObject(meshA, texture2, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 6.0f));
    storage.push_back(
        makeObject(meshB, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 7.0f));
    storage.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::Clip, math::Vec3{1.0f, 0.0f, 0.0f}, 8.0f));
    // 메시 없는 오브젝트는 unit triangle 파이프라인으로 묶인다. 색이 다르면 별도 배치다.
    storage.push_back(makeObject(renderer::MeshHandle{}, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World,
                                 math::Vec3{1.0f, 0.0f, 0.0f}, 9.0f));
    storage.push_back(makeObject(renderer::MeshHandle{}, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World,
                                 math::Vec3{1.0f, 0.0f, 0.0f}, 10.0f));
    storage.push_back(makeObject(renderer::MeshHandle{}, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World,
                                 math::Vec3{0.0f, 0.0f, 1.0f}, 11.0f));

    std::vector<const renderer::WorldObject*> visible;
    renderer::BatchList list;
    renderer::buildBatches(toVisible(storage, visible), list);

    REQUIRE(list.batchCount() == 9);
    REQUIRE(list.instanceCount() == 11);
    CHECK(list.batches()[0].instanceCount == 2);
    CHECK(list.batches()[1].instanceCount == 1);
    CHECK(list.batches()[2].instanceCount == 1);
    CHECK(list.batches()[3].instanceCount == 1);
    CHECK(list.batches()[4].instanceCount == 1);
    CHECK(list.batches()[5].instanceCount == 1);
    CHECK(list.batches()[6].instanceCount == 1);
    CHECK(list.batches()[7].instanceCount == 2);
    CHECK(list.batches()[7].key.pipeline == renderer::BatchPipelineKind::UnitTriangle);
    CHECK(list.batches()[8].instanceCount == 1);
    CHECK(list.batches()[8].key.pipeline == renderer::BatchPipelineKind::UnitTriangle);
    CHECK(list.batches()[8].key.baseColorFactor.x == doctest::Approx(0.0f));
    CHECK(list.batches()[8].key.baseColorFactor.z == doctest::Approx(1.0f));
}

TEST_CASE("같은 입력의 배치 결과는 결정적이고 재빌드하면 이전 결과를 비운다 (4-D1)") {
    const renderer::MeshHandle meshA = renderer::MeshHandle::make(0, 1);
    const renderer::MeshHandle meshB = renderer::MeshHandle::make(1, 1);
    const renderer::TextureHandle texture1 = renderer::TextureHandle::make(0, 1);

    std::vector<renderer::SceneProxy> storage;
    for (int index = 0; index < 8; ++index) {
        const renderer::MeshHandle mesh = ((index % 2) == 0) ? meshA : meshB;
        storage.push_back(makeObject(mesh, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World,
                                     math::Vec3{static_cast<float>(index), 0.0f, 0.0f}, static_cast<float>(index + 1)));
    }

    std::vector<const renderer::WorldObject*> visible;
    renderer::BatchList first;
    renderer::BatchList second;
    renderer::buildBatches(toVisible(storage, visible), first);
    renderer::buildBatches(toVisible(storage, visible), second);

    REQUIRE(first.batchCount() == second.batchCount());
    REQUIRE(first.instanceCount() == second.instanceCount());
    for (std::size_t batchIndex = 0; batchIndex < first.batchCount(); ++batchIndex) {
        const renderer::Batch& lhs = first.batches()[batchIndex];
        const renderer::Batch& rhs = second.batches()[batchIndex];
        CHECK(lhs.key == rhs.key);
        CHECK(lhs.instanceCount == rhs.instanceCount);
        const auto lhsInstances = first.instancesOf(lhs);
        const auto rhsInstances = second.instancesOf(rhs);
        REQUIRE(lhsInstances.size() == rhsInstances.size());
        for (std::size_t index = 0; index < lhsInstances.size(); ++index) {
            CHECK(lhsInstances[index].transform(0, 3) == doctest::Approx(rhsInstances[index].transform(0, 3)));
            CHECK(lhsInstances[index].color.x == doctest::Approx(rhsInstances[index].color.x));
        }
    }

    // visible 집합은 배치 전후로 같다.
    std::vector<float> tags;
    for (const renderer::Batch& batch : first.batches()) {
        for (const renderer::InstanceData& instance : first.instancesOf(batch)) {
            tags.push_back(instance.transform(0, 3));
        }
    }
    REQUIRE(tags.size() == storage.size());
    std::sort(tags.begin(), tags.end());
    for (std::size_t index = 0; index < tags.size(); ++index) {
        CHECK(tags[index] == doctest::Approx(static_cast<float>(index + 1)));
    }

    // 작은 입력으로 재빌드하면 이전 배치가 남지 않는다.
    std::vector<renderer::SceneProxy> smaller;
    smaller.push_back(
        makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{1.0f, 0.0f, 0.0f}, 10.0f));
    renderer::buildBatches(toVisible(smaller, visible), first);
    CHECK(first.batchCount() == 1);
    CHECK(first.instanceCount() == 1);

    renderer::buildBatches(std::span<const renderer::WorldObject* const>{}, first);
    CHECK(first.batchCount() == 0);
    CHECK(first.instanceCount() == 0);
}

TEST_CASE("배치당 인스턴스 수의 중앙값을 계산한다 (4-D1)") {
    const renderer::MeshHandle meshA = renderer::MeshHandle::make(0, 1);
    const renderer::MeshHandle meshB = renderer::MeshHandle::make(1, 1);
    const renderer::MeshHandle meshC = renderer::MeshHandle::make(2, 1);
    const renderer::TextureHandle texture1 = renderer::TextureHandle::make(0, 1);

    renderer::BatchList list;
    std::vector<const renderer::WorldObject*> emptyVisible;
    renderer::buildBatches(emptyVisible, list);
    CHECK(list.medianInstancesPerDraw() == doctest::Approx(0.0));

    std::vector<renderer::SceneProxy> oddStorage;
    for (int index = 0; index < 4; ++index) {
        oddStorage.push_back(makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{},
                                        static_cast<float>(index)));
    }
    oddStorage.push_back(makeObject(meshB, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{}, 4.0f));
    oddStorage.push_back(makeObject(meshC, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{}, 5.0f));
    std::vector<const renderer::WorldObject*> visible;
    renderer::buildBatches(toVisible(oddStorage, visible), list);
    REQUIRE(list.batchCount() == 3);
    CHECK(list.medianInstancesPerDraw() == doctest::Approx(1.0));

    std::vector<renderer::SceneProxy> evenStorage;
    for (int index = 0; index < 2; ++index) {
        evenStorage.push_back(makeObject(meshA, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{},
                                         static_cast<float>(index)));
    }
    for (int index = 0; index < 4; ++index) {
        evenStorage.push_back(makeObject(meshB, texture1, 0.1f, 0.5f, renderer::ObjectSpace::World, math::Vec3{},
                                         static_cast<float>(index + 2)));
    }
    renderer::buildBatches(toVisible(evenStorage, visible), list);
    REQUIRE(list.batchCount() == 2);
    CHECK(list.medianInstancesPerDraw() == doctest::Approx(3.0));
}
