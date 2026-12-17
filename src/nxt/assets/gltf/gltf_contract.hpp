#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace nxt::assets::gltf {

// ---------------------------------------------------------------------------
// 지원 표
// ---------------------------------------------------------------------------

/// @brief glTF 컨테이너 형식이다.
enum class GltfContainer : std::uint8_t {
    Gltf = 0, ///< '.gltf' JSON 문서
    Glb,      ///< '.glb' 이진 컨테이너
    Count
};

/// @brief 버퍼 데이터가 들어 있는 위치이다.
enum class GltfBufferStorage : std::uint8_t {
    ExternalFile = 0, ///< glTF 파일 기준 상대 경로의 외부 파일
    DataUriBase64,    ///< 'data:' URI에 base64로 내장
    GlbChunk,         ///< GLB의 BIN chunk
    Count
};

/// @brief 인덱스 버퍼의 성분 형식이다.
enum class GltfIndexType : std::uint8_t {
    None = 0, ///< 인덱스 없음(비인덱스 draw)
    UInt8,
    UInt16,
    UInt32,
    Count
};

/// @brief 정점 속성이다.
enum class GltfAttribute : std::uint8_t {
    Position = 0,
    TexCoord0,
    Normal,
    Tangent,
    Color0,
    Joints0,
    Weights0,
    Other, ///< 위 목록에 없는 속성
    Count
};

/// @brief primitive의 토폴로지이다. 값은 glTF 'mode'와 같다.
enum class GltfPrimitiveMode : std::uint8_t {
    Points = 0,
    Lines,
    LineLoop,
    LineStrip,
    Triangles,
    TriangleStrip,
    TriangleFan,
    Count
};

/// @brief 노드 변환의 표현 방식이다.
enum class GltfNodeTransform : std::uint8_t {
    Identity = 0, ///< 변화 없음
    Trs,          ///< translation/rotation/scale
    Matrix,       ///< 4x4 matrix
    Count
};

/// @brief enum 값을 배열 인덱스로 바꾼다.
template <typename Enum>
[[nodiscard]]
constexpr std::size_t toIndex(Enum value) noexcept {
    return static_cast<std::size_t>(value);
}

/// @brief 2-A 지원 표이다. 'Count'는 값이 아니므로 조회하지 않는다.
struct GltfSupport {
    std::array<bool, toIndex(GltfContainer::Count)> containers{};
    std::array<bool, toIndex(GltfBufferStorage::Count)> bufferStorages{};
    std::array<bool, toIndex(GltfIndexType::Count)> indexTypes{};
    std::array<bool, toIndex(GltfAttribute::Count)> attributes{};
    std::array<bool, toIndex(GltfPrimitiveMode::Count)> primitiveModes{};
    std::array<bool, toIndex(GltfNodeTransform::Count)> nodeTransforms{};
};

/// @brief 2-A가 실제로 지원하는 조합이다. 불변이므로 스레드 간 공유해도 된다.
inline constexpr GltfSupport kGltfSupport = [] {
    GltfSupport support{};

    support.containers[toIndex(GltfContainer::Gltf)] = true;
    support.containers[toIndex(GltfContainer::Glb)] = true;

    support.bufferStorages[toIndex(GltfBufferStorage::ExternalFile)] = true;
    support.bufferStorages[toIndex(GltfBufferStorage::DataUriBase64)] = true;
    support.bufferStorages[toIndex(GltfBufferStorage::GlbChunk)] = true;

    support.indexTypes[toIndex(GltfIndexType::None)] = true;
    support.indexTypes[toIndex(GltfIndexType::UInt16)] = true;
    support.indexTypes[toIndex(GltfIndexType::UInt32)] = true;

    support.attributes[toIndex(GltfAttribute::Position)] = true;
    support.attributes[toIndex(GltfAttribute::TexCoord0)] = true;

    support.primitiveModes[toIndex(GltfPrimitiveMode::Triangles)] = true;

    support.nodeTransforms[toIndex(GltfNodeTransform::Identity)] = true;
    support.nodeTransforms[toIndex(GltfNodeTransform::Trs)] = true;
    support.nodeTransforms[toIndex(GltfNodeTransform::Matrix)] = true;

    return support;
}();

[[nodiscard]]
constexpr bool isSupported(GltfContainer value) noexcept {
    return kGltfSupport.containers[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(GltfBufferStorage value) noexcept {
    return kGltfSupport.bufferStorages[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(GltfIndexType value) noexcept {
    return kGltfSupport.indexTypes[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(GltfAttribute value) noexcept {
    return kGltfSupport.attributes[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(GltfPrimitiveMode value) noexcept {
    return kGltfSupport.primitiveModes[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(GltfNodeTransform value) noexcept {
    return kGltfSupport.nodeTransforms[toIndex(value)];
}

// ---------------------------------------------------------------------------
// 입력 상한
// ---------------------------------------------------------------------------

/// @brief 2-A가 받아들이는 입력 크기 상한이다. 초과하면 요청 전체가 실패한다.
struct GltfLimits {
    std::uint64_t maxFileBytes = 16ull * 1024ull * 1024ull;
    std::uint64_t maxVertices = 262144ull;
    std::uint64_t maxIndices = 1572864ull;
    std::uint32_t maxNodes = 256u;
    std::uint32_t maxPrimitivesPerMesh = 16u;
    std::uint32_t maxExternalReferences = 8u;
};

/// @brief 2-A 입력 상한의 기본값이다.
inline constexpr GltfLimits kGltfLimits{};

// ---------------------------------------------------------------------------
// 프레임·업로드 예산
// ---------------------------------------------------------------------------

/**
 * @brief 2-A 게이트 A에서 판정할 예산이다.
 *
 * 값은 2-A1에서 고정한다. 측정 방법과 판정 규칙은
 * `docs/assets/gltf-input-contract.md` §8에 있다.
 */
struct GltfBudgets {
    /// @brief 정적 2메시 장면의 프레임 p95 상한이다. (ms)
    double frameP95Ms = 8.0;

    /// @brief 로딩을 포함한 측정 창에서 단일 프레임 상한이다. (ms)
    double frameMaxMs = 25.0;

    /// @brief 로딩 중 프레임 p95 상한이다. (ms)
    double loadingFrameP95Ms = 12.0;

    /// @brief 한 프레임에 staging에서 GPU로 복사하는 최대 바이트이다.
    std::uint64_t uploadBytesPerFrame = 16ull * 1024ull * 1024ull;

    /// @brief 한 프레임에 GpuReady로 게시하는 최대 메시·텍스처 수이다.
    std::uint32_t uploadsPerFrame = 4u;

    /// @brief fence 완료를 기다리는 최대 업로드 수이다.
    std::uint32_t inFlightUploads = 4u;

    /// @brief 한 프레임의 업로드 CPU 비용 상한이다. (ms)
    double uploadCpuMsPerFrame = 1.0;

    /// @brief 1 MiB 이하 fixture의 파싱 p95 상한이다. (ms)
    double parseP95Ms = 100.0;

    /// @brief 요청 제출부터 CpuReady까지의 p95 상한이다. (ms)
    double requestToCpuReadyP95Ms = 250.0;

    /// @brief Queued+Loading 상태로 동시에 둘 수 있는 메시·텍스처 각각의 요청 수이다.
    std::uint32_t inFlightRequests = 8u;
};

/// @brief 2-A 예산의 기본값이다.
inline constexpr GltfBudgets kGltfBudgets{};

// ---------------------------------------------------------------------------
// 오류 분류
// ---------------------------------------------------------------------------

/**
 * @brief 2-A 로더가 보고할 수 있는 오류이다.
 *
 * 부분 성공은 없다. 어떤 값이든 요청 전체를 실패시킨다.
 * 검사 순서는 `docs/assets/gltf-input-contract.md` §6에 고정돼 있다.
 */
enum class GltfError : std::uint8_t {
    None = 0,
    FileNotFound,               ///< 파일 또는 외부 참조가 없다.
    FileUnreadable,             ///< 권한·IO 오류로 읽지 못했다.
    FileTooLarge,               ///< 파일 크기 상한을 넘었다.
    UnsupportedFormat,          ///< `.gltf`/`.glb`가 아니다.
    UnsupportedUriScheme,       ///< `data:` 이외의 URI 스킴이다.
    MalformedContainer,         ///< GLB 헤더·chunk가 잘못됐다.
    MalformedJson,              ///< JSON 문법이 잘못됐다.
    MissingRequiredField,       ///< 필수 필드가 없다.
    UnsupportedVersion,         ///< `asset.version`이 2.x가 아니다.
    UnsupportedExtension,       ///< `extensionsRequired`에 미지원 확장이 있다.
    UnsupportedSceneFeature,    ///< skins·animations·morph target을 쓴다.
    UnsupportedPrimitiveMode,   ///< `mode`가 TRIANGLES가 아니다.
    UnsupportedAttribute,       ///< POSITION·TEXCOORD_0 외 속성을 쓴다.
    UnsupportedAccessorType,    ///< accessor의 type이 기대와 다르다.
    UnsupportedComponentType,   ///< 성분 형식이 기대와 다르다.
    UnsupportedMaterialFeature, ///< 텍스처·alpha·doubleSided를 쓴다.
    AccessorOutOfRange,         ///< accessor가 bufferView 범위를 넘는다.
    InvalidStride,              ///< byteStride가 정렬·크기 규칙을 어긴다.
    IndexOutOfRange,            ///< 인덱스가 정점 수를 넘는다.
    InvalidNodeTransform,       ///< matrix+TRS, 비유한 값, 음수 행렬식.
    EmptyMesh,                  ///< 그릴 정점이 없다.
    TooManyPrimitives,          ///< primitive 수 상한을 넘었다.
    SizeLimitExceeded,          ///< 정점·인덱스·노드 수 상한을 넘었다.
    Count
};

/// @brief 오류를 보고·집계할 때 쓰는 상위 범주이다.
enum class GltfErrorCategory : std::uint8_t {
    None = 0,
    Io,
    Container,
    Schema,
    Unsupported,
    Data,
    Budget,
    Count
};

/// @brief 오류의 상위 범주를 반환한다.
[[nodiscard]]
constexpr GltfErrorCategory categoryOf(GltfError error) noexcept {
    switch (error) {
        case GltfError::None:
            return GltfErrorCategory::None;

        case GltfError::FileNotFound:
        case GltfError::FileUnreadable:
            return GltfErrorCategory::Io;

        case GltfError::MalformedContainer:
            return GltfErrorCategory::Container;

        case GltfError::MalformedJson:
        case GltfError::MissingRequiredField:
        case GltfError::UnsupportedVersion:
            return GltfErrorCategory::Schema;

        case GltfError::UnsupportedFormat:
        case GltfError::UnsupportedUriScheme:
        case GltfError::UnsupportedExtension:
        case GltfError::UnsupportedSceneFeature:
        case GltfError::UnsupportedPrimitiveMode:
        case GltfError::UnsupportedAttribute:
        case GltfError::UnsupportedAccessorType:
        case GltfError::UnsupportedComponentType:
        case GltfError::UnsupportedMaterialFeature:
            return GltfErrorCategory::Unsupported;

        case GltfError::AccessorOutOfRange:
        case GltfError::InvalidStride:
        case GltfError::IndexOutOfRange:
        case GltfError::InvalidNodeTransform:
        case GltfError::EmptyMesh:
            return GltfErrorCategory::Data;

        case GltfError::FileTooLarge:
        case GltfError::TooManyPrimitives:
        case GltfError::SizeLimitExceeded:
            return GltfErrorCategory::Budget;

        case GltfError::Count:
            break;
    }

    return GltfErrorCategory::None;
}

/// @brief 오류를 로그·fixture manifest에 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(GltfError error) noexcept {
    switch (error) {
        case GltfError::None:
            return "none";
        case GltfError::FileNotFound:
            return "file_not_found";
        case GltfError::FileUnreadable:
            return "file_unreadable";
        case GltfError::FileTooLarge:
            return "file_too_large";
        case GltfError::UnsupportedFormat:
            return "unsupported_format";
        case GltfError::UnsupportedUriScheme:
            return "unsupported_uri_scheme";
        case GltfError::MalformedContainer:
            return "malformed_container";
        case GltfError::MalformedJson:
            return "malformed_json";
        case GltfError::MissingRequiredField:
            return "missing_required_field";
        case GltfError::UnsupportedVersion:
            return "unsupported_version";
        case GltfError::UnsupportedExtension:
            return "unsupported_extension";
        case GltfError::UnsupportedSceneFeature:
            return "unsupported_scene_feature";
        case GltfError::UnsupportedPrimitiveMode:
            return "unsupported_primitive_mode";
        case GltfError::UnsupportedAttribute:
            return "unsupported_attribute";
        case GltfError::UnsupportedAccessorType:
            return "unsupported_accessor_type";
        case GltfError::UnsupportedComponentType:
            return "unsupported_component_type";
        case GltfError::UnsupportedMaterialFeature:
            return "unsupported_material_feature";
        case GltfError::AccessorOutOfRange:
            return "accessor_out_of_range";
        case GltfError::InvalidStride:
            return "invalid_stride";
        case GltfError::IndexOutOfRange:
            return "index_out_of_range";
        case GltfError::InvalidNodeTransform:
            return "invalid_node_transform";
        case GltfError::EmptyMesh:
            return "empty_mesh";
        case GltfError::TooManyPrimitives:
            return "too_many_primitives";
        case GltfError::SizeLimitExceeded:
            return "size_limit_exceeded";
        case GltfError::Count:
            break;
    }

    return "unknown";
}

/// @brief 오류 범주를 로그에 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(GltfErrorCategory category) noexcept {
    switch (category) {
        case GltfErrorCategory::None:
            return "none";
        case GltfErrorCategory::Io:
            return "io";
        case GltfErrorCategory::Container:
            return "container";
        case GltfErrorCategory::Schema:
            return "schema";
        case GltfErrorCategory::Unsupported:
            return "unsupported";
        case GltfErrorCategory::Data:
            return "data";
        case GltfErrorCategory::Budget:
            return "budget";
        case GltfErrorCategory::Count:
            break;
    }

    return "unknown";
}

} // namespace nxt::assets::gltf
