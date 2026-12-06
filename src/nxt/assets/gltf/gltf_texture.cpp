#include <nxt/assets/gltf/gltf_texture.hpp>
#include <nxt/assets/image/image_decoder.hpp>
#include <utility>

namespace nxt::assets::gltf {

namespace {

texture::TextureError mapGltfError(GltfError error) {
    switch (error) {
        case GltfError::None:
            return texture::TextureError::None;
        case GltfError::FileNotFound:
            return texture::TextureError::FileNotFound;
        case GltfError::FileUnreadable:
            return texture::TextureError::FileUnreadable;
        case GltfError::FileTooLarge:
            return texture::TextureError::FileTooLarge;
        case GltfError::UnsupportedFormat:
            return texture::TextureError::UnsupportedFormat;
        case GltfError::UnsupportedUriScheme:
            return texture::TextureError::UnsupportedUriScheme;
        case GltfError::MalformedContainer:
            return texture::TextureError::MalformedContainer;
        case GltfError::MalformedJson:
            return texture::TextureError::MalformedJson;
        case GltfError::MissingRequiredField:
            return texture::TextureError::MissingRequiredField;
        case GltfError::UnsupportedVersion:
            return texture::TextureError::UnsupportedFormat;
        case GltfError::UnsupportedExtension:
            return texture::TextureError::UnsupportedExtension;
        case GltfError::UnsupportedSceneFeature:
            return texture::TextureError::UnsupportedSceneFeature;
        case GltfError::UnsupportedPrimitiveMode:
        case GltfError::UnsupportedAttribute:
        case GltfError::UnsupportedAccessorType:
        case GltfError::UnsupportedComponentType:
        case GltfError::UnsupportedMaterialFeature:
            return texture::TextureError::UnsupportedMaterialFeature;
        case GltfError::AccessorOutOfRange:
        case GltfError::InvalidStride:
        case GltfError::IndexOutOfRange:
        case GltfError::InvalidNodeTransform:
        case GltfError::EmptyMesh:
            return texture::TextureError::ImageOutOfRange;
        case GltfError::TooManyPrimitives:
        case GltfError::SizeLimitExceeded:
            return texture::TextureError::SizeLimitExceeded;
        case GltfError::Count:
            break;
    }

    return texture::TextureError::FileUnreadable;
}

} // namespace

TextureLoadResult loadGltfTexture(const std::filesystem::path& contentRoot, std::string_view relativePath,
                                  texture::TextureColorSpace colorSpace, const texture::TextureLimits& limits,
                                  const GltfLimits& gltfLimits) {
    TextureLoadResult result;
    result.sourcePath = std::string{relativePath};

    GltfLoadResult document = loadGltfFile(contentRoot, relativePath, gltfLimits);
    result.readNs = document.readNs;

    if (!document.ok()) {
        result.error = mapGltfError(document.error);
        result.detail = std::move(document.detail);
        return result;
    }

    if (!document.image.has_value()) {
        result.error = texture::TextureError::NoTextureReference;
        result.detail = "glTF mesh has no baseColorTexture";
        return result;
    }

    const GltfImageRef& reference = *document.image;
    result.imageIndex = reference.imageIndex;
    result.textureIndex = reference.textureIndex;
    result.samplerIndex = reference.samplerIndex;
    result.texCoord = reference.texCoord;
    result.imageUri = reference.uri;

    if (reference.error != texture::TextureError::None) {
        result.error = reference.error;
        result.detail = reference.detail;
        return result;
    }

    std::optional<texture::TextureFileFormat> declaredFormat;
    if (!reference.mimeType.empty()) {
        declaredFormat = texture::formatFromMime(reference.mimeType);
    }

    texture::DecodeResult decoded;
    if (reference.storage == texture::TextureStorage::ExternalFile) {
        const std::filesystem::path gltfPath{result.sourcePath};
        const std::filesystem::path imageRoot = contentRoot / gltfPath.parent_path();
        decoded = texture::decodeImageFile(imageRoot, reference.uri, colorSpace, limits);
    } else {
        decoded = texture::decodeImage(std::span<const std::byte>{reference.bytes.data(), reference.bytes.size()},
                                       declaredFormat, colorSpace, limits);
    }

    result.readNs += decoded.readNs;
    result.decodeNs = decoded.decodeNs;

    if (!decoded.ok()) {
        result.error = decoded.error;
        result.detail = std::move(decoded.detail);
        return result;
    }

    result.image = std::move(decoded.image);
    return result;
}

} // namespace nxt::assets::gltf
