#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <nxt/assets/dataset/data_parameter.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nxt::assets::dataset {

namespace {

constexpr std::array<std::string_view, 7> kTransferPresetOptions{
    "texel", "blue-red", "blackbody", "grayscale", "bone", "soft-tissue", "air",
};

constexpr std::array<std::string_view, 4> kColormapOptions{
    "blue-red",
    "blackbody",
    "grayscale",
    "viridis",
};

constexpr std::array<std::string_view, 3> kSamplingQualityOptions{
    "low",
    "medium",
    "high",
};

[[nodiscard]]
std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) {
        text.remove_prefix(1u);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t') || (text.back() == '\r'))) {
        text.remove_suffix(1u);
    }
    return text;
}

[[nodiscard]]
std::vector<std::string_view> split(std::string_view text, char delimiter) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find(delimiter, start);
        if (end == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, end - start));
        start = end + 1u;
    }
    return parts;
}

[[nodiscard]]
DataParameterError errorFor(DataParameterErrorCode code, const DataParameterDescriptor& descriptor) {
    return DataParameterError{.code = code, .id = descriptor.id, .key = std::string{descriptor.key}};
}

[[nodiscard]]
bool isFinite(double value) noexcept {
    return std::isfinite(value);
}

[[nodiscard]]
DataParameterDescriptor makeDescriptor(DataParameterId id, std::string_view key, std::string_view labelKey,
                                       std::string_view description, DataParameterType type,
                                       DataParameterApplyClass applyClass, std::string_view unit,
                                       DataParameterRange range, std::span<const std::string_view> options,
                                       DataParameterValue defaultValue) {
    return DataParameterDescriptor{
        .id = id,
        .key = key,
        .labelKey = labelKey,
        .description = description,
        .type = type,
        .applyClass = applyClass,
        .unit = unit,
        .range = range,
        .options = options,
        .defaultValue = std::move(defaultValue),
    };
}

[[nodiscard]]
std::vector<DataParameterDescriptor> makeDescriptors() {
    std::vector<DataParameterDescriptor> descriptors;
    descriptors.reserve(kDataParameterCount);

    const auto unbounded = DataParameterRange{};
    const auto range = [](double minValue, double maxValue) {
        return DataParameterRange{.bounded = true, .minValue = minValue, .maxValue = maxValue};
    };

    descriptors.push_back(makeDescriptor(
        DataParameterId::NormalizationMin, "nxt.data.normalization.min", "dataset.param.normalizationMin",
        "Lower bound of the scalar normalization range.", DataParameterType::Float, DataParameterApplyClass::Live,
        "", unbounded, {}, double{0.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::NormalizationMax, "nxt.data.normalization.max", "dataset.param.normalizationMax",
        "Upper bound of the scalar normalization range.", DataParameterType::Float, DataParameterApplyClass::Live,
        "", unbounded, {}, double{1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::NormalizationClamp, "nxt.data.normalization.clamp", "dataset.param.normalizationClamp",
        "Clamp out-of-range scalar values before transfer-function lookup.", DataParameterType::Bool,
        DataParameterApplyClass::Live, "", unbounded, {}, bool{true}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::NormalizationGamma, "nxt.data.normalization.gamma", "dataset.param.normalizationGamma",
        "Gamma applied after normalization.", DataParameterType::Float, DataParameterApplyClass::Live, "",
        range(0.1, 8.0), {}, double{1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::TransferFunctionPreset, "nxt.tf.preset", "dataset.param.transferFunctionPreset",
        "Transfer-function preset reference.", DataParameterType::Enum, DataParameterApplyClass::Live, "",
        unbounded, kTransferPresetOptions, std::string{"blue-red"}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::ColormapPreset, "nxt.tf.colormap", "dataset.param.colormapPreset",
        "Colormap reference used by the transfer function.", DataParameterType::Enum, DataParameterApplyClass::Live,
        "", unbounded, kColormapOptions, std::string{"blue-red"}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::VolumeSize, "nxt.volume.resolution", "dataset.param.volumeResolution",
        "Cube volume texture resolution per axis.", DataParameterType::Int, DataParameterApplyClass::Rebuild,
        "voxels", range(8.0, 128.0), {}, std::int64_t{32}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::RayMarchSteps, "nxt.volume.rayMarchSteps", "dataset.param.rayMarchSteps",
        "Per-pixel ray marching sample count.", DataParameterType::Int, DataParameterApplyClass::Live, "steps",
        range(8.0, 512.0), {}, std::int64_t{64}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::RayMarchMaxDistance, "nxt.volume.rayMarchMaxDistance", "dataset.param.rayMarchMaxDistance",
        "Maximum traversed fraction of the ray-box interval.", DataParameterType::Float,
        DataParameterApplyClass::Live, "fraction", range(0.01, 1.0), {}, double{1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::DensityScale, "nxt.volume.densityScale", "dataset.param.densityScale",
        "Multiplier applied to normalized density before transfer-function lookup.", DataParameterType::Float,
        DataParameterApplyClass::Live, "", range(0.0, 8.0), {}, double{1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::Absorption, "nxt.volume.absorption", "dataset.param.absorption",
        "Absorption multiplier for volume compositing.", DataParameterType::Float,
        DataParameterApplyClass::Live, "", range(0.0, 8.0), {}, double{1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::Scattering, "nxt.volume.scattering", "dataset.param.scattering",
        "Scattering multiplier for volume color contribution.", DataParameterType::Float,
        DataParameterApplyClass::Live, "", range(0.0, 8.0), {}, double{1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::ClippingEnabled, "nxt.volume.clipping.enabled", "dataset.param.clippingEnabled",
        "Enable plane/box clipping of volume samples.", DataParameterType::Bool,
        DataParameterApplyClass::Live, "", unbounded, {}, bool{false}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::ClippingPlaneNormal, "nxt.volume.clipping.planeNormal",
        "dataset.param.clippingPlaneNormal", "World-space clipping plane normal (non-zero).",
        DataParameterType::Float3, DataParameterApplyClass::Live, "", unbounded, {},
        DataParameterVec3{0.0, 0.0, 1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::ClippingPlaneDistance, "nxt.volume.clipping.planeDistance",
        "dataset.param.clippingPlaneDistance", "World-space clipping plane offset.", DataParameterType::Float,
        DataParameterApplyClass::Live, "", range(-16.0, 16.0), {}, double{0.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::ClippingBoxMin, "nxt.volume.clipping.boxMin", "dataset.param.clippingBoxMin",
        "World-space clipping box minimum corner.", DataParameterType::Float3,
        DataParameterApplyClass::Live, "", range(-16.0, 16.0), {}, DataParameterVec3{-1.0, -1.0, -1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::ClippingBoxMax, "nxt.volume.clipping.boxMax", "dataset.param.clippingBoxMax",
        "World-space clipping box maximum corner.", DataParameterType::Float3,
        DataParameterApplyClass::Live, "", range(-16.0, 16.0), {}, DataParameterVec3{1.0, 1.0, 1.0}));
    descriptors.push_back(makeDescriptor(
        DataParameterId::SamplingQuality, "nxt.volume.samplingQuality", "dataset.param.samplingQuality",
        "Volume sampling quality preset reference.", DataParameterType::Enum,
        DataParameterApplyClass::Live, "", unbounded, kSamplingQualityOptions, std::string{"medium"}));

    return descriptors;
}

[[nodiscard]]
const std::vector<DataParameterDescriptor>& descriptorStorage() {
    static const std::vector<DataParameterDescriptor> descriptors = makeDescriptors();
    return descriptors;
}

[[nodiscard]]
DataParameterError makeInvalid(DataParameterErrorCode code, const DataParameterDescriptor& descriptor) {
    return errorFor(code, descriptor);
}

[[nodiscard]]
std::string formatDouble(double value) {
    char buffer[64]{};
    const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general,
                                         std::numeric_limits<double>::max_digits10);
    if (converted.ec != std::errc{}) {
        return "0";
    }
    return std::string(buffer, converted.ptr);
}

[[nodiscard]]
bool parseDoubleToken(std::string_view token, double& out) noexcept {
    token = trim(token);
    if (token.empty()) {
        return false;
    }
    double value = 0.0;
    const auto converted =
        std::from_chars(token.data(), token.data() + token.size(), value, std::chars_format::general);
    if ((converted.ec != std::errc{}) || (converted.ptr != (token.data() + token.size()))) {
        return false;
    }
    out = value;
    return true;
}

[[nodiscard]]
bool parseIntegerToken(std::string_view token, std::int64_t& out) noexcept {
    token = trim(token);
    if (token.empty()) {
        return false;
    }
    std::int64_t value = 0;
    const auto converted = std::from_chars(token.data(), token.data() + token.size(), value, 10);
    if ((converted.ec != std::errc{}) || (converted.ptr != (token.data() + token.size()))) {
        return false;
    }
    out = value;
    return true;
}

} // namespace

std::string_view DataParameterError::messageKey() const noexcept {
    return toString(code);
}

std::span<const DataParameterDescriptor> dataParameterDescriptors() noexcept {
    const std::vector<DataParameterDescriptor>& descriptors = descriptorStorage();
    return std::span<const DataParameterDescriptor>{descriptors.data(), descriptors.size()};
}

const DataParameterDescriptor* findDataParameterDescriptor(DataParameterId id) noexcept {
    const auto index = static_cast<std::size_t>(id);
    const std::vector<DataParameterDescriptor>& descriptors = descriptorStorage();
    if (index >= descriptors.size()) {
        return nullptr;
    }
    return &descriptors[index];
}

const DataParameterDescriptor* findDataParameterDescriptorByKey(std::string_view key) noexcept {
    for (const DataParameterDescriptor& descriptor : descriptorStorage()) {
        if (descriptor.key == key) {
            return &descriptor;
        }
    }
    return nullptr;
}

DataParameterValue defaultDataParameterValue(DataParameterId id) {
    const DataParameterDescriptor* descriptor = findDataParameterDescriptor(id);
    if (descriptor == nullptr) {
        return false;
    }
    return descriptor->defaultValue;
}

DataParameterError validateDataParameterValue(const DataParameterDescriptor& descriptor,
                                              const DataParameterValue& value) noexcept {
    if (descriptor.type == DataParameterType::Bool) {
        if (!std::holds_alternative<bool>(value)) {
            return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
        }
        return {};
    }

    if (descriptor.type == DataParameterType::Int) {
        const auto* integer = std::get_if<std::int64_t>(&value);
        if (integer == nullptr) {
            return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
        }
        if (descriptor.range.bounded &&
            ((static_cast<double>(*integer) < descriptor.range.minValue) ||
             (static_cast<double>(*integer) > descriptor.range.maxValue))) {
            return makeInvalid(DataParameterErrorCode::OutOfRange, descriptor);
        }
        return {};
    }

    if (descriptor.type == DataParameterType::Float) {
        const auto* number = std::get_if<double>(&value);
        if (number == nullptr) {
            return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
        }
        if (!isFinite(*number)) {
            return makeInvalid(DataParameterErrorCode::NonFiniteValue, descriptor);
        }
        if (descriptor.range.bounded &&
            ((*number < descriptor.range.minValue) || (*number > descriptor.range.maxValue))) {
            return makeInvalid(DataParameterErrorCode::OutOfRange, descriptor);
        }
        return {};
    }

    if (descriptor.type == DataParameterType::Float3) {
        const auto* vector = std::get_if<DataParameterVec3>(&value);
        if (vector == nullptr) {
            return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
        }
        for (const double component : *vector) {
            if (!isFinite(component)) {
                return makeInvalid(DataParameterErrorCode::NonFiniteValue, descriptor);
            }
            if (descriptor.range.bounded &&
                ((component < descriptor.range.minValue) || (component > descriptor.range.maxValue))) {
                return makeInvalid(DataParameterErrorCode::OutOfRange, descriptor);
            }
        }
        if (descriptor.id == DataParameterId::ClippingPlaneNormal) {
            const double lengthSquared = ((*vector)[0] * (*vector)[0]) + ((*vector)[1] * (*vector)[1]) +
                                         ((*vector)[2] * (*vector)[2]);
            if (!(lengthSquared > 1.0e-12)) {
                return makeInvalid(DataParameterErrorCode::InvalidVector, descriptor);
            }
        }
        return {};
    }

    if (descriptor.type == DataParameterType::Enum) {
        const auto* text = std::get_if<std::string>(&value);
        if (text == nullptr) {
            return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
        }
        for (const std::string_view option : descriptor.options) {
            if (*text == option) {
                return {};
            }
        }
        return makeInvalid(DataParameterErrorCode::InvalidEnum, descriptor);
    }

    return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
}

DataParameterError parseDataParameterValue(const DataParameterDescriptor& descriptor, std::string_view text,
                                           DataParameterValue& out) noexcept {
    text = trim(text);
    if (descriptor.type == DataParameterType::Bool) {
        if ((text == "on") || (text == "true") || (text == "1")) {
            out = true;
            return {};
        }
        if ((text == "off") || (text == "false") || (text == "0")) {
            out = false;
            return {};
        }
        return makeInvalid(DataParameterErrorCode::ParseError, descriptor);
    }

    if (descriptor.type == DataParameterType::Int) {
        std::int64_t value = 0;
        if (!parseIntegerToken(text, value)) {
            return makeInvalid(DataParameterErrorCode::ParseError, descriptor);
        }
        out = value;
        return validateDataParameterValue(descriptor, out);
    }

    if (descriptor.type == DataParameterType::Float) {
        double value = 0.0;
        if (!parseDoubleToken(text, value)) {
            return makeInvalid(DataParameterErrorCode::ParseError, descriptor);
        }
        out = value;
        return validateDataParameterValue(descriptor, out);
    }

    if (descriptor.type == DataParameterType::Float3) {
        const std::vector<std::string_view> parts = split(text, ',');
        if (parts.size() != 3u) {
            return makeInvalid(DataParameterErrorCode::ParseError, descriptor);
        }
        DataParameterVec3 vector{};
        for (std::size_t index = 0; index < parts.size(); ++index) {
            if (!parseDoubleToken(parts[index], vector[index])) {
                return makeInvalid(DataParameterErrorCode::ParseError, descriptor);
            }
        }
        out = vector;
        return validateDataParameterValue(descriptor, out);
    }

    if (descriptor.type == DataParameterType::Enum) {
        if (text.empty()) {
            return makeInvalid(DataParameterErrorCode::ParseError, descriptor);
        }
        out = std::string{text};
        return validateDataParameterValue(descriptor, out);
    }

    return makeInvalid(DataParameterErrorCode::TypeMismatch, descriptor);
}

std::string formatDataParameterValue(const DataParameterValue& value) {
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return *boolean ? "on" : "off";
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*integer);
    }
    if (const auto* number = std::get_if<double>(&value)) {
        return formatDouble(*number);
    }
    if (const auto* vector = std::get_if<DataParameterVec3>(&value)) {
        return formatDouble((*vector)[0]) + "," + formatDouble((*vector)[1]) + "," + formatDouble((*vector)[2]);
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return *text;
    }
    return {};
}

DataParameterState::DataParameterState() {
    reset();
}

void DataParameterState::reset() noexcept {
    for (const DataParameterDescriptor& descriptor : descriptorStorage()) {
        values_[static_cast<std::size_t>(descriptor.id)] = descriptor.defaultValue;
    }
}

DataParameterError DataParameterState::get(DataParameterId id, DataParameterValue& out) const noexcept {
    const DataParameterDescriptor* descriptor = findDataParameterDescriptor(id);
    if (descriptor == nullptr) {
        return DataParameterError{.code = DataParameterErrorCode::UnknownParameter, .id = id};
    }
    out = values_[static_cast<std::size_t>(id)];
    return {};
}

DataParameterError DataParameterState::getByKey(std::string_view key, DataParameterValue& out) const noexcept {
    const DataParameterDescriptor* descriptor = findDataParameterDescriptorByKey(key);
    if (descriptor == nullptr) {
        return DataParameterError{.code = DataParameterErrorCode::UnknownParameter,
                                  .id = DataParameterId::Count,
                                  .key = std::string{key}};
    }
    return get(descriptor->id, out);
}

const DataParameterValue& DataParameterState::value(DataParameterId id) const noexcept {
    const auto index = static_cast<std::size_t>(id);
    if (index >= kDataParameterCount) {
        return values_[0];
    }
    return values_[index];
}

DataParameterError DataParameterState::set(DataParameterId id, const DataParameterValue& value) {
    const DataParameterDescriptor* descriptor = findDataParameterDescriptor(id);
    if (descriptor == nullptr) {
        return DataParameterError{.code = DataParameterErrorCode::UnknownParameter, .id = id};
    }
    DataParameterError error = validateDataParameterValue(*descriptor, value);
    if (!error.ok()) {
        return error;
    }

    DataParameterState candidate = *this;
    candidate.values_[static_cast<std::size_t>(id)] = value;
    DataParameterError stateError = validateDataParameterState(candidate);
    if (!stateError.ok()) {
        return stateError;
    }
    *this = std::move(candidate);
    return {};
}

DataParameterError DataParameterState::setByKey(std::string_view key, const DataParameterValue& value) {
    const DataParameterDescriptor* descriptor = findDataParameterDescriptorByKey(key);
    if (descriptor == nullptr) {
        return DataParameterError{.code = DataParameterErrorCode::UnknownParameter,
                                  .id = DataParameterId::Count,
                                  .key = std::string{key}};
    }
    return set(descriptor->id, value);
}

DataParameterError validateDataParameterState(const DataParameterState& state) noexcept {
    for (const DataParameterDescriptor& descriptor : descriptorStorage()) {
        DataParameterError error =
            validateDataParameterValue(descriptor, state.value(descriptor.id));
        if (!error.ok()) {
            return error;
        }
    }

    const DataParameterDescriptor* minDescriptor =
        findDataParameterDescriptor(DataParameterId::NormalizationMin);
    const DataParameterDescriptor* maxDescriptor =
        findDataParameterDescriptor(DataParameterId::NormalizationMax);
    const DataParameterValue& minValue = state.value(DataParameterId::NormalizationMin);
    const DataParameterValue& maxValue = state.value(DataParameterId::NormalizationMax);
    const auto* minNumber = std::get_if<double>(&minValue);
    const auto* maxNumber = std::get_if<double>(&maxValue);
    if ((minDescriptor != nullptr) && (maxDescriptor != nullptr) && (minNumber != nullptr) &&
        (maxNumber != nullptr) && !(*maxNumber > *minNumber)) {
        return errorFor(DataParameterErrorCode::InvalidRange, *maxDescriptor);
    }

    const DataParameterValue& boxMinValue = state.value(DataParameterId::ClippingBoxMin);
    const DataParameterValue& boxMaxValue = state.value(DataParameterId::ClippingBoxMax);
    const auto* boxMin = std::get_if<DataParameterVec3>(&boxMinValue);
    const auto* boxMax = std::get_if<DataParameterVec3>(&boxMaxValue);
    if ((boxMin != nullptr) && (boxMax != nullptr)) {
        for (std::size_t index = 0; index < 3u; ++index) {
            if ((*boxMin)[index] > (*boxMax)[index]) {
                const DataParameterDescriptor* maxBoxDescriptor =
                    findDataParameterDescriptor(DataParameterId::ClippingBoxMax);
                return errorFor(DataParameterErrorCode::InvalidBox, *maxBoxDescriptor);
            }
        }
    }

    return {};
}

std::string serializeDataParameterState(const DataParameterState& state) {
    std::string text{"nxt-data-parameters 1\n"};
    for (const DataParameterDescriptor& descriptor : descriptorStorage()) {
        text += descriptor.key;
        text.push_back('=');
        text += formatDataParameterValue(state.value(descriptor.id));
        text.push_back('\n');
    }
    return text;
}

std::string formatDataParameterStateInline(const DataParameterState& state) {
    std::string text;
    for (const DataParameterDescriptor& descriptor : descriptorStorage()) {
        if (!text.empty()) {
            text.push_back(' ');
        }
        text += descriptor.key;
        text.push_back('=');
        text += formatDataParameterValue(state.value(descriptor.id));
    }
    return text;
}

DataParameterParseResult parseDataParameterState(std::string_view text) {
    DataParameterParseResult result{};
    const std::vector<std::string_view> lines = split(text, '\n');
    if (lines.empty()) {
        result.error = DataParameterError{.code = DataParameterErrorCode::ParseError};
        return result;
    }

    const std::string_view header = trim(lines[0]);
    if (header != "nxt-data-parameters 1") {
        if (header.starts_with("nxt-data-parameters ")) {
            result.error = DataParameterError{.code = DataParameterErrorCode::VersionMismatch};
        } else {
            result.error = DataParameterError{.code = DataParameterErrorCode::ParseError};
        }
        return result;
    }

    std::array<bool, kDataParameterCount> seen{};
    for (std::size_t lineIndex = 1u; lineIndex < lines.size(); ++lineIndex) {
        const std::string_view line = trim(lines[lineIndex]);
        if (line.empty()) {
            continue;
        }
        const std::size_t equals = line.find('=');
        if ((equals == std::string_view::npos) || (equals == 0u)) {
            result.error = DataParameterError{.code = DataParameterErrorCode::ParseError,
                                              .key = std::string{line}};
            return result;
        }
        const std::string_view key = trim(line.substr(0u, equals));
        const std::string_view valueText = trim(line.substr(equals + 1u));
        const DataParameterDescriptor* descriptor = findDataParameterDescriptorByKey(key);
        if (descriptor == nullptr) {
            result.error = DataParameterError{.code = DataParameterErrorCode::UnknownParameter,
                                              .id = DataParameterId::Count,
                                              .key = std::string{key}};
            return result;
        }
        const auto index = static_cast<std::size_t>(descriptor->id);
        if (seen[index]) {
            result.error = DataParameterError{.code = DataParameterErrorCode::ParseError,
                                              .id = descriptor->id,
                                              .key = std::string{key}};
            return result;
        }
        DataParameterValue value{};
        DataParameterError parseError = parseDataParameterValue(*descriptor, valueText, value);
        if (!parseError.ok()) {
            result.error = std::move(parseError);
            return result;
        }
        result.state.values_[index] = std::move(value);
        seen[index] = true;
    }

    for (std::size_t index = 0; index < kDataParameterCount; ++index) {
        if (!seen[index]) {
            const DataParameterDescriptor* descriptor =
                findDataParameterDescriptor(static_cast<DataParameterId>(index));
            result.error = errorFor(DataParameterErrorCode::ParseError, *descriptor);
            return result;
        }
    }

    result.error = validateDataParameterState(result.state);
    return result;
}

DataParameterProvider::DataParameterProvider(DataParameterState state, ApplyCallback callback)
    : state_(std::move(state)), callback_(std::move(callback)) {}

DataParameterError DataParameterProvider::read(DataParameterId id, DataParameterValue& out) const noexcept {
    return state_.get(id, out);
}

DataParameterError DataParameterProvider::readByKey(std::string_view key, DataParameterValue& out) const noexcept {
    return state_.getByKey(key, out);
}

DataParameterError DataParameterProvider::write(DataParameterId id, const DataParameterValue& value) {
    DataParameterState candidate = state_;
    DataParameterError error = candidate.set(id, value);
    if (!error.ok()) {
        return error;
    }
    if (callback_) {
        const DataParameterError applyError = callback_(id, candidate.value(id));
        if (!applyError.ok()) {
            return applyError;
        }
    }
    state_ = std::move(candidate);
    return {};
}

DataParameterError DataParameterProvider::writeByKey(std::string_view key, const DataParameterValue& value) {
    const DataParameterDescriptor* descriptor = findDataParameterDescriptorByKey(key);
    if (descriptor == nullptr) {
        return DataParameterError{.code = DataParameterErrorCode::UnknownParameter,
                                  .id = DataParameterId::Count,
                                  .key = std::string{key}};
    }
    return write(descriptor->id, value);
}

DataParameterError DataParameterProvider::sync(DataParameterId id, const DataParameterValue& value) {
    return state_.set(id, value);
}

} // namespace nxt::assets::dataset
