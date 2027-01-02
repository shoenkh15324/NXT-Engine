#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <nxt/assets/dataset/dataset_reference.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace nxt::assets::dataset {

namespace {

[[nodiscard]]
std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t') || (text.front() == '\r'))) {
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
bool parseDouble(std::string_view text, double& out) noexcept {
    text = trim(text);
    if (text.empty()) {
        return false;
    }
    double value = 0.0;
    const auto converted =
        std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::general);
    if ((converted.ec != std::errc{}) || (converted.ptr != (text.data() + text.size())) || !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

[[nodiscard]]
bool parseUint32(std::string_view text, std::uint32_t& out) noexcept {
    text = trim(text);
    if (text.empty()) {
        return false;
    }
    std::uint32_t value = 0;
    const auto converted = std::from_chars(text.data(), text.data() + text.size(), value, 10);
    if ((converted.ec != std::errc{}) || (converted.ptr != (text.data() + text.size()))) {
        return false;
    }
    out = value;
    return true;
}

[[nodiscard]]
bool parseUint64(std::string_view text, std::uint64_t& out) noexcept {
    text = trim(text);
    if (text.empty()) {
        return false;
    }
    std::uint64_t value = 0;
    const auto converted = std::from_chars(text.data(), text.data() + text.size(), value, 10);
    if ((converted.ec != std::errc{}) || (converted.ptr != (text.data() + text.size()))) {
        return false;
    }
    out = value;
    return true;
}

[[nodiscard]]
std::string formatDouble(double value) {
    char buffer[64]{};
    const auto converted =
        std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 9);
    if (converted.ec != std::errc{}) {
        return "0";
    }
    return std::string(buffer, converted.ptr);
}

[[nodiscard]]
std::optional<DatasetFormat> formatFromName(std::string_view text) noexcept {
    if (text == "raw3") {
        return DatasetFormat::Raw3;
    }
    if (text == "csv") {
        return DatasetFormat::Csv;
    }
    return std::nullopt;
}

[[nodiscard]]
std::optional<DatasetScalarType> scalarTypeFromName(std::string_view text) noexcept {
    if (text == "uint8") {
        return DatasetScalarType::UInt8;
    }
    if (text == "uint16") {
        return DatasetScalarType::UInt16;
    }
    if (text == "int16") {
        return DatasetScalarType::Int16;
    }
    if (text == "float32") {
        return DatasetScalarType::Float32;
    }
    return std::nullopt;
}

[[nodiscard]]
std::optional<DatasetAxisOrder> axisOrderFromName(std::string_view text) noexcept {
    if (text == "xyz") {
        return DatasetAxisOrder::Xyz;
    }
    return std::nullopt;
}

[[nodiscard]]
std::optional<DatasetCoordinateSystem> coordinateSystemFromName(std::string_view text) noexcept {
    if (text == "right-handed-y-up") {
        return DatasetCoordinateSystem::RightHandedYUp;
    }
    return std::nullopt;
}

[[nodiscard]]
std::vector<std::pair<std::string_view, std::string_view>> keyValueLines(std::string_view text,
                                                                         DatasetReferenceError& error,
                                                                         std::string_view expectedHeader) {
    const std::vector<std::string_view> lines = split(text, '\n');
    if (lines.empty()) {
        error = DatasetReferenceError{.code = DatasetReferenceErrorCode::ParseError};
        return {};
    }
    const std::string_view header = trim(lines[0]);
    if (header != expectedHeader) {
        error = DatasetReferenceError{.code = header.starts_with("nxt-") ? DatasetReferenceErrorCode::VersionMismatch
                                                                        : DatasetReferenceErrorCode::ParseError};
        return {};
    }

    std::vector<std::pair<std::string_view, std::string_view>> result;
    for (std::size_t index = 1u; index < lines.size(); ++index) {
        const std::string_view line = trim(lines[index]);
        if (line.empty()) {
            continue;
        }
        const std::size_t equals = line.find('=');
        if ((equals == std::string_view::npos) || (equals == 0u)) {
            error = DatasetReferenceError{.code = DatasetReferenceErrorCode::ParseError,
                                          .key = std::string{line}};
            return {};
        }
        result.emplace_back(trim(line.substr(0u, equals)), trim(line.substr(equals + 1u)));
    }
    return result;
}

} // namespace

std::string_view DatasetReferenceError::messageKey() const noexcept {
    return toString(code);
}

DatasetMetadataSummary summarizeDatasetMetadata(const DatasetMetadata& metadata) {
    return DatasetMetadataSummary{
        .format = metadata.format,
        .dims = metadata.dims,
        .scalarType = metadata.scalarType,
        .channels = metadata.channels,
        .valueMin = metadata.valueMin,
        .valueMax = metadata.valueMax,
        .voxelSpacing = metadata.voxelSpacing,
        .unit = metadata.unit,
        .axisOrder = metadata.axisOrder,
        .coordinateSystem = metadata.coordinateSystem,
        .recommendedTransfer = metadata.recommendedTransfer,
        .formatVersion = metadata.formatVersion,
        .fileBytes = metadata.fileBytes,
        .contentHash = metadata.contentHash,
    };
}

DatasetReference makeDatasetReference(const DatasetMetadata& metadata) {
    return DatasetReference{
        .schemaVersion = 1u,
        .path = metadata.sourcePath.generic_string(),
        .contentHash = metadata.contentHash,
        .summary = summarizeDatasetMetadata(metadata),
    };
}

bool datasetReferenceMatches(const DatasetReference& reference, const DatasetMetadata& metadata) noexcept {
    if (reference.contentHash != metadata.contentHash) {
        return false;
    }
    const DatasetMetadataSummary summary = summarizeDatasetMetadata(metadata);
    return (reference.summary == summary);
}

std::optional<PresetSource> presetSourceFromName(std::string_view name) noexcept {
    if (name == "builtin") {
        return PresetSource::Builtin;
    }
    if (name == "user") {
        return PresetSource::User;
    }
    if (name == "project") {
        return PresetSource::Project;
    }
    return std::nullopt;
}

PresetReference makePresetReference(std::string key, PresetSource source, const DataParameterState& parameters) {
    return PresetReference{
        .schemaVersion = 1u,
        .key = std::move(key),
        .source = source,
        .parametersHash = hashText(serializeDataParameterState(parameters)),
    };
}

std::uint64_t hashText(std::string_view text) noexcept {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const char byte : text) {
        hash ^= static_cast<std::uint8_t>(byte);
        hash *= 0x100000001B3ULL;
    }
    return hash;
}

std::string serializeDatasetReference(const DatasetReference& reference) {
    std::string text{"nxt-dataset-ref 1\n"};
    const auto append = [&text](std::string_view key, const std::string& value) {
        text += key;
        text.push_back('=');
        text += value;
        text.push_back('\n');
    };

    append("path", reference.path);
    append("hash", std::to_string(reference.contentHash));
    append("format", std::string{toString(reference.summary.format)});
    append("dims", std::to_string(reference.summary.dims[0]) + "," +
                        std::to_string(reference.summary.dims[1]) + "," +
                        std::to_string(reference.summary.dims[2]));
    append("scalar", std::string{toString(reference.summary.scalarType)});
    append("channels", std::to_string(reference.summary.channels));
    append("valueMin", formatDouble(reference.summary.valueMin));
    append("valueMax", formatDouble(reference.summary.valueMax));
    append("spacing", formatDouble(reference.summary.voxelSpacing[0]) + "," +
                          formatDouble(reference.summary.voxelSpacing[1]) + "," +
                          formatDouble(reference.summary.voxelSpacing[2]));
    append("unit", reference.summary.unit);
    append("axes", std::string{toString(reference.summary.axisOrder)});
    append("coordinateSystem", std::string{toString(reference.summary.coordinateSystem)});
    append("transfer", reference.summary.recommendedTransfer);
    append("formatVersion", std::to_string(reference.summary.formatVersion));
    append("fileBytes", std::to_string(reference.summary.fileBytes));
    return text;
}

DatasetReferenceParseResult parseDatasetReference(std::string_view text) {
    DatasetReferenceParseResult result{};
    DatasetReferenceError parseError{};
    const auto entries = keyValueLines(text, parseError, "nxt-dataset-ref 1");
    if (!parseError.ok()) {
        result.error = std::move(parseError);
        return result;
    }

    struct Fields {
        bool path = false;
        bool hash = false;
        bool format = false;
        bool dims = false;
        bool scalar = false;
        bool channels = false;
        bool valueMin = false;
        bool valueMax = false;
        bool spacing = false;
        bool unit = false;
        bool axes = false;
        bool coordinateSystem = false;
        bool transfer = false;
        bool formatVersion = false;
        bool fileBytes = false;
    } seen{};

    for (const auto& [key, value] : entries) {
        if (key == "path") {
            if (seen.path || value.empty()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.path = std::string{value};
            seen.path = true;
        } else if (key == "hash") {
            if (seen.hash || !parseUint64(value, result.reference.contentHash)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            seen.hash = true;
        } else if (key == "format") {
            const std::optional<DatasetFormat> parsed = formatFromName(value);
            if (seen.format || !parsed.has_value()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.format = *parsed;
            seen.format = true;
        } else if (key == "dims") {
            const std::vector<std::string_view> parts = split(value, ',');
            if (seen.dims || (parts.size() != 3u) ||
                !parseUint32(parts[0], result.reference.summary.dims[0]) ||
                !parseUint32(parts[1], result.reference.summary.dims[1]) ||
                !parseUint32(parts[2], result.reference.summary.dims[2])) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            seen.dims = true;
        } else if (key == "scalar") {
            const std::optional<DatasetScalarType> parsed = scalarTypeFromName(value);
            if (seen.scalar || !parsed.has_value()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.scalarType = *parsed;
            seen.scalar = true;
        } else if (key == "channels") {
            if (seen.channels || !parseUint32(value, result.reference.summary.channels)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            seen.channels = true;
        } else if (key == "valueMin") {
            double parsed = 0.0;
            if (seen.valueMin || !parseDouble(value, parsed)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.valueMin = static_cast<float>(parsed);
            seen.valueMin = true;
        } else if (key == "valueMax") {
            double parsed = 0.0;
            if (seen.valueMax || !parseDouble(value, parsed)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.valueMax = static_cast<float>(parsed);
            seen.valueMax = true;
        } else if (key == "spacing") {
            const std::vector<std::string_view> parts = split(value, ',');
            double parsed[3]{};
            if (seen.spacing || (parts.size() != 3u) || !parseDouble(parts[0], parsed[0]) ||
                !parseDouble(parts[1], parsed[1]) || !parseDouble(parts[2], parsed[2])) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            for (std::size_t index = 0; index < 3u; ++index) {
                result.reference.summary.voxelSpacing[index] = static_cast<float>(parsed[index]);
            }
            seen.spacing = true;
        } else if (key == "unit") {
            if (seen.unit) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.unit = std::string{value};
            seen.unit = true;
        } else if (key == "axes") {
            const std::optional<DatasetAxisOrder> parsed = axisOrderFromName(value);
            if (seen.axes || !parsed.has_value()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.axisOrder = *parsed;
            seen.axes = true;
        } else if (key == "coordinateSystem") {
            const std::optional<DatasetCoordinateSystem> parsed = coordinateSystemFromName(value);
            if (seen.coordinateSystem || !parsed.has_value()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.coordinateSystem = *parsed;
            seen.coordinateSystem = true;
        } else if (key == "transfer") {
            if (seen.transfer || value.empty()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.summary.recommendedTransfer = std::string{value};
            seen.transfer = true;
        } else if (key == "formatVersion") {
            if (seen.formatVersion || !parseUint32(value, result.reference.summary.formatVersion)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            seen.formatVersion = true;
        } else if (key == "fileBytes") {
            if (seen.fileBytes || !parseUint64(value, result.reference.summary.fileBytes)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            seen.fileBytes = true;
        } else {
            result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                 .key = std::string{key}};
            return result;
        }
    }

    if (!seen.path || !seen.hash || !seen.format || !seen.dims || !seen.scalar || !seen.channels ||
        !seen.valueMin || !seen.valueMax || !seen.spacing || !seen.unit || !seen.axes ||
        !seen.coordinateSystem || !seen.transfer || !seen.formatVersion || !seen.fileBytes) {
        result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::MissingField};
        return result;
    }
    result.reference.schemaVersion = 1u;
    return result;
}

std::string serializePresetReference(const PresetReference& reference) {
    std::string text{"nxt-preset-ref 1\n"};
    text += "key=" + reference.key + "\n";
    text += "source=" + std::string{toString(reference.source)} + "\n";
    text += "parametersHash=" + std::to_string(reference.parametersHash) + "\n";
    return text;
}

PresetReferenceParseResult parsePresetReference(std::string_view text) {
    PresetReferenceParseResult result{};
    DatasetReferenceError parseError{};
    const auto entries = keyValueLines(text, parseError, "nxt-preset-ref 1");
    if (!parseError.ok()) {
        result.error = std::move(parseError);
        return result;
    }

    bool seenKey = false;
    bool seenSource = false;
    bool seenHash = false;
    for (const auto& [key, value] : entries) {
        if (key == "key") {
            if (seenKey || value.empty()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.key = std::string{value};
            seenKey = true;
        } else if (key == "source") {
            const std::optional<PresetSource> parsed = presetSourceFromName(value);
            if (seenSource || !parsed.has_value()) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            result.reference.source = *parsed;
            seenSource = true;
        } else if (key == "parametersHash") {
            if (seenHash || !parseUint64(value, result.reference.parametersHash)) {
                result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                     .key = std::string{key}};
                return result;
            }
            seenHash = true;
        } else {
            result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::InvalidField,
                                                 .key = std::string{key}};
            return result;
        }
    }
    if (!seenKey || !seenSource || !seenHash) {
        result.error = DatasetReferenceError{.code = DatasetReferenceErrorCode::MissingField};
        return result;
    }
    result.reference.schemaVersion = 1u;
    return result;
}

} // namespace nxt::assets::dataset
