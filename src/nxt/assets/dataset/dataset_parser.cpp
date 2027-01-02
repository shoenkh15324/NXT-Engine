#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <nxt/assets/dataset/dataset_parser.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace nxt::assets::dataset {

namespace {

constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ull;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ull;

std::uint64_t fnv1a64(std::span<const std::byte> bytes) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const std::byte value : bytes) {
        hash ^= static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(value));
        hash *= kFnvPrime;
    }
    return hash;
}

std::string lowerAscii(std::string text) {
    for (char& character : text) {
        character = detail::lowerAsciiChar(character);
    }
    return text;
}

constexpr bool isTrimmedSpace(char character) noexcept {
    return (character == ' ') || (character == '\t') || (character == '\r');
}

std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && isTrimmedSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isTrimmedSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool parseUnsignedToken(std::string_view token, std::uint32_t& out) noexcept {
    if (token.empty()) {
        return false;
    }
    const char* begin = token.data();
    const char* end = begin + token.size();
    std::uint32_t parsed = 0;
    const auto [ptr, error] = std::from_chars(begin, end, parsed);
    if ((error != std::errc{}) || (ptr != end)) {
        return false;
    }
    out = parsed;
    return true;
}

enum class ValueParseStatus : std::uint8_t {
    Ok = 0,
    Malformed,
    NonFinite
};

ValueParseStatus parseFloatToken(std::string_view token, float& out) noexcept {
    if (token.empty()) {
        return ValueParseStatus::Malformed;
    }
    const char* begin = token.data();
    const char* end = begin + token.size();
    float parsed = 0.0f;
    const auto [ptr, error] = std::from_chars(begin, end, parsed);
    if (error == std::errc::result_out_of_range) {
        return ValueParseStatus::NonFinite;
    }
    if ((error != std::errc{}) || (ptr != end)) {
        return ValueParseStatus::Malformed;
    }
    if (!std::isfinite(parsed)) {
        return ValueParseStatus::NonFinite;
    }
    out = parsed;
    return ValueParseStatus::Ok;
}

bool isPrintableToken(std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    for (const char character : text) {
        const unsigned char value = static_cast<unsigned char>(character);
        if ((value < 0x21u) || (value > 0x7Eu)) {
            return false;
        }
    }
    return true;
}

bool isTransferName(std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    for (const char character : text) {
        const bool allowed = ((character >= 'a') && (character <= 'z')) || ((character >= '0') && (character <= '9')) ||
                             (character == '-');
        if (!allowed) {
            return false;
        }
    }
    return true;
}

std::optional<DatasetFormat> parseFormatToken(std::string_view token) noexcept {
    if (token == "raw3") {
        return DatasetFormat::Raw3;
    }
    if (token == "csv") {
        return DatasetFormat::Csv;
    }
    return std::nullopt;
}

std::optional<DatasetScalarType> parseScalarToken(std::string_view token) noexcept {
    if (token == "uint8") {
        return DatasetScalarType::UInt8;
    }
    if (token == "uint16") {
        return DatasetScalarType::UInt16;
    }
    if (token == "int16") {
        return DatasetScalarType::Int16;
    }
    if (token == "float32") {
        return DatasetScalarType::Float32;
    }
    return std::nullopt;
}

std::optional<std::array<std::uint32_t, 3>> parseDimToken(std::string_view value) noexcept {
    std::array<std::uint32_t, 3> dims{};
    std::size_t start = 0;
    for (std::size_t index = 0; index < dims.size(); ++index) {
        const std::size_t comma = value.find(',', start);
        const bool last = (index == (dims.size() - 1));
        if (last != (comma == std::string_view::npos)) {
            return std::nullopt;
        }
        const std::size_t end = last ? value.size() : comma;
        const std::string_view token = trim(value.substr(start, end - start));
        if (!parseUnsignedToken(token, dims[index])) {
            return std::nullopt;
        }
        start = last ? value.size() : (comma + 1);
    }
    return dims;
}

std::optional<std::array<float, 3>> parseSpacingToken(std::string_view value) noexcept {
    std::array<float, 3> spacing{};
    std::size_t start = 0;
    for (std::size_t index = 0; index < spacing.size(); ++index) {
        const std::size_t comma = value.find(',', start);
        const bool last = (index == (spacing.size() - 1));
        if (last != (comma == std::string_view::npos)) {
            return std::nullopt;
        }
        const std::size_t end = last ? value.size() : comma;
        const std::string_view token = trim(value.substr(start, end - start));
        const ValueParseStatus status = parseFloatToken(token, spacing[index]);
        if ((status != ValueParseStatus::Ok) || !(spacing[index] > 0.0f)) {
            return std::nullopt;
        }
        start = last ? value.size() : (comma + 1);
    }
    return spacing;
}

bool scalarRangeContains(DatasetScalarType scalar, std::int64_t value) noexcept {
    switch (scalar) {
        case DatasetScalarType::UInt8:
            return (value >= 0) && (value <= 255);
        case DatasetScalarType::UInt16:
            return (value >= 0) && (value <= 65535);
        case DatasetScalarType::Int16:
            return (value >= -32768) && (value <= 32767);
        default:
            return false;
    }
}

enum class CsvValueStatus : std::uint8_t {
    Ok = 0,
    Malformed,
    NonFinite
};

CsvValueStatus parseCsvValue(std::string_view token, DatasetScalarType scalar, float& out) noexcept {
    if (token.empty()) {
        return CsvValueStatus::Malformed;
    }
    switch (scalar) {
        case DatasetScalarType::Float32: {
            const ValueParseStatus status = parseFloatToken(token, out);
            if (status == ValueParseStatus::Ok) {
                return CsvValueStatus::Ok;
            }
            return (status == ValueParseStatus::NonFinite) ? CsvValueStatus::NonFinite : CsvValueStatus::Malformed;
        }
        case DatasetScalarType::UInt8:
        case DatasetScalarType::UInt16:
        case DatasetScalarType::Int16: {
            std::int64_t parsed = 0;
            const char* begin = token.data();
            const char* end = begin + token.size();
            const auto [ptr, error] = std::from_chars(begin, end, parsed);
            if ((error != std::errc{}) || (ptr != end) || !scalarRangeContains(scalar, parsed)) {
                return CsvValueStatus::Malformed;
            }
            out = static_cast<float>(parsed);
            return CsvValueStatus::Ok;
        }
        case DatasetScalarType::Count:
            break;
    }
    return CsvValueStatus::Malformed;
}

struct HeaderParseResult {
    DatasetErrorCode error{DatasetErrorCode::None};
    std::string detail{};
    DatasetFormat format{DatasetFormat::Raw3};
    bool hasFormat{false};
    std::array<std::uint32_t, 3> dims{1u, 1u, 1u};
    bool hasDims{false};
    DatasetScalarType scalar{DatasetScalarType::UInt8};
    bool hasScalar{false};
    std::array<float, 3> spacing{1.0f, 1.0f, 1.0f};
    bool hasSpacing{false};
    std::string unit{};
    bool hasUnit{false};
    DatasetAxisOrder axes{DatasetAxisOrder::Xyz};
    bool hasAxes{false};
    std::string recommendedTransfer{std::string{kDatasetDefaultTransfer}};
    bool hasTransfer{false};
    std::size_t dataOffset{0};

    [[nodiscard]]
    bool ok() const noexcept {
        return error == DatasetErrorCode::None;
    }
};

HeaderParseResult parseHeader(std::string_view text, const DatasetLimits& limits) {
    HeaderParseResult header;
    const auto fail = [&header](DatasetErrorCode code, std::string detail) {
        header.error = code;
        header.detail = std::move(detail);
        return std::move(header);
    };

    if (text.empty()) {
        return fail(DatasetErrorCode::MalformedHeader, "empty dataset file");
    }

    // 1) 매직 줄: "nxt-dataset <버전>"
    const std::size_t firstEnd = text.find('\n');
    const std::size_t firstLength = (firstEnd == std::string_view::npos) ? text.size() : firstEnd;
    const std::string_view magicLine = trim(text.substr(0, firstLength));
    if (!magicLine.starts_with(kDatasetMagic)) {
        return fail(DatasetErrorCode::MalformedHeader, "missing dataset magic line");
    }
    const std::string_view versionToken = trim(magicLine.substr(kDatasetMagic.size()));
    std::uint32_t version = 0;
    if (!parseUnsignedToken(versionToken, version)) {
        return fail(DatasetErrorCode::MalformedHeader, "malformed dataset version");
    }
    if (version != kDatasetFormatVersion) {
        return fail(DatasetErrorCode::UnsupportedFormat, std::format("unsupported dataset version: {}", version));
    }
    if (firstEnd == std::string_view::npos) {
        return fail(DatasetErrorCode::MalformedHeader, "missing dataset header terminator");
    }

    // 2) 빈 줄까지 key=value 지시자를 읽는다.
    std::size_t offset = firstEnd + 1;
    std::uint32_t headerLines = 1;
    bool terminated = false;
    while (offset < text.size()) {
        if (offset > limits.maxHeaderBytes) {
            return fail(DatasetErrorCode::MalformedHeader, "dataset header exceeds maxHeaderBytes");
        }
        const std::size_t lineEnd = text.find('\n', offset);
        const std::size_t rawEnd = (lineEnd == std::string_view::npos) ? text.size() : lineEnd;
        const std::string_view line = trim(text.substr(offset, rawEnd - offset));

        if (line.empty()) {
            offset = (lineEnd == std::string_view::npos) ? text.size() : (lineEnd + 1);
            terminated = true;
            break;
        }
        if (headerLines >= limits.maxHeaderLines) {
            return fail(DatasetErrorCode::MalformedHeader, "dataset header exceeds maxHeaderLines");
        }
        ++headerLines;

        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            return fail(DatasetErrorCode::MalformedHeader, "dataset header line has no '='");
        }
        const std::string_view key = trim(line.substr(0, equals));
        const std::string_view value = trim(line.substr(equals + 1));
        if (key.empty() || value.empty()) {
            return fail(DatasetErrorCode::MalformedHeader, "dataset header key or value is empty");
        }

        if (key == "format") {
            if (header.hasFormat) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: format");
            }
            const std::optional<DatasetFormat> parsed = parseFormatToken(value);
            if (!parsed) {
                return fail(DatasetErrorCode::UnsupportedFormat, std::format("unsupported header format: {}", value));
            }
            header.format = *parsed;
            header.hasFormat = true;
        } else if (key == "dims") {
            if (header.hasDims) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: dims");
            }
            const std::optional<std::array<std::uint32_t, 3>> parsed = parseDimToken(value);
            if (!parsed) {
                return fail(DatasetErrorCode::MalformedHeader, std::format("malformed dims: {}", value));
            }
            header.dims = *parsed;
            header.hasDims = true;
        } else if (key == "scalar") {
            if (header.hasScalar) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: scalar");
            }
            const std::optional<DatasetScalarType> parsed = parseScalarToken(value);
            if (!parsed) {
                return fail(DatasetErrorCode::UnsupportedScalarType, std::format("unsupported scalar type: {}", value));
            }
            header.scalar = *parsed;
            header.hasScalar = true;
        } else if (key == "spacing") {
            if (header.hasSpacing) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: spacing");
            }
            const std::optional<std::array<float, 3>> parsed = parseSpacingToken(value);
            if (!parsed) {
                return fail(DatasetErrorCode::InvalidSpacing,
                            std::format("spacing must be three positive finite numbers: {}", value));
            }
            header.spacing = *parsed;
            header.hasSpacing = true;
        } else if (key == "unit") {
            if (header.hasUnit) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: unit");
            }
            if ((value.size() > kDatasetMaxUnitLength) || !isPrintableToken(value)) {
                return fail(DatasetErrorCode::InvalidMetadata, "unit must be printable ASCII without spaces");
            }
            header.unit = std::string{value};
            header.hasUnit = true;
        } else if (key == "axes") {
            if (header.hasAxes) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: axes");
            }
            if (value != "xyz") {
                return fail(DatasetErrorCode::InvalidMetadata, std::format("unsupported axes: {}", value));
            }
            header.axes = DatasetAxisOrder::Xyz;
            header.hasAxes = true;
        } else if (key == "transfer") {
            if (header.hasTransfer) {
                return fail(DatasetErrorCode::MalformedHeader, "duplicate header key: transfer");
            }
            if ((value.size() > kDatasetMaxTransferNameLength) || !isTransferName(value)) {
                return fail(DatasetErrorCode::InvalidMetadata, std::format("invalid transfer name: {}", value));
            }
            header.recommendedTransfer = std::string{value};
            header.hasTransfer = true;
        } else {
            return fail(DatasetErrorCode::MalformedHeader, std::format("unknown header key: {}", key));
        }

        offset = (lineEnd == std::string_view::npos) ? text.size() : (lineEnd + 1);
    }

    if (!terminated) {
        return fail(DatasetErrorCode::MalformedHeader, "missing dataset header terminator");
    }
    header.dataOffset = offset;
    return header;
}

bool decodeRaw(std::span<const std::byte> dataBytes, const DatasetScalarType scalar,
               const std::uint64_t voxelCount, std::vector<float>& samples, DatasetError& error, std::string& detail) {
    const std::uint32_t elementBytes = scalarByteSize(scalar);
    const std::uint64_t expectedBytes = voxelCount * elementBytes;
    if (dataBytes.size() != expectedBytes) {
        error = DatasetError{.code = DatasetErrorCode::DimensionMismatch, .stage = DatasetStage::Parse};
        detail = std::format("raw payload is {} bytes, expected {}", dataBytes.size(), expectedBytes);
        return false;
    }

    for (std::size_t index = 0; index < samples.size(); ++index) {
        const std::size_t base = index * elementBytes;
        const auto byteAt = [&dataBytes, base](std::size_t offset) {
            return static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(dataBytes[base + offset]));
        };
        switch (scalar) {
            case DatasetScalarType::UInt8:
                samples[index] = static_cast<float>(byteAt(0));
                break;
            case DatasetScalarType::UInt16:
                samples[index] = static_cast<float>(byteAt(0) | (byteAt(1) << 8));
                break;
            case DatasetScalarType::Int16: {
                const std::uint16_t raw = static_cast<std::uint16_t>(byteAt(0) | (byteAt(1) << 8));
                samples[index] = static_cast<float>(std::bit_cast<std::int16_t>(raw));
                break;
            }
            case DatasetScalarType::Float32: {
                const std::uint32_t bits = byteAt(0) | (byteAt(1) << 8) | (byteAt(2) << 16) | (byteAt(3) << 24);
                const float value = std::bit_cast<float>(bits);
                if (!std::isfinite(value)) {
                    error = DatasetError{.code = DatasetErrorCode::NonFiniteValue, .stage = DatasetStage::Parse};
                    detail = std::format("non-finite raw sample at index {}", index);
                    return false;
                }
                samples[index] = value;
                break;
            }
            case DatasetScalarType::Count:
                error = DatasetError{.code = DatasetErrorCode::UnsupportedScalarType, .stage = DatasetStage::Parse};
                detail = "unsupported scalar type";
                return false;
        }
    }
    return true;
}

bool decodeCsv(std::string_view text, const std::size_t dataOffset, const HeaderParseResult& header,
               std::vector<float>& samples, DatasetError& error, std::string& detail) {
    const std::uint64_t expectedRows = static_cast<std::uint64_t>(header.dims[1]) * header.dims[2];
    std::uint64_t rowIndex = 0;
    std::size_t scan = dataOffset;
    while (scan < text.size()) {
        const std::size_t lineEnd = text.find('\n', scan);
        const std::size_t rawEnd = (lineEnd == std::string_view::npos) ? text.size() : lineEnd;
        const std::string_view line = trim(text.substr(scan, rawEnd - scan));
        scan = (lineEnd == std::string_view::npos) ? text.size() : (lineEnd + 1);

        if (line.empty()) {
            error = DatasetError{.code = DatasetErrorCode::MalformedValue, .stage = DatasetStage::Parse};
            detail = std::format("empty csv row: row={}", rowIndex);
            return false;
        }
        if (rowIndex >= expectedRows) {
            error = DatasetError{.code = DatasetErrorCode::DimensionMismatch, .stage = DatasetStage::Parse};
            detail = std::format("csv row count exceeds expected rows: expected={}", expectedRows);
            return false;
        }

        std::size_t column = 0;
        std::size_t tokenStart = 0;
        while (true) {
            const std::size_t comma = line.find(',', tokenStart);
            const bool lastColumn = (comma == std::string_view::npos);
            const std::size_t tokenEnd = lastColumn ? line.size() : comma;
            const std::string_view token = trim(line.substr(tokenStart, tokenEnd - tokenStart));

            if (column >= header.dims[0]) {
                error = DatasetError{.code = DatasetErrorCode::DimensionMismatch, .stage = DatasetStage::Parse};
                detail = std::format("csv row {} has more than {} columns", rowIndex, header.dims[0]);
                return false;
            }

            float parsed = 0.0f;
            const CsvValueStatus status = parseCsvValue(token, header.scalar, parsed);
            if (status != CsvValueStatus::Ok) {
                const DatasetErrorCode code = (status == CsvValueStatus::NonFinite) ? DatasetErrorCode::NonFiniteValue
                                                                                    : DatasetErrorCode::MalformedValue;
                error = DatasetError{.code = code, .stage = DatasetStage::Parse};
                detail = std::format("invalid csv value at row {} column {}: {}", rowIndex, column, token);
                return false;
            }

            const std::uint64_t sampleIndex = (rowIndex * header.dims[0]) + column;
            samples[static_cast<std::size_t>(sampleIndex)] = parsed;
            ++column;
            if (lastColumn) {
                break;
            }
            tokenStart = comma + 1;
        }

        if (column != header.dims[0]) {
            error = DatasetError{.code = DatasetErrorCode::DimensionMismatch, .stage = DatasetStage::Parse};
            detail = std::format("csv row {} has {} columns, expected {}", rowIndex, column, header.dims[0]);
            return false;
        }
        ++rowIndex;
    }

    if (rowIndex != expectedRows) {
        error = DatasetError{.code = DatasetErrorCode::DimensionMismatch, .stage = DatasetStage::Parse};
        detail = std::format("csv row count {} does not match expected {}", rowIndex, expectedRows);
        return false;
    }
    return true;
}

} // namespace

DatasetParseResult parseDataset(DatasetFormat format, std::span<const std::byte> bytes, const DatasetLimits& limits,
                                std::filesystem::path sourcePath) {
    core::time::Timer parseTimer;
    DatasetParseResult result;
    const auto fail = [&result, &parseTimer](DatasetErrorCode code, std::string detail) {
        result.error = DatasetError{.code = code, .stage = DatasetStage::Parse};
        result.detail = std::move(detail);
        result.parseNs = parseTimer.elapsedNs();
        return std::move(result);
    };

    if (static_cast<std::uint64_t>(bytes.size()) > limits.maxFileBytes) {
        return fail(DatasetErrorCode::FileTooLarge,
                    std::format("dataset bytes {} exceed limit {}", bytes.size(), limits.maxFileBytes));
    }

    const char* data = bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data());
    const std::string_view text{data, bytes.size()};

    HeaderParseResult header = parseHeader(text, limits);
    if (!header.ok()) {
        return fail(header.error, std::move(header.detail));
    }
    if (!header.hasFormat) {
        return fail(DatasetErrorCode::MissingRequiredField, "missing header field: format");
    }
    if (!header.hasDims) {
        return fail(DatasetErrorCode::MissingRequiredField, "missing header field: dims");
    }
    if (!header.hasScalar) {
        return fail(DatasetErrorCode::MissingRequiredField, "missing header field: scalar");
    }
    if (header.format != format) {
        return fail(DatasetErrorCode::UnsupportedFormat, std::format("header format {} does not match file format {}",
                                                                     toString(header.format), toString(format)));
    }

    for (std::size_t axis = 0; axis < header.dims.size(); ++axis) {
        if ((header.dims[axis] == 0) || (header.dims[axis] > limits.maxDimension)) {
            return fail(DatasetErrorCode::InvalidDimensions,
                        std::format("dimension {} is outside 1..{}", header.dims[axis], limits.maxDimension));
        }
    }
    const std::uint64_t voxelCount = datasetVoxelCount(header.dims[0], header.dims[1], header.dims[2]);
    if (voxelCount > limits.maxVoxels) {
        return fail(DatasetErrorCode::MemoryLimitExceeded,
                    std::format("voxel count {} exceeds limit {}", voxelCount, limits.maxVoxels));
    }
    const std::uint64_t decodedBytes = voxelCount * sizeof(float);
    if (decodedBytes > limits.maxDecodedBytes) {
        return fail(DatasetErrorCode::MemoryLimitExceeded,
                    std::format("decoded bytes {} exceeds limit {}", decodedBytes, limits.maxDecodedBytes));
    }

    std::vector<float> samples(static_cast<std::size_t>(voxelCount));
    const std::span<const std::byte> dataBytes = bytes.subspan(header.dataOffset);
    bool decoded = false;
    if (format == DatasetFormat::Raw3) {
        decoded = decodeRaw(dataBytes, header.scalar, voxelCount, samples, result.error, result.detail);
    } else {
        decoded = decodeCsv(text, header.dataOffset, header, samples, result.error, result.detail);
    }
    if (!decoded) {
        result.parseNs = parseTimer.elapsedNs();
        return result;
    }

    float valueMin = samples.front();
    float valueMax = samples.front();
    for (const float value : samples) {
        valueMin = std::min(valueMin, value);
        valueMax = std::max(valueMax, value);
    }

    result.dataset.metadata.sourcePath = std::move(sourcePath);
    result.dataset.metadata.format = header.format;
    result.dataset.metadata.dims = header.dims;
    result.dataset.metadata.scalarType = header.scalar;
    result.dataset.metadata.channels = 1u;
    result.dataset.metadata.valueMin = valueMin;
    result.dataset.metadata.valueMax = valueMax;
    result.dataset.metadata.voxelSpacing = header.spacing;
    result.dataset.metadata.unit = std::move(header.unit);
    result.dataset.metadata.axisOrder = header.axes;
    result.dataset.metadata.coordinateSystem = DatasetCoordinateSystem::RightHandedYUp;
    result.dataset.metadata.recommendedTransfer = std::move(header.recommendedTransfer);
    result.dataset.metadata.formatVersion = kDatasetFormatVersion;
    result.dataset.metadata.fileBytes = static_cast<std::uint64_t>(bytes.size());
    result.dataset.metadata.contentHash = fnv1a64(bytes);
    result.dataset.samples = std::move(samples);
    result.parseNs = parseTimer.elapsedNs();
    return result;
}

DatasetParseResult loadDatasetFile(const std::filesystem::path& path, const DatasetLimits& limits) {
    const std::string extension = lowerAscii(path.extension().string());
    const std::optional<DatasetFormat> format = formatFromExtension(extension);
    if (!format) {
        DatasetParseResult result;
        result.error = DatasetError{.code = DatasetErrorCode::UnsupportedFormat, .stage = DatasetStage::Parse};
        result.detail = std::format("unsupported dataset extension: {}", extension.empty() ? "<none>" : extension);
        return result;
    }

    core::time::Timer readTimer;
    platform::filesystem::FileReadResult file = platform::filesystem::readFile(path, limits.maxFileBytes);
    const std::uint64_t readNs = readTimer.elapsedNs();
    if (!file.ok()) {
        DatasetParseResult result;
        result.readNs = readNs;
        switch (file.error) {
            case platform::filesystem::FileReadError::NotFound:
                result.error = DatasetError{.code = DatasetErrorCode::FileNotFound, .stage = DatasetStage::Parse};
                result.detail = std::format("dataset file not found: {}", path.string());
                break;
            case platform::filesystem::FileReadError::Unreadable:
                result.error = DatasetError{.code = DatasetErrorCode::FileUnreadable, .stage = DatasetStage::Parse};
                result.detail = std::format("dataset file unreadable: {}", path.string());
                break;
            case platform::filesystem::FileReadError::TooLarge:
                result.error = DatasetError{.code = DatasetErrorCode::FileTooLarge, .stage = DatasetStage::Parse};
                result.detail = std::format("dataset file exceeds {} bytes: {}", limits.maxFileBytes, path.string());
                break;
            case platform::filesystem::FileReadError::None:
                break;
        }
        return result;
    }

    DatasetParseResult result = parseDataset(*format, file.bytes, limits, path);
    result.readNs = readNs;
    return result;
}

} // namespace nxt::assets::dataset
