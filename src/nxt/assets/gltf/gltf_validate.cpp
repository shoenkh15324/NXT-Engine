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

// ---------------------------------------------------------------------------
// 8. primitive, 속성, accessor type/component, 재질
// ---------------------------------------------------------------------------

bool materialHasUnsupportedFeature(const cgltf_material& material, std::string& detail) {
    if (material.double_sided) {
        detail = "doubleSided material is not supported";
        return true;
    }
    if (material.alpha_mode != cgltf_alpha_mode_opaque) {
        detail = "non-opaque alpha mode is not supported";
        return true;
    }

    if (material.has_pbr_metallic_roughness) {
        const auto& pbr = material.pbr_metallic_roughness;
        if (pbr.metallic_roughness_texture.texture != nullptr) {
            detail = "metallic-roughness texture is not supported";
            return true;
        }

        const cgltf_texture_view& baseColor = pbr.base_color_texture;
        if (baseColor.texture != nullptr) {
            if (baseColor.texcoord != 0) {
                detail = "base color texture must use TEXCOORD_0";
                return true;
            }
            if (baseColor.has_transform) {
                detail = "texture transform is not supported";
                return true;
            }
            if (baseColor.texture->has_basisu || baseColor.texture->has_webp) {
                detail = "compressed base color texture is not supported";
                return true;
            }
            if (baseColor.texture->image == nullptr) {
                detail = "base color texture has no image";
                return true;
            }

            const cgltf_image& image = *baseColor.texture->image;
            if ((image.uri == nullptr) && (image.buffer_view == nullptr)) {
                detail = "base color image has neither uri nor bufferView";
                return true;
            }
        }
    }

    if (material.has_pbr_specular_glossiness || material.has_clearcoat || material.has_transmission ||
        material.has_volume || material.has_ior || material.has_specular || material.has_sheen ||
        material.has_emissive_strength || material.has_iridescence || material.has_diffuse_transmission ||
        material.has_anisotropy || material.has_dispersion) {
        detail = "material extension is not supported";
        return true;
    }

    if ((material.normal_texture.texture != nullptr) || (material.occlusion_texture.texture != nullptr) ||
        (material.emissive_texture.texture != nullptr)) {
        detail = "texture reference is not supported";
        return true;
    }

    if (material.extensions_count > 0) {
        detail = "material extension is not supported";
        return true;
    }

    return false;
}

StageResult validatePrimitives(const cgltf_data& data, AccessorSet& vertexAccessors, AccessorSet& indexAccessors) {
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];
        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];

            if (primitive.type != cgltf_primitive_type_triangles) {
                return fail(GltfError::UnsupportedPrimitiveMode, "primitive mode is not TRIANGLES");
            }

            const cgltf_accessor* position = nullptr;
            const cgltf_accessor* texCoord = nullptr;
            const cgltf_accessor* normal = nullptr;

            for (std::size_t k = 0; k < primitive.attributes_count; ++k) {
                const cgltf_attribute& attribute = primitive.attributes[k];

                if ((attribute.type == cgltf_attribute_type_position) && (attribute.index == 0)) {
                    if (position != nullptr) {
                        return fail(GltfError::UnsupportedAttribute, "duplicate POSITION attribute");
                    }
                    position = attribute.data;
                    vertexAccessors.insert(position);
                } else if ((attribute.type == cgltf_attribute_type_texcoord) && (attribute.index == 0)) {
                    if (texCoord != nullptr) {
                        return fail(GltfError::UnsupportedAttribute, "duplicate TEXCOORD_0 attribute");
                    }
                    texCoord = attribute.data;
                    vertexAccessors.insert(texCoord);
                } else if ((attribute.type == cgltf_attribute_type_normal) && (attribute.index == 0)) {
                    if (normal != nullptr) {
                        return fail(GltfError::UnsupportedAttribute, "duplicate NORMAL attribute");
                    }
                    normal = attribute.data;
                    vertexAccessors.insert(normal);
                } else {
                    return fail(GltfError::UnsupportedAttribute,
                                "only POSITION, TEXCOORD_0 and NORMAL are supported");
                }
            }

            if (position == nullptr) {
                return fail(GltfError::MissingRequiredField, "POSITION attribute is required");
            }

            if (position->type != cgltf_type_vec3) {
                return fail(GltfError::UnsupportedAccessorType, "POSITION must be VEC3");
            }
            if (position->component_type != cgltf_component_type_r_32f) {
                return fail(GltfError::UnsupportedComponentType, "POSITION must be float32");
            }
            if (position->is_sparse) {
                return fail(GltfError::UnsupportedAccessorType, "sparse POSITION is not supported");
            }

            if (texCoord != nullptr) {
                if (texCoord->type != cgltf_type_vec2) {
                    return fail(GltfError::UnsupportedAccessorType, "TEXCOORD_0 must be VEC2");
                }
                if (texCoord->component_type != cgltf_component_type_r_32f) {
                    return fail(GltfError::UnsupportedComponentType, "TEXCOORD_0 must be float32");
                }
                if (texCoord->is_sparse) {
                    return fail(GltfError::UnsupportedAccessorType, "sparse TEXCOORD_0 is not supported");
                }
            }

            if (normal != nullptr) {
                if (normal->type != cgltf_type_vec3) {
                    return fail(GltfError::UnsupportedAccessorType, "NORMAL must be VEC3");
                }
                if (normal->component_type != cgltf_component_type_r_32f) {
                    return fail(GltfError::UnsupportedComponentType, "NORMAL must be float32");
                }
                if (normal->is_sparse) {
                    return fail(GltfError::UnsupportedAccessorType, "sparse NORMAL is not supported");
                }
                if (normal->count != position->count) {
                    return fail(GltfError::AccessorOutOfRange, "NORMAL count must match POSITION count");
                }
            }

            if (primitive.indices != nullptr) {
                if (primitive.indices->type != cgltf_type_scalar) {
                    return fail(GltfError::UnsupportedAccessorType, "indices must be SCALAR");
                }
                if ((primitive.indices->component_type != cgltf_component_type_r_16u) &&
                    (primitive.indices->component_type != cgltf_component_type_r_32u)) {
                    return fail(GltfError::UnsupportedComponentType, "indices must be unsigned short or unsigned int");
                }
                if (primitive.indices->is_sparse) {
                    return fail(GltfError::UnsupportedAccessorType, "sparse indices are not supported");
                }
                indexAccessors.insert(primitive.indices);
            }

            if (primitive.material != nullptr) {
                std::string materialDetail;
                if (materialHasUnsupportedFeature(*primitive.material, materialDetail)) {
                    return fail(GltfError::UnsupportedMaterialFeature, std::move(materialDetail));
                }
            }
        }
    }

    return {};
}

/**
 * @brief 메시의 모든 primitive가 같은 baseColorTexture를 쓰는지 검사한다.
 *
 * 한 메시는 한 번의 draw이므로 primitive마다 다른 텍스처를 쓸 수 없다.
 * 텍스처가 있는 primitive는 TEXCOORD_0도 가져야 한다.
 */
StageResult validateBaseColorTextures(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];

        const cgltf_texture* sharedTexture = nullptr;
        cgltf_int sharedTexCoord = 0;
        bool anyTextured = false;

        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            const cgltf_material* material = primitive.material;
            if ((material == nullptr) || !material->has_pbr_metallic_roughness) {
                continue;
            }

            const cgltf_texture_view& view = material->pbr_metallic_roughness.base_color_texture;
            if (view.texture == nullptr) {
                continue;
            }

            if (!anyTextured) {
                anyTextured = true;
                sharedTexture = view.texture;
                sharedTexCoord = view.texcoord;
            } else if ((view.texture != sharedTexture) || (view.texcoord != sharedTexCoord)) {
                return fail(GltfError::UnsupportedMaterialFeature, "all primitives must share one base color texture");
            }
        }

        if (!anyTextured) {
            continue;
        }

        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            const cgltf_material* material = primitive.material;
            const bool hasTexture = (material != nullptr) && material->has_pbr_metallic_roughness &&
                                    (material->pbr_metallic_roughness.base_color_texture.texture == sharedTexture);
            if (!hasTexture) {
                return fail(GltfError::UnsupportedMaterialFeature, "mesh mixes textured and untextured primitives");
            }

            if (cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0) == nullptr) {
                return fail(GltfError::MissingRequiredField, "TEXCOORD_0 is required for a base color texture");
            }
        }
    }

    return {};
}

// ---------------------------------------------------------------------------
// 9. 외부 버퍼 참조 해석
// ---------------------------------------------------------------------------

StageResult loadBuffers(cgltf_data& data, const GltfBufferReader& readBuffer, const GltfLimits& limits,
                        BufferStorage& storage, std::uint64_t& totalBytes) {
    storage.buffers.reserve(data.buffers_count);

    for (std::size_t i = 0; i < data.buffers_count; ++i) {
        cgltf_buffer& buffer = data.buffers[i];

        if (buffer.uri == nullptr) {
            if ((i == 0) && (data.bin != nullptr) && (data.bin_size > 0)) {
                if (data.bin_size < buffer.size) {
                    return fail(GltfError::AccessorOutOfRange, "GLB BIN chunk is smaller than buffer byteLength");
                }
                buffer.data = const_cast<void*>(data.bin);
                buffer.data_free_method = cgltf_data_free_method_none;
            }
            continue;
        }

        const std::string_view uri = viewOf(buffer.uri);

        if (isDataUri(uri)) {
            std::vector<std::byte> decoded;
            std::string detail;
            const GltfError uriError = decodeDataUri(uri, decoded, nullptr, detail);
            if (uriError != GltfError::None) {
                return fail(uriError, std::move(detail));
            }
            if (decoded.size() < buffer.size) {
                return fail(GltfError::AccessorOutOfRange, "data URI is smaller than buffer byteLength");
            }

            storage.buffers.push_back(std::move(decoded));
            buffer.data = storage.buffers.back().data();
            buffer.data_free_method = cgltf_data_free_method_none;
            continue;
        }

        const std::optional<std::string> decodedUri = percentDecode(uri);
        if (!decodedUri.has_value()) {
            return fail(GltfError::FileNotFound, "buffer URI is not decodable");
        }
        if (hasUriSchema(*decodedUri)) {
            return fail(GltfError::UnsupportedUriScheme, "only data URIs and relative paths are supported");
        }

        if (!readBuffer) {
            return fail(GltfError::FileNotFound, "external buffer reader is not available");
        }

        std::vector<std::byte> loaded;
        const GltfError readError = readBuffer(*decodedUri, buffer.size, loaded);
        if (readError != GltfError::None) {
            return fail(readError, "external buffer could not be read: " + *decodedUri);
        }
        if (loaded.size() < buffer.size) {
            return fail(GltfError::AccessorOutOfRange, "external buffer is smaller than buffer byteLength");
        }

        if (!checkedAdd(totalBytes, loaded.size(), totalBytes) || (totalBytes > limits.maxFileBytes)) {
            return fail(GltfError::FileTooLarge, "glTF plus external buffers exceed the size limit");
        }

        storage.buffers.push_back(std::move(loaded));
        buffer.data = storage.buffers.back().data();
        buffer.data_free_method = cgltf_data_free_method_none;
    }

    return {};
}

// ---------------------------------------------------------------------------
// 10. bufferView 범위, accessor 범위, stride, 인덱스 값
// ---------------------------------------------------------------------------

StageResult validateBufferViews(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
        const cgltf_buffer_view& view = data.buffer_views[i];

        if (view.buffer == nullptr) {
            return fail(GltfError::MissingRequiredField, "bufferView has no buffer");
        }
        if (view.buffer->data == nullptr) {
            return fail(GltfError::AccessorOutOfRange, "buffer data is not available");
        }

        std::uint64_t viewEnd = 0;
        if (!checkedAdd(view.offset, view.size, viewEnd)) {
            return fail(GltfError::AccessorOutOfRange, "bufferView range overflows");
        }
        if (viewEnd > view.buffer->size) {
            return fail(GltfError::AccessorOutOfRange, "bufferView exceeds buffer byteLength");
        }
    }

    return {};
}

StageResult validateAccessors(const cgltf_data& data, const AccessorSet& vertexAccessors,
                              const AccessorSet& indexAccessors) {
    for (std::size_t i = 0; i < data.accessors_count; ++i) {
        const cgltf_accessor& accessor = data.accessors[i];

        if (accessor.type == cgltf_type_invalid) {
            return fail(GltfError::UnsupportedAccessorType, "accessor type is invalid");
        }
        if (accessor.component_type == cgltf_component_type_invalid) {
            return fail(GltfError::UnsupportedComponentType, "accessor component type is invalid");
        }
        if (accessor.is_sparse) {
            return fail(GltfError::UnsupportedAccessorType, "sparse accessors are not supported");
        }
        if (accessor.buffer_view == nullptr) {
            return fail(GltfError::AccessorOutOfRange, "accessor has no bufferView");
        }
        if (accessor.count == 0) {
            continue;
        }

        const std::uint64_t componentSize = cgltf_component_size(accessor.component_type);
        const std::uint64_t elementSize = cgltf_calc_size(accessor.type, accessor.component_type);
        if ((componentSize == 0) || (elementSize == 0)) {
            return fail(GltfError::UnsupportedComponentType, "accessor element size is invalid");
        }

        if ((accessor.offset % componentSize) != 0) {
            return fail(GltfError::InvalidStride, "accessor byteOffset is not aligned");
        }
        if (accessor.stride < elementSize) {
            return fail(GltfError::InvalidStride, "accessor stride is smaller than element size");
        }
        if ((accessor.stride % componentSize) != 0) {
            return fail(GltfError::InvalidStride, "accessor stride is not aligned");
        }

        if (indexAccessors.contains(&accessor)) {
            if (accessor.stride != componentSize) {
                return fail(GltfError::InvalidStride, "index accessor stride must equal component size");
            }
        } else if (vertexAccessors.contains(&accessor)) {
            if ((accessor.stride % 4) != 0) {
                return fail(GltfError::InvalidStride, "vertex accessor stride must be 4-byte aligned");
            }

            std::uint64_t effectiveOffset = 0;
            if (!checkedAdd(accessor.buffer_view->offset, accessor.offset, effectiveOffset) ||
                ((effectiveOffset % 4) != 0)) {
                return fail(GltfError::InvalidStride, "vertex accessor byteOffset must be 4-byte aligned");
            }
        }

        if ((accessor.buffer_view->stride != 0) && (accessor.buffer_view->stride < elementSize)) {
            return fail(GltfError::InvalidStride, "bufferView byteStride is smaller than element size");
        }

        std::uint64_t required = 0;
        if (!checkedMul(accessor.stride, accessor.count - 1, required) ||
            !checkedAdd(required, accessor.offset, required) || !checkedAdd(required, elementSize, required)) {
            return fail(GltfError::AccessorOutOfRange, "accessor range overflows");
        }
        if (required > accessor.buffer_view->size) {
            return fail(GltfError::AccessorOutOfRange, "accessor exceeds bufferView range");
        }
    }

    return {};
}

StageResult validateIndexValues(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const cgltf_mesh& mesh = data.meshes[i];
        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
            const cgltf_primitive& primitive = mesh.primitives[j];
            if (primitive.indices == nullptr) {
                continue;
            }

            const cgltf_accessor* position = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
            if (position == nullptr) {
                continue;
            }

            for (std::size_t k = 0; k < primitive.indices->count; ++k) {
                const cgltf_size index = cgltf_accessor_read_index(primitive.indices, k);
                if (index >= position->count) {
                    return fail(GltfError::IndexOutOfRange, "index is greater than or equal to vertex count");
                }
            }
        }
    }

    return {};
}

// ---------------------------------------------------------------------------
// 11. 노드 변환
// ---------------------------------------------------------------------------

StageResult validateNodeTransforms(const cgltf_data& data) {
    for (std::size_t i = 0; i < data.nodes_count; ++i) {
        const cgltf_node& node = data.nodes[i];

        if (node.has_matrix && (node.has_translation || node.has_rotation || node.has_scale)) {
            return fail(GltfError::InvalidNodeTransform, "node has both matrix and TRS");
        }

        if (node.has_matrix && !finiteArray(node.matrix, 16)) {
            return fail(GltfError::InvalidNodeTransform, "node matrix contains a non-finite value");
        }
        if (node.has_translation && !finiteArray(node.translation, 3)) {
            return fail(GltfError::InvalidNodeTransform, "node translation contains a non-finite value");
        }
        if (node.has_rotation) {
            if (!finiteArray(node.rotation, 4)) {
                return fail(GltfError::InvalidNodeTransform, "node rotation contains a non-finite value");
            }

            const float norm = node.rotation[0] * node.rotation[0] + node.rotation[1] * node.rotation[1] +
                               node.rotation[2] * node.rotation[2] + node.rotation[3] * node.rotation[3];
            if (!std::isfinite(norm) || !(norm > 0.0f)) {
                return fail(GltfError::InvalidNodeTransform, "node rotation is not a valid quaternion");
            }
        }
        if (node.has_scale && !finiteArray(node.scale, 3)) {
            return fail(GltfError::InvalidNodeTransform, "node scale contains a non-finite value");
        }

        if (!validParentChain(&node, data.nodes_count)) {
            return fail(GltfError::InvalidNodeTransform, "node hierarchy contains a cycle");
        }

        std::array<float, 16> local{};
        cgltf_node_transform_local(&node, local.data());

        if (!finiteArray(local.data(), local.size())) {
            return fail(GltfError::InvalidNodeTransform, "node local transform contains a non-finite value");
        }
        if (determinant3(local.data()) < 0.0f) {
            return fail(GltfError::InvalidNodeTransform, "node local transform has a negative determinant");
        }
    }

    return {};
}

} // namespace nxt::assets::gltf
