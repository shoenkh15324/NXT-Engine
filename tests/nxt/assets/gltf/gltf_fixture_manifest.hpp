#pragma once

#include <cstdint>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <string_view>

namespace nxt::test::gltf {

using Error = nxt::assets::gltf::GltfError;

/// @brief fixture가 로더 입력인지, 입력이 참조하는 보조 파일인지 나타낸다.
enum class FixtureRole : std::uint8_t {
    Input = 0,
    SupportFile
};

/**
 * @brief 2-A fixture 하나의 계약이다.
 *
 * `path`는 `tests/` 기준 상대 경로다. `fnv1a64`는 파일 바이트 전체의
 * FNV-1a 64 해시이며, `docs/assets/gltf-input-contract.md`의 표와 같아야 한다.
 */
struct FixtureFile {
    std::string_view name;
    std::string_view path;
    FixtureRole role;
    bool present;
    std::uint64_t fnv1a64;
    Error expectedError;
    std::string_view usage;
};

/// @brief 2-A fixture 목록이다. 문서 표와 해시가 일치해야 한다.
inline constexpr FixtureFile kFixtures[] = {
    {"triangle_indexed", "fixtures/gltf/triangle_indexed.gltf", FixtureRole::Input, true, 0xadc092326887a0c5ULL,
     Error::None, "2-A3 정점·인덱스·UV·AABB 기준값, 2-A5 표시, 2-A6 로딩 표본"},
    {"triangle_indexed_buffer", "fixtures/gltf/triangle_indexed.bin", FixtureRole::SupportFile, true,
     0xce97a150f966627eULL, Error::None, "외부 버퍼 경로·범위 검증"},
    {"triangle_normal", "fixtures/gltf/triangle_normal.gltf", FixtureRole::Input, true, 0xe41e8de2f2dc2f3eULL,
     Error::None, "4-B1 NORMAL accessor 경로"},
    {"triangle_normal_buffer", "fixtures/gltf/triangle_normal.bin", FixtureRole::SupportFile, true,
     0x25af364d72b73d7bULL, Error::None, "NORMAL 포함 외부 버퍼"},
    {"triangle_embedded", "fixtures/gltf/triangle_embedded.gltf", FixtureRole::Input, true, 0xd060550f344c01e2ULL,
     Error::None, "data URI·비인덱스 경로"},
    {"triangle_glb", "fixtures/gltf/triangle.glb", FixtureRole::Input, true, 0x8eeafbb8e0e1c267ULL, Error::None,
     "GLB 컨테이너·BIN chunk"},
    {"corrupt_json", "fixtures/gltf/corrupt_json.gltf", FixtureRole::Input, true, 0x951e20f5932486f8ULL,
     Error::MalformedJson, "JSON 문법 오류"},
    {"corrupt_container", "fixtures/gltf/corrupt_container.glb", FixtureRole::Input, true, 0xa54b70022ffc17cbULL,
     Error::MalformedContainer, "GLB magic·길이 오류"},
    {"corrupt_accessor_range", "fixtures/gltf/corrupt_accessor_range.gltf", FixtureRole::Input, true,
     0x217082aec566de10ULL, Error::AccessorOutOfRange, "accessor가 bufferView를 넘음"},
    {"unsupported_mode", "fixtures/gltf/unsupported_mode.gltf", FixtureRole::Input, true, 0xc3e345c6f514955cULL,
     Error::UnsupportedPrimitiveMode, "TRIANGLE_STRIP"},
    {"unsupported_extension", "fixtures/gltf/unsupported_extension.gltf", FixtureRole::Input, true,
     0x62da53f6eb23c4f9ULL, Error::UnsupportedExtension, "extensionsRequired"},
    {"unsupported_attribute", "fixtures/gltf/unsupported_attribute.gltf", FixtureRole::Input, true,
     0x0b5e12770685da96ULL, Error::UnsupportedAttribute, "JOINTS_0"},
    {"unsupported_index_type", "fixtures/gltf/unsupported_index_type.gltf", FixtureRole::Input, true,
     0x057caa4fed9c0a51ULL, Error::UnsupportedComponentType, "uint8 인덱스"},
    {"unsupported_format", "fixtures/gltf/unsupported_format.obj", FixtureRole::Input, true, 0xe2f946b065b2ae47ULL,
     Error::UnsupportedFormat, ".obj 입력"},
    {"missing_external_buffer", "fixtures/gltf/missing_external_buffer.gltf", FixtureRole::Input, true,
     0x5d0ff097ff394140ULL, Error::FileNotFound, "외부 .bin 누락"},
    {"oversized_vertex_count", "fixtures/gltf/oversized_vertex_count.gltf", FixtureRole::Input, true,
     0xba080f573882117fULL, Error::SizeLimitExceeded, "예산 검사가 범위 검사보다 먼저"},
    {"unsupported_texture_reference", "fixtures/gltf/unsupported_texture_reference.gltf", FixtureRole::Input, true,
     0xe725b0ee4044da84ULL, Error::UnsupportedMaterialFeature, "normalTexture 참조"},
    {"missing_input", "fixtures/gltf/missing_input.gltf", FixtureRole::Input, false, 0x0000000000000000ULL,
     Error::FileNotFound, "최상위 경로 누락"},
    {"textured_missing_image", "fixtures/gltf/textured_missing_image.gltf", FixtureRole::Input, true,
     0xba5283fae168fec2ULL, Error::None, "baseColorTexture 참조, 이미지 누락은 텍스처 요청에서 보고"},
};

} // namespace nxt::test::gltf
