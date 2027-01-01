#include <cstdint>
#include <doctest/doctest.h>
#include <initializer_list>
#include <nxt/renderer/descriptor/material_set.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/scene/scene_shader_contract.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <vector>

namespace {

using nxt::renderer::kBaseColorTextureBinding;
using nxt::renderer::kBaseColorTextureSet;
using nxt::renderer::kBindlessMaterialCapacity;
using nxt::renderer::kBindlessTextureCapacity;
using nxt::renderer::kIblBrdfLutBinding;
using nxt::renderer::kIblIrradianceBinding;
using nxt::renderer::kIblPrefilteredBinding;
using nxt::renderer::kIblSet;
using nxt::renderer::kMaterialBufferBinding;
using nxt::renderer::kObjectRecordBinding;
using nxt::renderer::kObjectRecordSet;
using nxt::renderer::kShadowMapBinding;
using nxt::renderer::kShadowParamsBinding;
using nxt::renderer::kShadowParamsSet;
using nxt::renderer::validateSceneFragmentShader;
using nxt::renderer::validateSceneVertexShader;

using Words = std::vector<std::uint32_t>;

void appendInstruction(Words& words, std::uint32_t opcode, std::initializer_list<std::uint32_t> operands) {
    words.push_back((static_cast<std::uint32_t>(operands.size() + 1) << 16) | opcode);
    words.insert(words.end(), operands);
}

void appendInstruction(Words& words, std::uint32_t opcode, const Words& operands) {
    words.push_back((static_cast<std::uint32_t>(operands.size() + 1) << 16) | opcode);
    words.insert(words.end(), operands.begin(), operands.end());
}

[[nodiscard]]
Words makeHeader() {
    return {0x07230203u, 0x00010000u, 0u, 64u, 0u};
}

// "main\0"을 한 워드에 담은 값이다 (바이트가 리틀 엔디언 순서).
constexpr std::uint32_t kMainNameWord = 0x6e69616du;

[[nodiscard]]
Words makeVertexModule(std::uint32_t input0Components = 3, std::uint32_t pushVec4Count = 1, bool includePush = true,
                       std::uint32_t frameVec4Count = 4, bool includeFrame = true, bool instanced = false) {
    Words words = makeHeader();
    // %float=1, %in0Vec=2, %uvVec=3, %mat4=4, %vec4=5, %push=6,
    // %ptrPush=7, %ptrIn=8, %ptrInUv=9, %in0=10, %in1=11, %pushVar=12, %fn=13, %in2=14,
    // %frame=15, %ptrFrame=16, %frameVar=17,
    // instanced일 때 %ptrInVec4=18, %instance0..4=19..23
    appendInstruction(words, 22, {1, 32});                  // OpTypeFloat
    appendInstruction(words, 23, {2, 1, input0Components}); // OpTypeVector
    appendInstruction(words, 23, {3, 1, 2});                // OpTypeVector
    appendInstruction(words, 23, {5, 1, 4});                // OpTypeVector vec4
    appendInstruction(words, 24, {4, 5, 4});                // OpTypeMatrix mat4
    Words pushMembers{4};
    for (std::uint32_t index = 0; index < pushVec4Count; ++index) {
        pushMembers.push_back(5);
    }
    Words pushStruct{6};
    pushStruct.insert(pushStruct.end(), pushMembers.begin(), pushMembers.end());
    appendInstruction(words, 30, pushStruct); // mat4 + vec4 * pushVec4Count (계약은 80바이트)
    // 프레임 공통 uniform: mat4 세 개 + vec4 frameVec4Count개 = 192 + 16 * 개수
    Words frameMembers{4, 4, 4};
    for (std::uint32_t index = 0; index < frameVec4Count; ++index) {
        frameMembers.push_back(5);
    }
    Words frameStruct{15};
    frameStruct.insert(frameStruct.end(), frameMembers.begin(), frameMembers.end());
    appendInstruction(words, 30, frameStruct); // OpTypeStruct
    appendInstruction(words, 32, {7, 9, 6});   // OpTypePointer(push constant)
    appendInstruction(words, 32, {8, 1, 2});   // OpTypePointer(input)
    appendInstruction(words, 32, {9, 1, 3});   // OpTypePointer(input)
    appendInstruction(words, 32, {16, 2, 15}); // OpTypePointer(Uniform)
    if (instanced) {
        appendInstruction(words, 32, {18, 1, 5}); // OpTypePointer(input) to vec4
    }
    appendInstruction(words, 59, {8, 10, 1});  // OpVariable in0
    appendInstruction(words, 59, {9, 11, 1});  // OpVariable in1
    appendInstruction(words, 59, {8, 14, 1});  // OpVariable in2 (normal)
    if (instanced) {
        appendInstruction(words, 59, {18, 19, 1}); // OpVariable instance transform column 0
        appendInstruction(words, 59, {18, 20, 1}); // OpVariable instance transform column 1
        appendInstruction(words, 59, {18, 21, 1}); // OpVariable instance transform column 2
        appendInstruction(words, 59, {18, 22, 1}); // OpVariable instance transform column 3
        appendInstruction(words, 59, {18, 23, 1}); // OpVariable instance color
    }
    if (includePush) {
        appendInstruction(words, 59, {7, 12, 9}); // OpVariable push
    }
    if (includeFrame) {
        appendInstruction(words, 59, {16, 17, 2}); // OpVariable frame (Uniform)
        appendInstruction(words, 71, {17, 34, 0}); // DescriptorSet 0
        appendInstruction(words, 71, {17, 33, 0}); // Binding 0
    }
    appendInstruction(words, 71, {10, 30, 0}); // Location 0
    appendInstruction(words, 71, {11, 30, 1}); // Location 1
    appendInstruction(words, 71, {14, 30, 2}); // Location 2
    if (instanced) {
        appendInstruction(words, 71, {19, 30, 3}); // Location 3
        appendInstruction(words, 71, {20, 30, 4}); // Location 4
        appendInstruction(words, 71, {21, 30, 5}); // Location 5
        appendInstruction(words, 71, {22, 30, 6}); // Location 6
        appendInstruction(words, 71, {23, 30, 7}); // Location 7
    }
    Words entryPoint{0, 13, kMainNameWord, 0, 10, 11, 14};
    if (includePush) {
        entryPoint.push_back(12);
    }
    if (instanced) {
        entryPoint.insert(entryPoint.end(), {19, 20, 21, 22, 23});
    }
    appendInstruction(words, 15, entryPoint); // OpEntryPoint vertex
    return words;
}

[[nodiscard]]
Words makeIndirectVertexModule(std::uint32_t recordSet = kObjectRecordSet,
                               std::uint32_t recordBinding = kObjectRecordBinding, bool includeStorage = true,
                               std::uint32_t pushVec4Count = 0) {
    Words words = makeHeader();
    // %float=1, %vec3=2, %vec2=3, %mat4=4, %vec4=5, %uint=6, %pushStruct=7,
    // %frameStruct=8, %ptrPush=9, %ptrInput=10, %ptrFrame=11, %storageStruct=12,
    // %ptrStorage=13, %in0=14, %in1=15, %in2=16, %frameVar=17, %pushVar=18, %storageVar=19,
    // %fn=20, %builtin=21, %ptrBuiltin=22, %builtinVar=23
    appendInstruction(words, 22, {1, 32});
    appendInstruction(words, 23, {2, 1, 3});
    appendInstruction(words, 23, {3, 1, 2});
    appendInstruction(words, 23, {5, 1, 4});
    appendInstruction(words, 24, {4, 5, 4});
    appendInstruction(words, 21, {6, 32, 0});
    Words pushMembers{6};
    for (std::uint32_t index = 0; index < pushVec4Count; ++index) {
        pushMembers.push_back(5);
    }
    Words pushStruct{7};
    pushStruct.insert(pushStruct.end(), pushMembers.begin(), pushMembers.end());
    appendInstruction(words, 30, pushStruct);
    appendInstruction(words, 30, {8, 4, 4, 4, 5, 5, 5, 5});
    appendInstruction(words, 32, {9, 9, 7});
    appendInstruction(words, 32, {10, 1, 2});
    appendInstruction(words, 32, {11, 2, 8});
    appendInstruction(words, 30, {12, 6});
    appendInstruction(words, 32, {13, 12, 12});
    appendInstruction(words, 32, {22, 1, 6});
    appendInstruction(words, 32, {24, 1, 3});
    appendInstruction(words, 59, {10, 14, 1});
    appendInstruction(words, 59, {24, 15, 1});
    appendInstruction(words, 59, {10, 16, 1});
    appendInstruction(words, 59, {11, 17, 2});
    appendInstruction(words, 59, {9, 18, 9});
    if (includeStorage) {
        appendInstruction(words, 59, {13, 19, 12});
    }
    appendInstruction(words, 59, {22, 23, 1});
    appendInstruction(words, 71, {17, 34, 0});
    appendInstruction(words, 71, {17, 33, 0});
    if (includeStorage) {
        appendInstruction(words, 71, {19, 34, recordSet});
        appendInstruction(words, 71, {19, 33, recordBinding});
    }
    appendInstruction(words, 71, {23, 11, 41}); // BuiltIn DrawIndex
    appendInstruction(words, 71, {14, 30, 0});
    appendInstruction(words, 71, {15, 30, 1});
    appendInstruction(words, 71, {16, 30, 2});
    Words entryPoint{0, 20, kMainNameWord, 0, 14, 15, 16, 17, 18, 23};
    if (includeStorage) {
        entryPoint.push_back(19);
    }
    appendInstruction(words, 15, entryPoint);
    return words;
}

[[nodiscard]]
Words makeFragmentModule(std::uint32_t baseColorSet = kBaseColorTextureSet,
                         std::uint32_t baseColorBinding = kBaseColorTextureBinding,
                         std::uint32_t shadowMapBinding = kShadowMapBinding, bool includeShadowSet = true,
                         std::uint32_t materialArrayCount = kBindlessMaterialCapacity,
                         std::uint32_t materialBufferBinding = kMaterialBufferBinding, bool includeIbl = false) {
    Words words = makeHeader();
    // %float=1, %vec4=2, %mat4=3, %sampledImage=4, %uint=5,
    // %textureCount=6, %sampledArray=7, %sampledPtr=8, %baseColor=9,
    // %materialData=10, %materialCount=11, %materialArray=12, %materialBlock=13,
    // %materialPtr=14, %materialVar=15,
    // %shadowStruct=16, %shadowPtr=17, %shadowParamsVar=18,
    // %shadowMapImage=19, %shadowMapPtr=20, %shadowMapVar=21, %fn=22
    appendInstruction(words, 22, {1, 32});                           // OpTypeFloat
    appendInstruction(words, 23, {2, 1, 4});                         // OpTypeVector vec4
    appendInstruction(words, 24, {3, 2, 4});                         // OpTypeMatrix mat4

    // base color 텍스처 배열: sampler2D[64]
    appendInstruction(words, 27, {4});                               // OpTypeSampledImage
    appendInstruction(words, 21, {5, 32, 0});                        // OpTypeInt uint
    appendInstruction(words, 43, {5, 6, kBindlessTextureCapacity});  // OpConstant 64
    appendInstruction(words, 28, {7, 4, 6});                         // OpTypeArray sampler2D[64]
    appendInstruction(words, 32, {8, 0, 7});                         // OpTypePointer(UniformConstant)
    appendInstruction(words, 59, {8, 9, 0});                         // OpVariable baseColorTextures
    appendInstruction(words, 71, {9, 34, baseColorSet});             // OpDecorate DescriptorSet
    appendInstruction(words, 71, {9, 33, baseColorBinding});         // OpDecorate Binding

    // 재질 uniform 배열: MaterialBuffer { MaterialData materials[N]; }
    appendInstruction(words, 30, {10, 2, 2});                        // OpTypeStruct MaterialData
    appendInstruction(words, 43, {5, 11, materialArrayCount});       // OpConstant N
    appendInstruction(words, 28, {12, 10, 11});                      // OpTypeArray MaterialData[N]
    appendInstruction(words, 30, {13, 12});                          // OpTypeStruct MaterialBuffer
    appendInstruction(words, 32, {14, 2, 13});                       // OpTypePointer(Uniform)
    appendInstruction(words, 59, {14, 15, 2});                       // OpVariable materials
    appendInstruction(words, 71, {15, 34, kBaseColorTextureSet});    // OpDecorate DescriptorSet
    appendInstruction(words, 71, {15, 33, materialBufferBinding});   // OpDecorate Binding

    if (includeShadowSet) {
        // ShadowParams uniform block: mat4 + vec4 * 3 = 112바이트
        appendInstruction(words, 30, {16, 3, 2, 2, 2});              // OpTypeStruct
        appendInstruction(words, 32, {17, 2, 16});                   // OpTypePointer(uniform)
        appendInstruction(words, 59, {17, 18, 2});                   // OpVariable
        appendInstruction(words, 71, {18, 34, kShadowParamsSet});    // OpDecorate DescriptorSet
        appendInstruction(words, 71, {18, 33, kShadowParamsBinding}); // OpDecorate Binding

        appendInstruction(words, 27, {19});                          // OpTypeSampledImage
        appendInstruction(words, 32, {20, 0, 19});                   // OpTypePointer(uniform constant)
        appendInstruction(words, 59, {20, 21, 0});                   // OpVariable
        appendInstruction(words, 71, {21, 34, kShadowParamsSet});    // OpDecorate DescriptorSet
        appendInstruction(words, 71, {21, 33, shadowMapBinding});    // OpDecorate Binding

    }

    Words entryPoint{4, 22, kMainNameWord, 0, 9, 15};
    if (includeShadowSet) {
        entryPoint.push_back(18);
        entryPoint.push_back(21);
    }
    if (includeIbl) {
        // set 5 IBL sampled images: irradiance/prefiltered cubemap + BRDF LUT.
        appendInstruction(words, 27, {23}); // OpTypeSampledImage
        appendInstruction(words, 32, {24, 0, 23}); // OpTypePointer UniformConstant
        appendInstruction(words, 59, {24, 25, 0});
        appendInstruction(words, 59, {24, 26, 0});
        appendInstruction(words, 59, {24, 27, 0});
        appendInstruction(words, 71, {25, 34, kIblSet});
        appendInstruction(words, 71, {25, 33, kIblIrradianceBinding});
        appendInstruction(words, 71, {26, 34, kIblSet});
        appendInstruction(words, 71, {26, 33, kIblPrefilteredBinding});
        appendInstruction(words, 71, {27, 34, kIblSet});
        appendInstruction(words, 71, {27, 33, kIblBrdfLutBinding});
        entryPoint.push_back(25);
        entryPoint.push_back(26);
        entryPoint.push_back(27);
    }
    appendInstruction(words, 15, entryPoint); // OpEntryPoint fragment
    return words;
}

[[nodiscard]]
Words makePerTextureFragmentModule(std::uint32_t samplerSet = kBaseColorTextureSet,
                                   std::uint32_t samplerBinding = kBaseColorTextureBinding,
                                   std::uint32_t shadowMapBinding = kShadowMapBinding,
                                   bool includeShadowSet = true) {
    Words words = makeHeader();
    // %float=1, %vec4=2, %mat4=3, %sampledImage=4,
    // %sampledPtr=8, %baseColor=9,
    // %shadowStruct=16, %shadowPtr=17, %shadowParamsVar=18,
    // %shadowMapImage=19, %shadowMapPtr=20, %shadowMapVar=21, %fn=22
    appendInstruction(words, 22, {1, 32}); // OpTypeFloat
    appendInstruction(words, 23, {2, 1, 4}); // OpTypeVector vec4
    appendInstruction(words, 24, {3, 2, 4}); // OpTypeMatrix mat4

    appendInstruction(words, 27, {4}); // OpTypeSampledImage
    appendInstruction(words, 32, {8, 0, 4}); // OpTypePointer(UniformConstant, sampledImage)
    appendInstruction(words, 59, {8, 9, 0}); // OpVariable baseColorTexture
    appendInstruction(words, 71, {9, 34, samplerSet}); // Decorate DescriptorSet
    appendInstruction(words, 71, {9, 33, samplerBinding}); // Decorate Binding

    if (includeShadowSet) {
        appendInstruction(words, 30, {16, 3, 2, 2, 2}); // OpTypeStruct ShadowParams
        appendInstruction(words, 32, {17, 2, 16}); // OpTypePointer(uniform)
        appendInstruction(words, 59, {17, 18, 2}); // OpVariable
        appendInstruction(words, 71, {18, 34, kShadowParamsSet});
        appendInstruction(words, 71, {18, 33, kShadowParamsBinding});

        appendInstruction(words, 27, {19}); // OpTypeSampledImage
        appendInstruction(words, 32, {20, 0, 19}); // OpTypePointer(uniform constant)
        appendInstruction(words, 59, {20, 21, 0}); // OpVariable
        appendInstruction(words, 71, {21, 34, kShadowParamsSet});
        appendInstruction(words, 71, {21, 33, shadowMapBinding});

        appendInstruction(words, 15, {4, 22, kMainNameWord, 0, 9, 18, 21}); // OpEntryPoint fragment
    } else {
        appendInstruction(words, 15, {4, 22, kMainNameWord, 0, 9}); // OpEntryPoint fragment
    }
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
    CHECK(validateSceneVertexShader(makeVertexModule(3, 2)).has_value());
}

TEST_CASE("push constant 변수가 없으면 거부된다") {
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1, false)).has_value());
}

TEST_CASE("프래그먼트 샘플러 binding이 다르면 거부된다") {
    // base color 텍스처는 set 1, binding 0이다 (4-B2).
    CHECK(validateSceneFragmentShader(makeFragmentModule(0, kBaseColorTextureBinding)).has_value());
    CHECK(validateSceneFragmentShader(makeFragmentModule(kBaseColorTextureSet, 1)).has_value());
    CHECK(validateSceneFragmentShader(makeFragmentModule(kBaseColorTextureSet, kBaseColorTextureBinding, 2)).has_value());
}

TEST_CASE("프래그먼트 셰이더에 그림자 set 2가 없으면 거부된다 (4-C2)") {
    CHECK(validateSceneFragmentShader(
              makeFragmentModule(kBaseColorTextureSet, kBaseColorTextureBinding, kShadowMapBinding, false))
              .has_value());
}

TEST_CASE("프레임 공통 uniform 크기가 계약과 다르면 거부된다 (4-B3)") {
    // mat4 3개 + vec4 3개 = 240바이트 (4-B3 계약은 256바이트)
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1, true, 3)).has_value());
}

TEST_CASE("프레임 공통 uniform이 없으면 거부된다 (4-B2)") {
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1, true, 4, false)).has_value());
}

TEST_CASE("잘못된 SPIR-V는 거부된다") {
    CHECK(validateSceneVertexShader(Words{0x07230203u}).has_value());
    CHECK(validateSceneVertexShader(Words{0xDEADBEEFu, 0, 0, 0, 0}).has_value());
}

TEST_CASE("프래그먼트 셰이더에 그림자 sampling set 2가 있으면 검증을 통과한다 (4-C2)") {
    CHECK_FALSE(validateSceneFragmentShader(makeFragmentModule()).has_value());
}

TEST_CASE("instanced 씬 정점 셰이더 계약을 검증한다 (4-D3)") {
    CHECK_FALSE(validateSceneVertexShader(makeVertexModule(3, 1, true, 4, true, true), true).has_value());
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1, true, 4, true, false), true).has_value());
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1, true, 4, true, true), false).has_value());
}

TEST_CASE("재질 uniform 배열 크기가 계약과 다르면 거부된다 (5-A2)") {
    CHECK(validateSceneFragmentShader(makeFragmentModule(kBaseColorTextureSet, kBaseColorTextureBinding,
                                                         kShadowMapBinding, true, 32))
              .has_value());
}

TEST_CASE("재질 uniform binding이 다르면 거부된다 (5-A2)") {
    CHECK(validateSceneFragmentShader(makeFragmentModule(kBaseColorTextureSet, kBaseColorTextureBinding,
                                                         kShadowMapBinding, true, kBindlessMaterialCapacity, 0))
              .has_value());
}

TEST_CASE("다중 간접 draw 셰이더 계약은 4바이트 push constant와 set 4 오브젝트 레코드를 검증한다 (5-C5)") {
    CHECK_FALSE(validateSceneVertexShader(makeIndirectVertexModule(), false, true, true).has_value());
    // 비인디렉트 계약에는 80바이트 push constant가 필요하므로 4바이트 모듈은 거부된다.
    CHECK(validateSceneVertexShader(makeIndirectVertexModule(), false, true, false).has_value());
    // 오브젝트 레코드 버퍼가 없거나 set/binding이 다르면 거부된다.
    CHECK(validateSceneVertexShader(makeIndirectVertexModule(kObjectRecordSet, kObjectRecordBinding, false), false,
                                    true, true)
              .has_value());
    CHECK(validateSceneVertexShader(makeIndirectVertexModule(kObjectRecordSet + 1u), false, true, true).has_value());
    CHECK(validateSceneVertexShader(makeIndirectVertexModule(kObjectRecordSet, kObjectRecordBinding + 1u), false,
                                    true, true)
              .has_value());
    // per-texture fragment는 indirect 모드에서도 단일 sampler와 그림자 set만 검증한다.
    CHECK_FALSE(validateSceneFragmentShader(makePerTextureFragmentModule(), false, true).has_value());
}

TEST_CASE("IBL 프래그먼트 계약은 set 5의 세 sampled image를 요구한다 (5-D1)") {
    CHECK(validateSceneFragmentShader(makeFragmentModule(), true, false, true).has_value());
    CHECK_FALSE(validateSceneFragmentShader(
                  makeFragmentModule(kBaseColorTextureSet, kBaseColorTextureBinding, kShadowMapBinding, true,
                                     kBindlessMaterialCapacity, kMaterialBufferBinding, true),
                  true, false, true)
                  .has_value());
}

TEST_CASE("bindless=false 셰이더 계약은 단일 sampler와 96바이트 push constant를 검증한다 (5-A4)") {
    CHECK_FALSE(validateSceneFragmentShader(makePerTextureFragmentModule(), false).has_value());
    CHECK_FALSE(validateSceneVertexShader(makeVertexModule(3, 2), false, false).has_value());
    CHECK_FALSE(validateSceneVertexShader(makeVertexModule(3, 2, true, 4, true, true), true, false).has_value());

    // bindless=true 계약에는 80바이트가 필요하다.
    CHECK(validateSceneVertexShader(makeVertexModule(3, 2), false, true).has_value());
    CHECK(validateSceneVertexShader(makeVertexModule(3, 1), false, false).has_value());

    // per-texture 모드는 단일 sampler가 필요하고 배열·MaterialBuffer를 거부한다.
    CHECK(validateSceneFragmentShader(makeFragmentModule(), false).has_value());
    CHECK(validateSceneFragmentShader(makePerTextureFragmentModule(), true).has_value());
    CHECK(validateSceneFragmentShader(
              makePerTextureFragmentModule(kBaseColorTextureSet, kBaseColorTextureBinding, kShadowMapBinding, false),
              false)
              .has_value());
}
