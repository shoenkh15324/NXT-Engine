#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <nxt/renderer/passes/volumetric/transfer_function_model.hpp>
#include <vector>

namespace nxt::renderer {

namespace {

constexpr std::uint64_t kFnvOffsetBasis = 0xCBF29CE484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001B3ULL;

[[nodiscard]]
float clamp01(float value) noexcept {
    return std::clamp(value, 0.0f, 1.0f);
}

[[nodiscard]]
bool finite(float value) noexcept {
    return std::isfinite(value);
}

[[nodiscard]]
std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) {
        text.remove_prefix(1u);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t'))) {
        text.remove_suffix(1u);
    }
    return text;
}

[[nodiscard]]
std::string formatFloat(float value) {
    char buffer[64]{};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 9);
    if (result.ec != std::errc{}) {
        return "0";
    }
    return std::string(buffer, result.ptr);
}

[[nodiscard]]
bool parseFloat(std::string_view token, float& out) noexcept {
    token = trim(token);
    if (token.empty()) {
        return false;
    }
    float value = 0.0f;
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value, std::chars_format::general);
    if ((result.ec != std::errc{}) || (result.ptr != (token.data() + token.size()))) {
        return false;
    }
    out = value;
    return true;
}

[[nodiscard]]
bool parseUint32(std::string_view token, std::uint32_t& out) noexcept {
    token = trim(token);
    if (token.empty()) {
        return false;
    }
    std::uint32_t value = 0;
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value, 10);
    if ((result.ec != std::errc{}) || (result.ptr != (token.data() + token.size()))) {
        return false;
    }
    out = value;
    return true;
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
std::vector<TransferFunctionControlPoint> squareRampPoints() {
    std::vector<TransferFunctionControlPoint> points;
    points.reserve(17u);
    for (std::uint32_t index = 0; index < 17u; ++index) {
        const float position = static_cast<float>(index) / 16.0f;
        points.push_back(TransferFunctionControlPoint{.position = position, .opacity = position * position});
    }
    return points;
}

[[nodiscard]]
TransferFunctionModel squareRampModel(ColormapPreset colormap) {
    TransferFunctionModel model{};
    model.range = TransferFunctionRange{.minValue = 0.0f, .maxValue = 1.0f};
    model.lutWidth = kTransferFunctionDefaultLutWidth;
    model.colormap = colormap;
    model.controlPoints = squareRampPoints();
    model.texelColor = false;
    return model;
}

void fillLutRange(const TransferFunctionModel& model, std::uint32_t width, std::uint32_t firstIndex,
                  std::uint32_t count, std::span<float> outRgba) noexcept {
    for (std::uint32_t offset = 0; offset < count; ++offset) {
        const std::uint32_t index = firstIndex + offset;
        const float t = (width > 1u) ? (static_cast<float>(index) / static_cast<float>(width - 1u)) : 0.0f;
        const std::array<float, 3> color = colormapTexel(model.colormap, t);
        const float opacity = sampleTransferFunctionOpacity(model, t);
        const std::size_t base = static_cast<std::size_t>(offset) * kTransferFunctionChannels;
        outRgba[base + 0u] = clamp01(color[0]);
        outRgba[base + 1u] = clamp01(color[1]);
        outRgba[base + 2u] = clamp01(color[2]);
        outRgba[base + 3u] = clamp01(opacity);
    }
}

[[nodiscard]]
std::uint64_t hashBytes(std::string_view bytes) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const char character : bytes) {
        hash ^= static_cast<std::uint8_t>(character);
        hash *= kFnvPrime;
    }
    return hash;
}

} // namespace

const char* colormapPresetName(ColormapPreset preset) noexcept {
    switch (preset) {
        case ColormapPreset::BlueRed:
            return "blue-red";
        case ColormapPreset::Blackbody:
            return "blackbody";
        case ColormapPreset::Grayscale:
            return "grayscale";
        case ColormapPreset::Viridis:
            return "viridis";
        case ColormapPreset::Count:
            break;
    }
    return "unknown";
}

std::optional<ColormapPreset> colormapPresetFromName(std::string_view name) noexcept {
    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(ColormapPreset::Count); ++index) {
        const auto preset = static_cast<ColormapPreset>(index);
        if (name == colormapPresetName(preset)) {
            return preset;
        }
    }
    return std::nullopt;
}

const char* transferFunctionPresetName(TransferFunctionPreset preset) noexcept {
    switch (preset) {
        case TransferFunctionPreset::Texel:
            return "texel";
        case TransferFunctionPreset::BlueRed:
            return "blue-red";
        case TransferFunctionPreset::Blackbody:
            return "blackbody";
        case TransferFunctionPreset::Grayscale:
            return "grayscale";
        case TransferFunctionPreset::Bone:
            return "bone";
        case TransferFunctionPreset::SoftTissue:
            return "soft-tissue";
        case TransferFunctionPreset::Air:
            return "air";
        case TransferFunctionPreset::Count:
            break;
    }
    return "blue-red";
}

std::optional<TransferFunctionPreset> transferFunctionPresetFromName(std::string_view name) noexcept {
    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(TransferFunctionPreset::Count); ++index) {
        const auto preset = static_cast<TransferFunctionPreset>(index);
        if (name == transferFunctionPresetName(preset)) {
            return preset;
        }
    }
    return std::nullopt;
}

std::string_view transferFunctionPresetKey(TransferFunctionPreset preset) noexcept {
    switch (preset) {
        case TransferFunctionPreset::Texel:
            return "nxt.tf.texel";
        case TransferFunctionPreset::BlueRed:
            return "nxt.tf.blue-red";
        case TransferFunctionPreset::Blackbody:
            return "nxt.tf.blackbody";
        case TransferFunctionPreset::Grayscale:
            return "nxt.tf.grayscale";
        case TransferFunctionPreset::Bone:
            return "nxt.tf.bone";
        case TransferFunctionPreset::SoftTissue:
            return "nxt.tf.soft-tissue";
        case TransferFunctionPreset::Air:
            return "nxt.tf.air";
        case TransferFunctionPreset::Count:
            break;
    }
    return "nxt.tf.blue-red";
}

std::optional<TransferFunctionPreset> transferFunctionPresetFromKey(std::string_view key) noexcept {
    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(TransferFunctionPreset::Count); ++index) {
        const auto preset = static_cast<TransferFunctionPreset>(index);
        if (key == transferFunctionPresetKey(preset)) {
            return preset;
        }
    }
    return std::nullopt;
}

TransferFunctionError validateTransferFunctionModel(const TransferFunctionModel& model) noexcept {
    if (static_cast<std::uint32_t>(model.colormap) >= kColormapPresetCount) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::UnknownColormap};
    }
    if (!finite(model.range.minValue) || !finite(model.range.maxValue)) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::NonFiniteValue};
    }
    if (!(model.range.maxValue > model.range.minValue)) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::InvalidRange};
    }
    if ((model.lutWidth < kTransferFunctionMinLutWidth) || (model.lutWidth > kTransferFunctionMaxLutWidth)) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::InvalidLutWidth};
    }
    if (model.controlPoints.size() < kTransferFunctionMinControlPoints) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::TooFewControlPoints};
    }
    if (model.controlPoints.size() > kTransferFunctionMaxControlPoints) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::TooManyControlPoints};
    }

    bool hasPrevious = false;
    float previousPosition = 0.0f;
    for (const TransferFunctionControlPoint& point : model.controlPoints) {
        if (!finite(point.position) || !finite(point.opacity)) {
            return TransferFunctionError{.code = TransferFunctionErrorCode::NonFiniteValue};
        }
        if ((point.position < 0.0f) || (point.position > 1.0f)) {
            return TransferFunctionError{.code = TransferFunctionErrorCode::ControlPointPosition};
        }
        if (hasPrevious && !(point.position > previousPosition)) {
            return TransferFunctionError{.code = TransferFunctionErrorCode::ControlPointOrder};
        }
        if ((point.opacity < 0.0f) || (point.opacity > 1.0f)) {
            return TransferFunctionError{.code = TransferFunctionErrorCode::ControlPointOpacity};
        }
        previousPosition = point.position;
        hasPrevious = true;
    }
    return TransferFunctionError{};
}

float normalizeTransferFunctionValue(float value, const TransferFunctionRange& range) noexcept {
    if (!finite(value) || !finite(range.minValue) || !finite(range.maxValue) || !(range.maxValue > range.minValue)) {
        return 0.0f;
    }
    const float normalized = (value - range.minValue) / (range.maxValue - range.minValue);
    return clamp01(normalized);
}

std::array<float, 3> colormapTexel(ColormapPreset preset, float t) noexcept {
    const float clamped = clamp01(finite(t) ? t : 0.0f);
    switch (preset) {
        case ColormapPreset::BlueRed:
            return {clamped, 0.0f, 1.0f - clamped};
        case ColormapPreset::Blackbody:
            return {clamp01(clamped * 3.0f), clamp01((clamped * 3.0f) - 1.0f), clamp01((clamped * 3.0f) - 2.0f)};
        case ColormapPreset::Grayscale:
            return {clamped, clamped, clamped};
        case ColormapPreset::Viridis: {
            // Viridis 근사: 5개 기준색 사이를 선형 보간한다. 결정적이고 [0,1] 안이다.
            constexpr std::array<std::array<float, 3>, 5> kAnchors{{
                {0.267f, 0.005f, 0.329f},
                {0.229f, 0.322f, 0.546f},
                {0.128f, 0.567f, 0.551f},
                {0.369f, 0.788f, 0.382f},
                {0.993f, 0.906f, 0.144f},
            }};
            const float scaled = clamped * 4.0f;
            const std::size_t index = static_cast<std::size_t>(std::min(3.0f, scaled));
            const float fraction = scaled - static_cast<float>(index);
            const std::array<float, 3>& low = kAnchors[index];
            const std::array<float, 3>& high = kAnchors[index + 1u];
            return {
                low[0] + ((high[0] - low[0]) * fraction),
                low[1] + ((high[1] - low[1]) * fraction),
                low[2] + ((high[2] - low[2]) * fraction),
            };
        }
        case ColormapPreset::Count:
            break;
    }
    return {0.0f, 0.0f, 0.0f};
}

float sampleTransferFunctionOpacity(const TransferFunctionModel& model, float t) noexcept {
    if (model.controlPoints.empty()) {
        return 0.0f;
    }
    const float clamped = clamp01(finite(t) ? t : 0.0f);
    const TransferFunctionControlPoint& first = model.controlPoints.front();
    if (clamped <= first.position) {
        return clamp01(first.opacity);
    }
    const TransferFunctionControlPoint& last = model.controlPoints.back();
    if (clamped >= last.position) {
        return clamp01(last.opacity);
    }

    for (std::size_t index = 1u; index < model.controlPoints.size(); ++index) {
        const TransferFunctionControlPoint& low = model.controlPoints[index - 1u];
        const TransferFunctionControlPoint& high = model.controlPoints[index];
        if (clamped <= high.position) {
            const float span = high.position - low.position;
            if (!(span > 0.0f)) {
                return clamp01(high.opacity);
            }
            const float fraction = (clamped - low.position) / span;
            return clamp01(low.opacity + ((high.opacity - low.opacity) * fraction));
        }
    }
    return clamp01(last.opacity);
}

TransferFunctionModel transferFunctionPresetModel(TransferFunctionPreset preset) {
    switch (preset) {
        case TransferFunctionPreset::Texel: {
            TransferFunctionModel model{};
            model.range = TransferFunctionRange{.minValue = 0.0f, .maxValue = 1.0f};
            model.lutWidth = kTransferFunctionDefaultLutWidth;
            model.colormap = ColormapPreset::Grayscale;
            model.controlPoints = {
                TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
                TransferFunctionControlPoint{.position = 1.0f, .opacity = 1.0f},
            };
            model.texelColor = true;
            return model;
        }
        case TransferFunctionPreset::BlueRed:
            return squareRampModel(ColormapPreset::BlueRed);
        case TransferFunctionPreset::Blackbody:
            return squareRampModel(ColormapPreset::Blackbody);
        case TransferFunctionPreset::Grayscale:
            return squareRampModel(ColormapPreset::Grayscale);
        case TransferFunctionPreset::Bone: {
            TransferFunctionModel model = squareRampModel(ColormapPreset::Grayscale);
            model.controlPoints = {
                TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
                TransferFunctionControlPoint{.position = 0.2f, .opacity = 0.0f},
                TransferFunctionControlPoint{.position = 0.4f, .opacity = 0.08f},
                TransferFunctionControlPoint{.position = 0.6f, .opacity = 0.45f},
                TransferFunctionControlPoint{.position = 0.8f, .opacity = 0.9f},
                TransferFunctionControlPoint{.position = 1.0f, .opacity = 1.0f},
            };
            return model;
        }
        case TransferFunctionPreset::SoftTissue: {
            TransferFunctionModel model = squareRampModel(ColormapPreset::Viridis);
            model.controlPoints = {
                TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
                TransferFunctionControlPoint{.position = 0.15f, .opacity = 0.03f},
                TransferFunctionControlPoint{.position = 0.35f, .opacity = 0.28f},
                TransferFunctionControlPoint{.position = 0.55f, .opacity = 0.68f},
                TransferFunctionControlPoint{.position = 0.75f, .opacity = 0.9f},
                TransferFunctionControlPoint{.position = 1.0f, .opacity = 1.0f},
            };
            return model;
        }
        case TransferFunctionPreset::Air: {
            TransferFunctionModel model = squareRampModel(ColormapPreset::BlueRed);
            model.controlPoints = {
                TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
                TransferFunctionControlPoint{.position = 0.25f, .opacity = 0.02f},
                TransferFunctionControlPoint{.position = 0.5f, .opacity = 0.08f},
                TransferFunctionControlPoint{.position = 0.75f, .opacity = 0.3f},
                TransferFunctionControlPoint{.position = 1.0f, .opacity = 0.75f},
            };
            return model;
        }
        case TransferFunctionPreset::Count:
            break;
    }
    return squareRampModel(ColormapPreset::BlueRed);
}

TransferFunctionError generateTransferFunctionLutRange(const TransferFunctionModel& model, std::uint32_t width,
                                                       std::uint32_t firstIndex, std::uint32_t count,
                                                       std::span<float> outRgba) noexcept {
    const TransferFunctionError validation = validateTransferFunctionModel(model);
    if (!validation.ok()) {
        return validation;
    }
    if ((width < kTransferFunctionMinLutWidth) || (width > kTransferFunctionMaxLutWidth)) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::InvalidLutWidth};
    }
    if ((count == 0u) || (firstIndex >= width) || (count > (width - firstIndex))) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::InvalidLutWidth};
    }
    if (outRgba.size() < (static_cast<std::size_t>(count) * kTransferFunctionChannels)) {
        return TransferFunctionError{.code = TransferFunctionErrorCode::InvalidLutWidth};
    }
    fillLutRange(model, width, firstIndex, count, outRgba);
    return TransferFunctionError{};
}

TransferFunctionLutResult generateTransferFunctionLut(const TransferFunctionModel& model) {
    TransferFunctionLutResult result{};
    result.error = validateTransferFunctionModel(model);
    if (!result.error.ok()) {
        return result;
    }
    if ((model.lutWidth < kTransferFunctionMinLutWidth) || (model.lutWidth > kTransferFunctionMaxLutWidth)) {
        result.error = TransferFunctionError{.code = TransferFunctionErrorCode::InvalidLutWidth};
        return result;
    }
    const std::size_t floatCount =
        static_cast<std::size_t>(model.lutWidth) * kTransferFunctionChannels;
    result.lut.width = model.lutWidth;
    result.lut.texels.resize(floatCount, 0.0f);
    fillLutRange(model, model.lutWidth, 0u, model.lutWidth, result.lut.texels);
    result.lut.hash = hashTransferFunctionLut(result.lut.texels);
    return result;
}

std::uint64_t hashTransferFunctionLut(std::span<const float> texels) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const float value : texels) {
        std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
        if (value == 0.0f) {
            bits = 0;
        }
        for (std::uint32_t shift = 0; shift < 32u; shift += 8u) {
            hash ^= static_cast<std::uint8_t>((bits >> shift) & 0xFFu);
            hash *= kFnvPrime;
        }
    }
    return hash;
}

std::string serializeTransferFunctionModel(const TransferFunctionModel& model) {
    std::string text{"nxt-tf 1\n"};
    text += "range=";
    text += formatFloat(model.range.minValue);
    text += ',';
    text += formatFloat(model.range.maxValue);
    text += "\nlut=";
    text += std::to_string(model.lutWidth);
    text += "\ncolormap=";
    text += colormapPresetName(model.colormap);
    text += "\ntexel=";
    text += model.texelColor ? "on" : "off";
    text += "\npoints=";
    for (std::size_t index = 0; index < model.controlPoints.size(); ++index) {
        if (index != 0u) {
            text.push_back(';');
        }
        text += formatFloat(model.controlPoints[index].position);
        text.push_back(',');
        text += formatFloat(model.controlPoints[index].opacity);
    }
    text.push_back('\n');
    return text;
}

TransferFunctionParseResult parseTransferFunctionModel(std::string_view text) {
    TransferFunctionParseResult result{};
    const std::vector<std::string_view> rawLines = split(text, '\n');
    if (rawLines.empty()) {
        result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
        return result;
    }
    std::string_view header = rawLines[0];
    if (!header.empty() && (header.back() == '\r')) {
        header.remove_suffix(1u);
    }
    if (trim(header) != "nxt-tf 1") {
        result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
        return result;
    }

    bool seenRange = false;
    bool seenLut = false;
    bool seenColormap = false;
    bool seenTexel = false;
    bool seenPoints = false;
    TransferFunctionModel model{};

    for (std::size_t lineIndex = 1u; lineIndex < rawLines.size(); ++lineIndex) {
        std::string_view line = rawLines[lineIndex];
        if (!line.empty() && (line.back() == '\r')) {
            line.remove_suffix(1u);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        const std::size_t equals = line.find('=');
        if ((equals == std::string_view::npos) || (equals == 0u)) {
            result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
            return result;
        }
        const std::string_view key = trim(line.substr(0u, equals));
        const std::string_view value = trim(line.substr(equals + 1u));

        if (key == "range") {
            if (seenRange) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            const std::vector<std::string_view> parts = split(value, ',');
            if ((parts.size() != 2u) || !parseFloat(parts[0], model.range.minValue) ||
                !parseFloat(parts[1], model.range.maxValue)) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            seenRange = true;
        } else if (key == "lut") {
            if (seenLut) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            if (!parseUint32(value, model.lutWidth)) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            seenLut = true;
        } else if (key == "colormap") {
            if (seenColormap) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            const std::optional<ColormapPreset> colormap = colormapPresetFromName(value);
            if (!colormap.has_value()) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::UnknownColormap};
                return result;
            }
            model.colormap = *colormap;
            seenColormap = true;
        } else if (key == "texel") {
            if (seenTexel) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            if (value == "on") {
                model.texelColor = true;
            } else if (value == "off") {
                model.texelColor = false;
            } else {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            seenTexel = true;
        } else if (key == "points") {
            if (seenPoints) {
                result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                return result;
            }
            if (!value.empty()) {
                const std::vector<std::string_view> tokens = split(value, ';');
                model.controlPoints.reserve(tokens.size());
                for (const std::string_view token : tokens) {
                    const std::vector<std::string_view> parts = split(token, ',');
                    TransferFunctionControlPoint point{};
                    if ((parts.size() != 2u) || !parseFloat(parts[0], point.position) ||
                        !parseFloat(parts[1], point.opacity)) {
                        result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
                        return result;
                    }
                    model.controlPoints.push_back(point);
                }
            }
            seenPoints = true;
        } else {
            result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
            return result;
        }
    }

    if (!seenRange || !seenLut || !seenColormap || !seenTexel || !seenPoints) {
        result.error = TransferFunctionError{.code = TransferFunctionErrorCode::ParseError};
        return result;
    }

    result.error = validateTransferFunctionModel(model);
    if (!result.error.ok()) {
        return result;
    }
    result.model = std::move(model);
    return result;
}

std::uint64_t hashTransferFunctionModel(const TransferFunctionModel& model) noexcept {
    if (!validateTransferFunctionModel(model).ok()) {
        return 0;
    }
    try {
        const std::string serialized = serializeTransferFunctionModel(model);
        return hashBytes(serialized);
    } catch (...) {
        return 0;
    }
}

std::uint64_t hashTransferFunctionPreset(TransferFunctionPreset preset) noexcept {
    return hashTransferFunctionModel(transferFunctionPresetModel(preset));
}

} // namespace nxt::renderer
