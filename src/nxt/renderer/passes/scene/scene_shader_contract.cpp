#include <array>
#include <cstdint>
#include <map>
#include <nxt/renderer/descriptor/material_set.hpp>
#include <nxt/renderer/passes/scene/scene_shader_contract.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

// SPIR-V 표준 opcode·decoration·storage class·execution model 값이다.
constexpr std::uint32_t kOpTypeBool = 20;
constexpr std::uint32_t kOpTypeInt = 21;
constexpr std::uint32_t kOpTypeFloat = 22;
constexpr std::uint32_t kOpTypeVector = 23;
constexpr std::uint32_t kOpTypeMatrix = 24;
constexpr std::uint32_t kOpTypeSampledImage = 27;
constexpr std::uint32_t kOpTypeArray = 28;
constexpr std::uint32_t kOpTypeRuntimeArray = 29;
constexpr std::uint32_t kOpTypeStruct = 30;
constexpr std::uint32_t kOpTypePointer = 32;
constexpr std::uint32_t kOpConstant = 43;
constexpr std::uint32_t kOpVariable = 59;
constexpr std::uint32_t kOpEntryPoint = 15;
constexpr std::uint32_t kOpDecorate = 71;

constexpr std::uint32_t kDecorationBufferBlock = 3;
constexpr std::uint32_t kDecorationBuiltIn = 11;
constexpr std::uint32_t kDecorationLocation = 30;
constexpr std::uint32_t kDecorationBinding = 33;
constexpr std::uint32_t kDecorationDescriptorSet = 34;

constexpr std::uint32_t kStorageUniformConstant = 0;
constexpr std::uint32_t kStorageInput = 1;
constexpr std::uint32_t kStorageUniform = 2;
constexpr std::uint32_t kStoragePushConstant = 9;
constexpr std::uint32_t kStorageStorageBuffer = 12;

constexpr std::uint32_t kModelVertex = 0;
constexpr std::uint32_t kModelFragment = 4;

constexpr std::uint32_t kSpirvMagic = 0x07230203u;

enum class ScalarKind : std::uint8_t {
    Unknown,
    Float,
    Int,
    Bool,
};

struct TypeInfo {
    ScalarKind scalarKind{ScalarKind::Unknown};
    std::uint32_t scalarBits{0};
    /// @brief 벡터 성분 수 또는 행렬 열 수이다.
    std::uint32_t vectorComponents{0};
    std::uint32_t sizeBytes{0};
    std::uint32_t alignBytes{0};
    /// @brief 포인터가 가리키는 타입이다. 포인터가 아니면 0이다.
    std::uint32_t pointeeType{0};
    bool isPointer{false};
    bool isSampledImage{false};
    bool isArray{false};
    std::uint32_t arrayLength{0};
};

struct VariableInfo {
    std::uint32_t resultTypeId{0};
    std::uint32_t storageClass{0};
};

struct EntryPointInfo {
    std::uint32_t executionModel{0};
    std::vector<std::uint32_t> interfaceIds;
};

struct ModuleInfo {
    std::map<std::uint32_t, TypeInfo> types;
    std::map<std::uint32_t, VariableInfo> variables;
    std::map<std::uint32_t, std::uint32_t> locations;
    std::map<std::uint32_t, std::uint32_t> bindings;
    std::map<std::uint32_t, std::uint32_t> descriptorSets;
    std::map<std::uint32_t, std::uint32_t> builtins;
    std::set<std::uint32_t> bufferBlocks;
    std::map<std::uint32_t, std::uint32_t> constants;
    std::vector<EntryPointInfo> entries;
};

[[nodiscard]]
std::uint32_t roundUp(std::uint32_t value, std::uint32_t alignment) noexcept {
    if (alignment == 0) {
        return value;
    }
    return ((value + alignment - 1) / alignment) * alignment;
}

[[nodiscard]]
std::optional<std::string> parseModule(std::span<const std::uint32_t> words, ModuleInfo& module) {
    if (words.size() < 5) {
        return "SPIR-V module is shorter than the header";
    }
    if (words[0] != kSpirvMagic) {
        return "bad SPIR-V magic";
    }

    std::size_t index = 5;
    while (index < words.size()) {
        const std::uint32_t firstWord = words[index];
        const std::uint32_t wordCount = firstWord >> 16;
        const std::uint32_t opcode = firstWord & 0xFFFFu;
        if ((wordCount == 0) || (index + wordCount > words.size())) {
            return "malformed SPIR-V instruction stream at word" + std::to_string(index);
        }
        const std::span<const std::uint32_t> operands = words.subspan(index + 1, wordCount - 1);

        switch (opcode) {
            case kOpEntryPoint: {
                if (operands.size() < 2) {
                    return "SPIR-V entry point is truncated";
                }
                EntryPointInfo entry;
                entry.executionModel = operands[0];
                std::size_t nameIndex = 2;
                while ((nameIndex < operands.size()) && (operands[nameIndex] != 0)) {
                    ++nameIndex;
                }
                if (nameIndex >= operands.size()) {
                    return "SPIR-V entry point name is not terminated";
                }
                for (std::size_t operandIndex = nameIndex + 1; operandIndex < operands.size(); ++operandIndex) {
                    entry.interfaceIds.push_back(operands[operandIndex]);
                }
                module.entries.push_back(std::move(entry));
                break;
            }
            case kOpDecorate: {
                if (operands.size() >= 2) {
                    const std::uint32_t targetId = operands[0];
                    const std::uint32_t decoration = operands[1];
                    if (decoration == kDecorationBufferBlock) {
                        module.bufferBlocks.insert(targetId);
                    }
                    if (operands.size() >= 3) {
                        const std::uint32_t value = operands[2];
                        if (decoration == kDecorationLocation) {
                            module.locations[targetId] = value;
                        } else if (decoration == kDecorationBinding) {
                            module.bindings[targetId] = value;
                        } else if (decoration == kDecorationDescriptorSet) {
                            module.descriptorSets[targetId] = value;
                        } else if (decoration == kDecorationBuiltIn) {
                            module.builtins[targetId] = value;
                        }
                    }
                }
                break;
            }
            case kOpVariable: {
                if (operands.size() >= 3) {
                    module.variables[operands[1]] =
                        VariableInfo{.resultTypeId = operands[0], .storageClass = operands[2]};
                }
                break;
            }
            case kOpConstant: {
                if (operands.size() >= 3) {
                    module.constants[operands[1]] = operands[2];
                }
                break;
            }
            case kOpTypeBool: {
                if (!operands.empty()) {
                    TypeInfo info{};
                    info.scalarKind = ScalarKind::Bool;
                    info.scalarBits = 1;
                    info.sizeBytes = 4;
                    info.alignBytes = 4;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeInt:
            case kOpTypeFloat: {
                if (operands.size() >= 2) {
                    TypeInfo info{};
                    info.scalarKind = (opcode == kOpTypeFloat) ? ScalarKind::Float : ScalarKind::Int;
                    info.scalarBits = operands[1];
                    info.sizeBytes = operands[1] / 8;
                    info.alignBytes = operands[1] / 8;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeVector: {
                if (operands.size() >= 3) {
                    const auto elementIt = module.types.find(operands[1]);
                    if (elementIt == module.types.end()) {
                        return "SPIR-V vector element type is missing";
                    }
                    const TypeInfo element = elementIt->second;
                    TypeInfo info{};
                    info.scalarKind = element.scalarKind;
                    info.scalarBits = element.scalarBits;
                    info.vectorComponents = operands[2];
                    info.sizeBytes = element.sizeBytes * operands[2];
                    info.alignBytes = (operands[2] == 2) ? (element.alignBytes * 2) : (element.alignBytes * 4);
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeMatrix: {
                if (operands.size() >= 3) {
                    const auto columnIt = module.types.find(operands[1]);
                    if (columnIt == module.types.end()) {
                        return "SPIR-V matrix column type is missing";
                    }
                    const TypeInfo column = columnIt->second;
                    TypeInfo info{};
                    info.scalarKind = column.scalarKind;
                    info.scalarBits = column.scalarBits;
                    info.vectorComponents = operands[2];
                    info.sizeBytes = column.sizeBytes * operands[2];
                    info.alignBytes = column.alignBytes;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeSampledImage: {
                if (!operands.empty()) {
                    TypeInfo info{};
                    info.isSampledImage = true;
                    info.sizeBytes = 4;
                    info.alignBytes = 4;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeArray: {
                if (operands.size() >= 3) {
                    const auto elementIt = module.types.find(operands[1]);
                    if (elementIt == module.types.end()) {
                        return "SPIR-V array element type is missing";
                    }
                    const auto lengthIt = module.constants.find(operands[2]);
                    if (lengthIt == module.constants.end()) {
                        return "SPIR-V array length constant is missing";
                    }
                    const TypeInfo element = elementIt->second;
                    TypeInfo info{};
                    info.scalarKind = element.scalarKind;
                    info.scalarBits = element.scalarBits;
                    info.vectorComponents = element.vectorComponents;
                    info.isSampledImage = element.isSampledImage;
                    info.isArray = true;
                    info.arrayLength = lengthIt->second;
                    const std::uint32_t stride = roundUp(element.sizeBytes, element.alignBytes);
                    info.sizeBytes = stride * lengthIt->second;
                    info.alignBytes = element.alignBytes;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeRuntimeArray: {
                if (operands.size() >= 2) {
                    const auto elementIt = module.types.find(operands[1]);
                    if (elementIt == module.types.end()) {
                        return "SPIR-V runtime array element type is missing";
                    }
                    TypeInfo info = elementIt->second;
                    info.isArray = true;
                    info.arrayLength = 0;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypeStruct: {
                if (operands.empty()) {
                    break;
                }
                std::uint32_t offset = 0;
                std::uint32_t maxAlign = 0;
                bool complete = true;
                for (std::size_t memberIndex = 1; memberIndex < operands.size(); ++memberIndex) {
                    const auto memberIt = module.types.find(operands[memberIndex]);
                    if (memberIt == module.types.end()) {
                        return "SPIR-V struct member type is missing";
                    }
                    const TypeInfo member = memberIt->second;
                    offset = roundUp(offset, member.alignBytes) + member.sizeBytes;
                    if (member.alignBytes > maxAlign) {
                        maxAlign = member.alignBytes;
                    }
                }
                if (complete) {
                    TypeInfo info{};
                    info.sizeBytes = roundUp(offset, maxAlign);
                    info.alignBytes = maxAlign;
                    module.types[operands[0]] = info;
                }
                break;
            }
            case kOpTypePointer: {
                if (operands.size() >= 3) {
                    TypeInfo info{};
                    info.isPointer = true;
                    info.pointeeType = operands[2];
                    info.sizeBytes = 4;
                    info.alignBytes = 4;
                    module.types[operands[0]] = info;
                }
                break;
            }
            default:
                break;
        }

        index += wordCount;
    }
    return std::nullopt;
}

[[nodiscard]]
const EntryPointInfo* findEntry(const ModuleInfo& module, std::uint32_t executionModel) noexcept {
    for (const EntryPointInfo& entry : module.entries) {
        if (entry.executionModel == executionModel) {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]]
const TypeInfo* resolveVariableType(const ModuleInfo& module, const VariableInfo& variable) noexcept {
    const auto typeIt = module.types.find(variable.resultTypeId);
    if (typeIt == module.types.end()) {
        return nullptr;
    }
    const TypeInfo& type = typeIt->second;
    if (!type.isPointer) {
        return &type;
    }
    const auto pointeeIt = module.types.find(type.pointeeType);
    return (pointeeIt == module.types.end()) ? nullptr : &pointeeIt->second;
}

} // namespace

std::optional<std::string> validateSceneVertexShader(std::span<const std::uint32_t> words, bool instanced,
                                                     bool bindless, bool indirect) {
    ModuleInfo module{};
    if (const std::optional<std::string> error = parseModule(words, module)) {
        return error;
    }

    const EntryPointInfo* entry = findEntry(module, kModelVertex);
    if (entry == nullptr) {
        return "vertex entry point not found";
    }

    std::map<std::uint32_t, std::uint32_t> inputs;
    for (const std::uint32_t id : entry->interfaceIds) {
        const auto variableIt = module.variables.find(id);
        if (variableIt == module.variables.end()) {
            continue;
        }
        const VariableInfo& variable = variableIt->second;
        if (variable.storageClass != kStorageInput) {
            continue;
        }
        if (module.builtins.contains(id)) {
            continue;
        }
        const auto locationIt = module.locations.find(id);
        if (locationIt == module.locations.end()) {
            return "vertex input id " + std::to_string(id) + " has no Location decoration";
        }
        const TypeInfo* type = resolveVariableType(module, variable);
        if ((type == nullptr) || (type->scalarKind != ScalarKind::Float) || (type->vectorComponents == 0)) {
            return "vertex input at location " + std::to_string(locationIt->second) + " is not a float vector";
        }
        if (!inputs.emplace(locationIt->second, type->vectorComponents).second) {
            return "duplicate vertex input at location " + std::to_string(locationIt->second);
        }
    }

    std::array<std::pair<std::uint32_t, std::uint32_t>, 8> expectedInputs{};
    std::size_t expectedCount = 0;
    expectedInputs[expectedCount++] = {0, 3};
    expectedInputs[expectedCount++] = {1, 2};
    expectedInputs[expectedCount++] = {2, 3};
    if (instanced) {
        expectedInputs[expectedCount++] = {3, 4};
        expectedInputs[expectedCount++] = {4, 4};
        expectedInputs[expectedCount++] = {5, 4};
        expectedInputs[expectedCount++] = {6, 4};
        expectedInputs[expectedCount++] = {7, 4};
    }

    for (std::size_t index = 0; index < expectedCount; ++index) {
        const auto& [location, components] = expectedInputs[index];
        const auto inputIt = inputs.find(location);
        if (inputIt == inputs.end()) {
            return "missing vertex input at location " + std::to_string(location);
        }
        if (inputIt->second != components) {
            return "vertex input at location " + std::to_string(location) + " has " + std::to_string(inputIt->second) +
                   " components, expected " + std::to_string(components);
        }
    }

    for (const auto& [location, components] : inputs) {
        bool expected = false;
        for (std::size_t index = 0; index < expectedCount; ++index) {
            expected = expected || (location == expectedInputs[index].first);
        }
        if (!expected) {
            return "unexpected vertex input at location " + std::to_string(location);
        }
    }

    bool foundPushConstant = false;
    for (const auto& [id, variable] : module.variables) {
        if (variable.storageClass != kStoragePushConstant) {
            continue;
        }
        const TypeInfo* type = resolveVariableType(module, variable);
        if (type == nullptr) {
            return "push constant type is missing";
        }
        foundPushConstant = true;
        const std::uint32_t expectedPushConstantSize =
            indirect ? kIndirectDrawPushConstantSize
                     : (bindless ? kObjectPushConstantSize : kPerTextureObjectPushConstantSize);
        if (type->sizeBytes != expectedPushConstantSize) {
            return "push constant block size is " + std::to_string(type->sizeBytes) + " bytes, expected " +
                   std::to_string(expectedPushConstantSize);
        }
    }
    if (!foundPushConstant) {
        return "push constant variable not found";
    }

    bool foundObjectRecords = false;
    for (const auto& [id, variable] : module.variables) {
        bool isStorageBuffer = (variable.storageClass == kStorageStorageBuffer);
        if (!isStorageBuffer && (variable.storageClass == kStorageUniform)) {
            const auto pointerIt = module.types.find(variable.resultTypeId);
            isStorageBuffer = (pointerIt != module.types.end()) && pointerIt->second.isPointer &&
                              module.bufferBlocks.contains(pointerIt->second.pointeeType);
        }
        if (!isStorageBuffer) {
            continue;
        }
        const auto setIt = module.descriptorSets.find(id);
        if (setIt == module.descriptorSets.end()) {
            return "object record buffer id " + std::to_string(id) + " has no DescriptorSet decoration";
        }
        const auto bindingIt = module.bindings.find(id);
        if (bindingIt == module.bindings.end()) {
            return "object record buffer id " + std::to_string(id) + " has no Binding decoration";
        }
        if (!indirect || (setIt->second != kObjectRecordSet) || (bindingIt->second != kObjectRecordBinding)) {
            return "unexpected object record buffer at set " + std::to_string(setIt->second) + " binding " +
                   std::to_string(bindingIt->second);
        }
        foundObjectRecords = true;
    }
    if (indirect && !foundObjectRecords) {
        return "object record buffer (set " + std::to_string(kObjectRecordSet) + ", binding " +
               std::to_string(kObjectRecordBinding) + ") not found";
    }

    bool foundFrameUniform = false;
    for (const auto& [id, variable] : module.variables) {
        if (variable.storageClass != kStorageUniform) {
            continue;
        }
        const auto pointerIt = module.types.find(variable.resultTypeId);
        if ((pointerIt != module.types.end()) && pointerIt->second.isPointer &&
            module.bufferBlocks.contains(pointerIt->second.pointeeType)) {
            continue;
        }
        const TypeInfo* type = resolveVariableType(module, variable);
        if (type == nullptr) {
            return "frame uniform type is missing";
        }
        const auto setIt = module.descriptorSets.find(id);
        if (setIt == module.descriptorSets.end()) {
            return "frame uniform id " + std::to_string(id) + " has no DescriptorSet decoration";
        }
        const auto bindingIt = module.bindings.find(id);
        if (bindingIt == module.bindings.end()) {
            return "frame uniform id " + std::to_string(id) + " has no Binding decoration";
        }
        if ((setIt->second != kFrameUniformSet) || (bindingIt->second != kFrameUniformBinding)) {
            return "unexpected frame uniform at set " + std::to_string(setIt->second) + " binding " +
                   std::to_string(bindingIt->second) + ", expected set " + std::to_string(kFrameUniformSet) +
                   " binding " + std::to_string(kFrameUniformBinding);
        }
        if (type->sizeBytes != kFrameUniformSize) {
            return "frame uniform block size is " + std::to_string(type->sizeBytes) + " bytes, expected " +
                   std::to_string(kFrameUniformSize);
        }
        foundFrameUniform = true;
    }
    if (!foundFrameUniform) {
        return "frame uniform block (set " + std::to_string(kFrameUniformSet) + ", binding " +
               std::to_string(kFrameUniformBinding) + ") not found";
    }

    return std::nullopt;
}

std::optional<std::string> validateSceneFragmentShader(std::span<const std::uint32_t> words, bool bindless,
                                                       bool indirect, bool ibl) {
    ModuleInfo module{};
    if (const std::optional<std::string> error = parseModule(words, module)) {
        return error;
    }

    if (findEntry(module, kModelFragment) == nullptr) {
        return "fragment entry point not found";
    }

    bool foundBaseColor = false;
    bool foundMaterialBuffer = false;
    bool foundShadowParams = false;
    bool foundShadowMap = false;
    bool foundIblIrradiance = false;
    bool foundIblPrefiltered = false;
    bool foundIblBrdfLut = false;

    for (const auto& [id, variable] : module.variables) {
        const bool isUniformConstant = (variable.storageClass == kStorageUniformConstant);
        const bool isUniform = (variable.storageClass == kStorageUniform);

        if (!isUniformConstant && !isUniform) {
            continue;
        }

        const TypeInfo* type = resolveVariableType(module, variable);
        const auto setIt = module.descriptorSets.find(id);
        const auto bindingIt = module.bindings.find(id);

        if (isUniformConstant && (type != nullptr) && type->isSampledImage) {
            if (setIt == module.descriptorSets.end()) {
                return "sampled image id " + std::to_string(id) + " has no DescriptorSet decoration";
            }
            if (bindingIt == module.bindings.end()) {
                return "sampled image id " + std::to_string(id) + " has no Binding decoration";
            }

            if ((setIt->second == kBaseColorTextureSet) && (bindingIt->second == kBaseColorTextureBinding)) {
                if (bindless) {
                    if (!type->isArray || (type->arrayLength != kBindlessTextureCapacity)) {
                        return "base color sampled image at set " + std::to_string(kBaseColorTextureSet) + " binding " +
                               std::to_string(kBaseColorTextureBinding) + " must be array of " +
                               std::to_string(kBindlessTextureCapacity);
                    }
                } else if (type->isArray) {
                    return "per-texture base color sampled image at set " + std::to_string(kBaseColorTextureSet) +
                           " binding " + std::to_string(kBaseColorTextureBinding) + " must not be an array";
                }
                foundBaseColor = true;
            } else if ((setIt->second == kShadowParamsSet) && (bindingIt->second == kShadowMapBinding)) {
                foundShadowMap = true;
            } else if ((setIt->second == kPostProcessOutputSet) && (bindingIt->second == kPostProcessOutputBinding)) {
                if (type->isArray) {
                    return "post-process gain sampled image at set " + std::to_string(kPostProcessOutputSet) +
                           " binding " + std::to_string(kPostProcessOutputBinding) + " must not be an array";
                }
            } else if ((setIt->second == kIblSet) &&
                       ((bindingIt->second == kIblIrradianceBinding) || (bindingIt->second == kIblPrefilteredBinding) ||
                        (bindingIt->second == kIblBrdfLutBinding))) {
                if (type->isArray) {
                    return "IBL sampled image at set " + std::to_string(kIblSet) + " binding " +
                           std::to_string(bindingIt->second) + " must not be an array";
                }
                if (bindingIt->second == kIblIrradianceBinding) {
                    foundIblIrradiance = true;
                } else if (bindingIt->second == kIblPrefilteredBinding) {
                    foundIblPrefiltered = true;
                } else {
                    foundIblBrdfLut = true;
                }
            } else {
                return "unexpected sampled image at set " + std::to_string(setIt->second) + " binding " +
                       std::to_string(bindingIt->second);
            }
            continue;
        }

        if (isUniform && (type != nullptr) && (setIt != module.descriptorSets.end()) &&
            (bindingIt != module.bindings.end())) {
            if ((setIt->second == kBaseColorTextureSet) && (bindingIt->second == kMaterialBufferBinding)) {
                if (!bindless) {
                    return "material uniform buffer (set " + std::to_string(kBaseColorTextureSet) + ", binding " +
                           std::to_string(kMaterialBufferBinding) + ") must not exist in per-texture mode";
                }
                if (type->sizeBytes != kMaterialBufferSize) {
                    return "material buffer size is " + std::to_string(type->sizeBytes) + " bytes, expected " +
                           std::to_string(kMaterialBufferSize);
                }
                foundMaterialBuffer = true;
            } else if ((setIt->second == kShadowParamsSet) && (bindingIt->second == kShadowParamsBinding)) {
                if (type->sizeBytes != kShadowParamsSize) {
                    return "shadow params buffer size is " + std::to_string(type->sizeBytes) + " bytes, expected " +
                           std::to_string(kShadowParamsSize);
                }
                foundShadowParams = true;
            }
        }
    }

    if (!foundBaseColor) {
        return (bindless ? "base color sampled image array (set " : "base color sampled image (set ") +
               std::to_string(kBaseColorTextureSet) + ", binding " + std::to_string(kBaseColorTextureBinding) +
               ") not found";
    }
    if (bindless && !indirect && !foundMaterialBuffer) {
        return "material uniform buffer (set " + std::to_string(kBaseColorTextureSet) + ", binding " +
               std::to_string(kMaterialBufferBinding) + ") not found";
    }
    if (!foundShadowParams) {
        return "shadow params uniform buffer (set " + std::to_string(kShadowParamsSet) + ", binding " +
               std::to_string(kShadowParamsBinding) + ") not found";
    }
    if (!foundShadowMap) {
        return "shadow map sampler (set " + std::to_string(kShadowParamsSet) + ", binding " +
               std::to_string(kShadowMapBinding) + ") not found";
    }
    if (ibl) {
        if (!foundIblIrradiance || !foundIblPrefiltered || !foundIblBrdfLut) {
            return "IBL sampled images (set " + std::to_string(kIblSet) + ", bindings 0/1/2) not found";
        }
    }

    return std::nullopt;
}

} // namespace nxt::renderer
