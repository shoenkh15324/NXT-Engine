#pragma once

#include <cstdint>
#include <nxt/assets/texture/texture_contract.hpp>
#include <string_view>

namespace nxt::test::texture {

using Error = nxt::assets::texture::TextureError;

/// @brief fixture가 텍스처 요청 입력인지, 입력이 참조하는 보조 파일인지 나타낸다.
enum class FixtureRole : std::uint8_t {
    Input = 0,
    SupportFile
};

/**
 * @brief 2-B1 텍스처 fixture 하나의 계약이다.
 *
 * `path`는 `tests/` 기준 상대 경로다. `fnv1a64`는 파일 바이트 전체의
 * FNV-1a 64 해시이며, `docs/assets/texture-contract.md`의 표와 같아야 한다.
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

/// @brief 2-B1 fixture 목록이다. 문서 표와 해시가 일치해야 한다.
inline constexpr FixtureFile kFixtures[] = {
    {"uv_quad", "fixtures/texture/uv_quad.gltf", FixtureRole::Input, true, 0x3235d191730916ccULL, Error::None,
     "외부 PNG·UV 방향·색 공간 기준"},
    {"uv_quad_buffer", "fixtures/texture/uv_quad.bin", FixtureRole::SupportFile, true, 0x08e71970602c1c47ULL,
     Error::None, "쿼드 정점·UV·인덱스"},
    {"uv_grid", "fixtures/texture/uv_grid.png", FixtureRole::SupportFile, true, 0xf77e8d36fe6c5c6eULL, Error::None,
     "4x2 RGBA 기준 픽셀"},
    {"uv_grid_jpeg", "fixtures/texture/uv_grid.jpg", FixtureRole::SupportFile, true, 0x741aaddc54f33dd5ULL, Error::None,
     "8x8 JPEG 기준 픽셀"},
    {"uv_quad_data_uri", "fixtures/texture/uv_quad_data_uri.gltf", FixtureRole::Input, true, 0x9d6b19c110ac67b1ULL,
     Error::None, "base64 data URI 이미지"},
    {"uv_quad_buffer_view", "fixtures/texture/uv_quad_buffer_view.glb", FixtureRole::Input, true, 0xcfdbb313151fefbaULL,
     Error::None, "GLB bufferView 이미지"},
    {"uv_quad_jpeg", "fixtures/texture/uv_quad_jpeg.gltf", FixtureRole::Input, true, 0xbff8bc4abeb6843cULL, Error::None,
     "JPEG 디코딩"},
    {"uv_quad_mime_mismatch", "fixtures/texture/uv_quad_mime_mismatch.gltf", FixtureRole::Input, true,
     0x76accc94694c32d6ULL, Error::UnsupportedFormat, "선언 MIME과 실제 포맷 불일치"},
    {"corrupt_png", "fixtures/texture/corrupt_png.gltf", FixtureRole::Input, true, 0x6a588cfe63cd891fULL,
     Error::MalformedImage, "PNG 헤더 손상"},
    {"oversized_png", "fixtures/texture/oversized_png.gltf", FixtureRole::Input, true, 0xdd823add321f1ae3ULL,
     Error::SizeLimitExceeded, "4096x1, maxDimension 초과"},
    {"unsupported_image", "fixtures/texture/unsupported_image.gltf", FixtureRole::Input, true, 0xddb60b810e7b5cc3ULL,
     Error::UnsupportedFormat, ".dds 참조"},
    {"missing_image", "fixtures/texture/missing_image.gltf", FixtureRole::Input, true, 0x71edc06b8bc8cfa8ULL,
     Error::FileNotFound, "이미지 파일 누락"},
    {"untextured_quad", "fixtures/texture/untextured_quad.gltf", FixtureRole::Input, true, 0x7d4c502cfaf35042ULL,
     Error::NoTextureReference, "baseColorTexture 없음(단색 대체 정책)"},
    {"corrupt_png_bytes", "fixtures/texture/corrupt.png", FixtureRole::SupportFile, true, 0xff8ced9d673ca52cULL,
     Error::None, "손상 PNG 바이트"},
    {"oversized_png_bytes", "fixtures/texture/oversized.png", FixtureRole::SupportFile, true, 0x838f0e4fdfd8c7d6ULL,
     Error::None, "4096x1 PNG 바이트"},
    {"unsupported_dds", "fixtures/texture/texture.dds", FixtureRole::SupportFile, true, 0x6281f0859730c576ULL,
     Error::None, "미지원 DDS 바이트"},
};

} // namespace nxt::test::texture
