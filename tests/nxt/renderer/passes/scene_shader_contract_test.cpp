#include <cstdint>
#include <doctest/doctest.h>
#include <initializer_list>
#include <nxt/renderer/passes/scene_shader_contract.hpp>
#include <vector>

namespace {

using nxt::renderer::validateSceneFragmentShader;
using nxt::renderer::validateSceneVertexShader;

using Words = std::vector<std::uint32_t>;

void appendInstruction(Words& words, std::uint32_t opcode, std::initializer_list<std::uint32_t> operands) {
    words.push_back((static_cast<std::uint32_t>(operands.size() + 1) << 16) | opcode);
    words.insert(words.end(), operands);
}

[[nodiscard]]
Words makeHeader() {
    return {0x07230203u, 0x00010000u, 0u, 64u, 0u};
}

// "main\0"을 한 워드에 담은 값이다 (바이트가 리틀 엔디언 순서).
constexpr std::uint32_t kMainNameWord = 0x6e69616du;

[[nodiscard]]
Words makeVertexModule(std::uint32_t input0Components = 3, std::uint32_t pushVec4Count = 2, bool includePush = true) {
    Words words = makeHeader();
    // %float=1, %vecA=2, %vecB=3, %mat4=4, %vec4=5, %push=6,
    // %ptrPush=7, %ptrIn=8, %ptrInUv=9, %in0=10, %in1=11, %pushVar=12, %fn=13, %in2=14
    appendInstruction(words, 22, {1, 32});                            // OpTypeFloat
    appendInstruction(words, 23, {2, 1, input0Components});           // OpTypeVector
    appendInstruction(words, 23, {3, 1, 2});                          // OpTypeVector
    appendInstruction(words, 23, {5, 1, 4});                          // OpTypeVector
    appendInstruction(words, 24, {4, 5, 4});                          // OpTypeMatrix
    if (pushVec4Count == 2) {
        appendInstruction(words, 30, {6, 4, 5, 5});                   // OpTypeStruct: mat4+vec4+vec4 = 96
    } else {
        appendInstruction(words, 30, {6, 4, 5});                      // OpTypeStruct: mat4+vec4 = 80
    }
    appendInstruction(words, 32, {7, 9, 6});                          // OpTypePointer(push)
    appendInstruction(words, 32, {8, 1, 2});                          // OpTypePointer(input)
    appendInstruction(words, 32, {9, 1, 3});                          // OpTypePointer(input)
    appendInstruction(words, 59, {8, 10, 1});                         // OpVariable in0
    appendInstruction(words, 59, {9, 11, 1});                         // OpVariable in1
    appendInstruction(words, 59, {8, 14, 1});                         // OpVariable in2 (normal)
    if (includePush) {
        appendInstruction(words, 59, {7, 12, 9});                     // OpVariable push
    }
    appendInstruction(words, 71, {10, 30, 0});                        // OpDecorate Location 0
    appendInstruction(words, 71, {11, 30, 1});                        // OpDecorate Location 1
    appendInstruction(words, 71, {14, 30, 2});                        // OpDecorate Location 2
    if (includePush) {
        appendInstruction(words, 15, {0, 13, kMainNameWord, 0, 10, 11, 14, 12}); // OpEntryPoint vertex
    } else {
        appendInstruction(words, 15, {0, 13, kMainNameWord, 0, 10, 11, 14});
    }
    return words;
}

[[nodiscard]]
Words makeFragmentModule(std::uint32_t descriptorSet = 0, std::uint32_t binding = 0) {
    Words words = makeHeader();
    // %sampled=1, %ptr=2, %tex=3, %fn=13
    appendInstruction(words, 27, {1});                                // OpTypeSampledImage
    appendInstruction(words, 32, {2, 0, 1});                          // OpTypePointer(uniform constant)
    appendInstruction(words, 59, {2, 3, 0});                          // OpVariable
    appendInstruction(words, 71, {3, 34, descriptorSet});             // OpDecorate DescriptorSet
    appendInstruction(words, 71, {3, 33, binding});                   // OpDecorate Binding
    appendInstruction(words, 15, {4, 13, kMainNameWord, 0, 3});          // OpEntryPoint fragment
    return words;
}

} // namespace

TEST_CASE("씬 정점 셰이더 계약이 맞으면 검증을 통과한다") {
    CHECK_FALSE(validateSceneVertexShader(makeVertexModule()).has_value());
}

TEST_CASE("씬 프래그먼트 셰이더 계약이 맞으면 검증을 통과한다") {
    CHECK_FALSE(validateSceneFragmentShader(makeFragmentModule()).has_value());
}

TEST_CASE("정점 입력 성분 수가 계약과 다르면 거부된다") {
    CHECK(validateSceneVertexShader(makeVertexModule(4)).has_value());
}

TEST_CASE("push constant 크기가 계약과 다르면 거부된다") {
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1)).has_value());
}

TEST_CASE("push constant 변수가 없으면 거부된다") {
    CHECK(validateSceneVertexShader(makeVertexModule(3, 2, false)).has_value());
}

TEST_CASE("프래그먼트 샘플러 binding이 다르면 거부된다") {
    CHECK(validateSceneFragmentShader(makeFragmentModule(0, 1)).has_value());
    CHECK(validateSceneFragmentShader(makeFragmentModule(1, 0)).has_value());
}

TEST_CASE("잘못된 SPIR-V는 거부된다") {
    CHECK(validateSceneVertexShader(Words{0x07230203u}).has_value());
    CHECK(validateSceneVertexShader(Words{0xDEADBEEFu, 0, 0, 0, 0}).has_value());
}
