#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/gltf/gltf_loader_internal.hpp>
#include <nxt/assets/image/image_decoder.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nxt::assets::gltf {

const cgltf_node* findMeshNode(const cgltf_data& data, bool& multiple, std::string& detail) {
    multiple = false;

    std::vector<const cgltf_node*> stack;
    std::vector<const cgltf_node*> visited;

    const cgltf_scene* scene = data.scene;
    if (scene == nullptr && data.scenes_count > 0) {
        scene = &data.scenes[0];
    }

    if (scene != nullptr) {
        for (std::size_t i = 0; i < scene->nodes_count; ++i) {
            if (scene->nodes[i] != nullptr) {
                stack.push_back(scene->nodes[i]);
            }
        }
    } else {
        for (std::size_t i = 0; i < data.nodes_count; ++i) {
            stack.push_back(&data.nodes[i]);
        }
    }

    const cgltf_node* found = nullptr;
    while (!stack.empty()) {
        const cgltf_node* node = stack.back();
        stack.pop_back();

        if (node == nullptr) {
            continue;
        }
        if (std::find(visited.begin(), visited.end(), node) != visited.end()) {
            continue;
        }
        visited.push_back(node);

        if (node->mesh != nullptr) {
            if (found != nullptr) {
                multiple = true;
                detail = "multiple mesh instances are not supported by 2-A";
                return found;
            }
            found = node;
        }

        for (std::size_t i = 0; i < node->children_count; ++i) {
            stack.push_back(node->children[i]);
        }
    }

    return found;
}

StageResult resolveMeshNode(const cgltf_data& data, const cgltf_node*& out) {
    bool multiple = false;
    std::string detail;
    const cgltf_node* meshNode = findMeshNode(data, multiple, detail);

    if (multiple) {
        return fail(GltfError::UnsupportedSceneFeature, std::move(detail));
    }
    if ((meshNode == nullptr) || (meshNode->mesh == nullptr)) {
        return fail(GltfError::EmptyMesh, "no mesh node exists in the scene");
    }

    out = meshNode;
    return {};
}

StageResult computeWorldTransform(const cgltf_node& node, std::array<float, 16>& world) {
    cgltf_node_transform_world(&node, world.data());
    if (!finiteArray(world.data(), world.size())) {
        return fail(GltfError::InvalidNodeTransform, "node world transform contains a non-finite value");
    }
    if (determinant3(world.data()) < 0.0f) {
        return fail(GltfError::InvalidNodeTransform, "node world transform has a negative determinant");
    }

    return {};
}

// ---------------------------------------------------------------------------
// 12. base color 이미지 참조
// ---------------------------------------------------------------------------

/**
 * @brief 메시가 참조하는 baseColorTexture 이미지의 위치를 기록한다.
 *
 * 이미지 참조의 문제는 GltfImageRef::error로 남기고 메시 로딩을 실패시키지
 * 않는다. 외부 파일은 경로만 담고 실제 읽기는 텍스처 요청이 담당한다.
 */
void resolveBaseColorImage(const cgltf_data& data, const cgltf_node& meshNode, std::optional<GltfImageRef>& out) {
    out.reset();
    if (meshNode.mesh == nullptr) {
        return;
    }

    const cgltf_mesh& mesh = *meshNode.mesh;
    const cgltf_texture_view* shared = nullptr;
    for (std::size_t i = 0; i < mesh.primitives_count; ++i) {
        const cgltf_material* material = mesh.primitives[i].material;
        if ((material == nullptr) || !material->has_pbr_metallic_roughness) {
            continue;
        }

        const cgltf_texture_view& view = material->pbr_metallic_roughness.base_color_texture;
        if (view.texture != nullptr) {
            shared = &view;
            break;
        }
    }

    if (shared == nullptr) {
        return;
    }

    GltfImageRef ref;
    const cgltf_texture& texture = *shared->texture;
    ref.texCoord = static_cast<std::uint32_t>(shared->texcoord);
    ref.textureIndex = static_cast<std::uint32_t>(&texture - data.textures);
    if (texture.sampler != nullptr) {
        ref.samplerIndex = static_cast<std::uint32_t>(texture.sampler - data.samplers);
    }

    if (texture.image == nullptr) {
        ref.error = texture::TextureError::MissingImageSource;
        ref.detail = "base color texture has no image";
        out = std::move(ref);
        return;
    }

    const cgltf_image& image = *texture.image;
    ref.imageIndex = static_cast<std::uint32_t>(&image - data.images);
    const std::string_view mimeType = viewOf(image.mime_type);
    ref.mimeType = std::string{mimeType};

    if (image.buffer_view != nullptr) {
        ref.storage = texture::TextureStorage::BufferView;
        if (mimeType.empty()) {
            ref.error = texture::TextureError::UnsupportedMimeType;
            ref.detail = "bufferView image requires a supported mimeType";
            out = std::move(ref);
            return;
        }
        if (!texture::formatFromMime(mimeType).has_value()) {
            ref.error = texture::TextureError::UnsupportedMimeType;
            ref.detail = "bufferView image mimeType is not PNG or JPEG";
            out = std::move(ref);
            return;
        }

        const cgltf_buffer_view& view = *image.buffer_view;
        if ((view.buffer == nullptr) || (view.buffer->data == nullptr)) {
            ref.error = texture::TextureError::ImageOutOfRange;
            ref.detail = "bufferView image data is not available";
            out = std::move(ref);
            return;
        }

        const auto* begin = static_cast<const std::byte*>(view.buffer->data) + view.offset;
        ref.bytes.assign(begin, begin + view.size);
        out = std::move(ref);
        return;
    }

    if (image.uri != nullptr) {
        const std::string_view uri = viewOf(image.uri);

        if (isDataUri(uri)) {
            ref.storage = texture::TextureStorage::DataUriBase64;

            std::string mediaType;
            std::string detail;
            const GltfError decodeError = decodeDataUri(uri, ref.bytes, &mediaType, detail);
            if (decodeError != GltfError::None) {
                ref.error = texture::TextureError::MalformedImage;
                ref.detail = std::move(detail);
                out = std::move(ref);
                return;
            }

            if (!mediaType.empty()) {
                ref.mimeType = mediaType;
                if (!texture::formatFromMime(mediaType).has_value()) {
                    ref.error = texture::TextureError::UnsupportedMimeType;
                    ref.detail = "data URI image media type is not PNG or JPEG";
                    out = std::move(ref);
                    return;
                }
            }
        } else {
            ref.storage = texture::TextureStorage::ExternalFile;

            const std::optional<std::string> decodedUri = percentDecode(uri);
            if (!decodedUri.has_value()) {
                ref.error = texture::TextureError::FileNotFound;
                ref.detail = "image URI is not decodable";
                out = std::move(ref);
                return;
            }
            if (hasUriSchema(*decodedUri)) {
                ref.error = texture::TextureError::UnsupportedUriScheme;
                ref.detail = "only data URIs and relative image paths are supported";
                out = std::move(ref);
                return;
            }
            if (!texture::formatFromPath(*decodedUri).has_value()) {
                ref.error = texture::TextureError::UnsupportedFormat;
                ref.detail = "only .png, .jpg, and .jpeg images are supported";
                out = std::move(ref);
                return;
            }
            if (!mimeType.empty() && !texture::formatFromMime(mimeType).has_value()) {
                ref.error = texture::TextureError::UnsupportedMimeType;
                ref.detail = "image mimeType is not PNG or JPEG";
                out = std::move(ref);
                return;
            }

            ref.uri = *decodedUri;
        }

        out = std::move(ref);
        return;
    }

    ref.error = texture::TextureError::MissingImageSource;
    ref.detail = "image has neither uri nor bufferView";
    out = std::move(ref);
}

} // namespace nxt::assets::gltf
