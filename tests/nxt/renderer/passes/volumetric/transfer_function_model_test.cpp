#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <nxt/renderer/passes/volumetric/transfer_function_model.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using nxt::renderer::ColormapPreset;
using nxt::renderer::TransferFunctionControlPoint;
using nxt::renderer::TransferFunctionErrorCode;
using nxt::renderer::TransferFunctionModel;
using nxt::renderer::TransferFunctionPreset;
using nxt::renderer::TransferFunctionRange;

int codeOf(TransferFunctionErrorCode code) {
    return static_cast<int>(code);
}

int presetOf(TransferFunctionPreset preset) {
    return static_cast<int>(preset);
}

TransferFunctionModel validModel() {
    return nxt::renderer::transferFunctionPresetModel(TransferFunctionPreset::BlueRed);
}

} // namespace

TEST_CASE("transfer function preset and colormap names and keys are stable (6-C3)") {
    using namespace nxt::renderer;

    CHECK(kTransferFunctionPresetCount == 7u);
    CHECK(kColormapPresetCount == 4u);
    CHECK(kTransferFunctionDefaultLutWidth == 256u);
    CHECK(kTransferFunctionMinLutWidth == 16u);
    CHECK(kTransferFunctionMaxLutWidth == 1024u);
    CHECK(kTransferFunctionMinControlPoints == 2u);
    CHECK(kTransferFunctionMaxControlPoints == 32u);
    CHECK(kTransferFunctionTexelBytes == 16u);

    CHECK(presetOf(TransferFunctionPreset::Texel) == 0);
    CHECK(presetOf(TransferFunctionPreset::BlueRed) == 1);
    CHECK(presetOf(TransferFunctionPreset::Blackbody) == 2);
    CHECK(presetOf(TransferFunctionPreset::Grayscale) == 3);
    CHECK(presetOf(TransferFunctionPreset::Bone) == 4);
    CHECK(presetOf(TransferFunctionPreset::SoftTissue) == 5);
    CHECK(presetOf(TransferFunctionPreset::Air) == 6);

    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::Texel)} == "texel");
    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::BlueRed)} == "blue-red");
    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::Blackbody)} == "blackbody");
    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::Grayscale)} == "grayscale");
    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::Bone)} == "bone");
    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::SoftTissue)} == "soft-tissue");
    CHECK(std::string{transferFunctionPresetName(TransferFunctionPreset::Air)} == "air");

    for (std::uint32_t index = 0; index < kTransferFunctionPresetCount; ++index) {
        const auto preset = static_cast<TransferFunctionPreset>(index);
        INFO("preset: " << index);
        const std::string presetName = transferFunctionPresetName(preset);
        CHECK_FALSE(presetName.empty());
        CHECK(presetName != "unknown");
        const std::optional<TransferFunctionPreset> byName =
            transferFunctionPresetFromName(transferFunctionPresetName(preset));
        REQUIRE(byName.has_value());
        CHECK(*byName == preset);
        const std::string_view key = transferFunctionPresetKey(preset);
        CHECK(key.starts_with("nxt.tf."));
        const std::optional<TransferFunctionPreset> byKey = transferFunctionPresetFromKey(key);
        REQUIRE(byKey.has_value());
        CHECK(*byKey == preset);
    }
    CHECK_FALSE(transferFunctionPresetFromName("rainbow").has_value());
    CHECK_FALSE(transferFunctionPresetFromKey("nxt.tf.unknown").has_value());

    CHECK(std::string{colormapPresetName(ColormapPreset::BlueRed)} == "blue-red");
    CHECK(std::string{colormapPresetName(ColormapPreset::Blackbody)} == "blackbody");
    CHECK(std::string{colormapPresetName(ColormapPreset::Grayscale)} == "grayscale");
    CHECK(std::string{colormapPresetName(ColormapPreset::Viridis)} == "viridis");
    for (std::uint32_t index = 0; index < kColormapPresetCount; ++index) {
        const auto colormap = static_cast<ColormapPreset>(index);
        const std::optional<ColormapPreset> parsed = colormapPresetFromName(colormapPresetName(colormap));
        REQUIRE(parsed.has_value());
        CHECK(*parsed == colormap);
    }
    CHECK_FALSE(colormapPresetFromName("rainbow").has_value());

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(TransferFunctionErrorCode::Count); ++index) {
        const auto errorCode = static_cast<TransferFunctionErrorCode>(index);
        INFO("error: " << static_cast<int>(index));
        CHECK(std::string{toString(errorCode)} != "unknown");
        if (errorCode == TransferFunctionErrorCode::None) {
            CHECK(std::string{toString(errorCode)} == "none");
        } else {
            CHECK(std::string{toString(errorCode)} != "none");
        }
    }
}

TEST_CASE("transfer function validation rejects invalid range, lut width, and control points (6-C3)") {
    using namespace nxt::renderer;

    TransferFunctionModel model = validModel();
    CHECK(validateTransferFunctionModel(model).ok());
    CHECK(hashTransferFunctionModel(model) != 0u);

    model = validModel();
    model.colormap = static_cast<ColormapPreset>(99);
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::UnknownColormap));

    model = validModel();
    model.range = TransferFunctionRange{.minValue = 1.0f, .maxValue = 1.0f};
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::InvalidRange));
    model.range = TransferFunctionRange{.minValue = 2.0f, .maxValue = 1.0f};
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::InvalidRange));
    model.range = TransferFunctionRange{.minValue = -std::numeric_limits<float>::infinity(), .maxValue = 1.0f};
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::NonFiniteValue));
    model.range = TransferFunctionRange{.minValue = 0.0f, .maxValue = std::numeric_limits<float>::quiet_NaN()};
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::NonFiniteValue));

    model = validModel();
    model.lutWidth = kTransferFunctionMinLutWidth - 1u;
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::InvalidLutWidth));
    model.lutWidth = kTransferFunctionMaxLutWidth + 1u;
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::InvalidLutWidth));

    model = validModel();
    model.controlPoints = {TransferFunctionControlPoint{.position = 0.0f, .opacity = 1.0f}};
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::TooFewControlPoints));

    model = validModel();
    model.controlPoints.clear();
    for (std::uint32_t index = 0; index < 33u; ++index) {
        const float position = static_cast<float>(index) / 32.0f;
        model.controlPoints.push_back(TransferFunctionControlPoint{.position = position, .opacity = position});
    }
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::TooManyControlPoints));

    model = validModel();
    model.controlPoints[1].position = -0.1f;
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::ControlPointPosition));
    model.controlPoints[1].position = 1.1f;
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::ControlPointPosition));

    model = validModel();
    model.controlPoints[1].position = model.controlPoints[0].position;
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::ControlPointOrder));
    model.controlPoints[1].position = 0.9f;
    model.controlPoints[2].position = 0.5f;
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::ControlPointOrder));

    model = validModel();
    model.controlPoints[1].opacity = -0.1f;
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::ControlPointOpacity));
    model.controlPoints[1].opacity = 1.1f;
    CHECK(codeOf(validateTransferFunctionModel(model).code) ==
          codeOf(TransferFunctionErrorCode::ControlPointOpacity));

    model = validModel();
    model.controlPoints[1].opacity = std::numeric_limits<float>::quiet_NaN();
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::NonFiniteValue));
    model.controlPoints[1].opacity = 0.5f;
    model.controlPoints[1].position = std::numeric_limits<float>::infinity();
    CHECK(codeOf(validateTransferFunctionModel(model).code) == codeOf(TransferFunctionErrorCode::NonFiniteValue));
}

TEST_CASE("transfer function normalization clamps values to the unit range (6-C3)") {
    using namespace nxt::renderer;

    const TransferFunctionRange range{.minValue = -2.0f, .maxValue = 6.0f};
    CHECK(normalizeTransferFunctionValue(-2.0f, range) == doctest::Approx(0.0f));
    CHECK(normalizeTransferFunctionValue(2.0f, range) == doctest::Approx(0.5f));
    CHECK(normalizeTransferFunctionValue(6.0f, range) == doctest::Approx(1.0f));
    CHECK(normalizeTransferFunctionValue(-100.0f, range) == doctest::Approx(0.0f));
    CHECK(normalizeTransferFunctionValue(100.0f, range) == doctest::Approx(1.0f));
    CHECK(normalizeTransferFunctionValue(std::numeric_limits<float>::quiet_NaN(), range) == doctest::Approx(0.0f));
    CHECK(normalizeTransferFunctionValue(std::numeric_limits<float>::infinity(), range) == doctest::Approx(0.0f));

    const TransferFunctionRange invalid{.minValue = 1.0f, .maxValue = 1.0f};
    CHECK(normalizeTransferFunctionValue(1.0f, invalid) == doctest::Approx(0.0f));

    TransferFunctionModel model{};
    model.range = range;
    model.lutWidth = kTransferFunctionDefaultLutWidth;
    model.colormap = ColormapPreset::Grayscale;
    model.controlPoints = {
        TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
        TransferFunctionControlPoint{.position = 0.5f, .opacity = 1.0f},
        TransferFunctionControlPoint{.position = 1.0f, .opacity = 0.0f},
    };
    CHECK(validateTransferFunctionModel(model).ok());
    CHECK(sampleTransferFunctionOpacity(model, -1.0f) == doctest::Approx(0.0f));
    CHECK(sampleTransferFunctionOpacity(model, 0.25f) == doctest::Approx(0.5f));
    CHECK(sampleTransferFunctionOpacity(model, 0.5f) == doctest::Approx(1.0f));
    CHECK(sampleTransferFunctionOpacity(model, 0.75f) == doctest::Approx(0.5f));
    CHECK(sampleTransferFunctionOpacity(model, 2.0f) == doctest::Approx(0.0f));
}

TEST_CASE("transfer function colormap presets are deterministic and in range (6-C3)") {
    using namespace nxt::renderer;

    const std::array<float, 3> blueRedLow = colormapTexel(ColormapPreset::BlueRed, 0.0f);
    CHECK(blueRedLow[0] == doctest::Approx(0.0f));
    CHECK(blueRedLow[1] == doctest::Approx(0.0f));
    CHECK(blueRedLow[2] == doctest::Approx(1.0f));
    const std::array<float, 3> blueRedHigh = colormapTexel(ColormapPreset::BlueRed, 1.0f);
    CHECK(blueRedHigh[0] == doctest::Approx(1.0f));
    CHECK(blueRedHigh[1] == doctest::Approx(0.0f));
    CHECK(blueRedHigh[2] == doctest::Approx(0.0f));

    const std::array<float, 3> blackLow = colormapTexel(ColormapPreset::Blackbody, 0.0f);
    CHECK(blackLow[0] == doctest::Approx(0.0f));
    CHECK(blackLow[1] == doctest::Approx(0.0f));
    CHECK(blackLow[2] == doctest::Approx(0.0f));
    const std::array<float, 3> blackHigh = colormapTexel(ColormapPreset::Blackbody, 1.0f);
    CHECK(blackHigh[0] == doctest::Approx(1.0f));
    CHECK(blackHigh[1] == doctest::Approx(1.0f));
    CHECK(blackHigh[2] == doctest::Approx(1.0f));

    const std::array<float, 3> gray = colormapTexel(ColormapPreset::Grayscale, 0.25f);
    CHECK(gray[0] == doctest::Approx(0.25f));
    CHECK(gray[1] == doctest::Approx(0.25f));
    CHECK(gray[2] == doctest::Approx(0.25f));

    const std::array<float, 3> viridisLow = colormapTexel(ColormapPreset::Viridis, 0.0f);
    CHECK(viridisLow[0] == doctest::Approx(0.267f));
    CHECK(viridisLow[1] == doctest::Approx(0.005f));
    CHECK(viridisLow[2] == doctest::Approx(0.329f));
    const std::array<float, 3> viridisHigh = colormapTexel(ColormapPreset::Viridis, 1.0f);
    CHECK(viridisHigh[0] == doctest::Approx(0.993f));
    CHECK(viridisHigh[1] == doctest::Approx(0.906f));
    CHECK(viridisHigh[2] == doctest::Approx(0.144f));

    for (std::uint32_t index = 0; index < kColormapPresetCount; ++index) {
        const auto preset = static_cast<ColormapPreset>(index);
        for (int sample = 0; sample <= 16; ++sample) {
            const float t = static_cast<float>(sample) / 16.0f;
            const std::array<float, 3> texel = colormapTexel(preset, t);
            CHECK(texel == colormapTexel(preset, t));
            for (const float channel : texel) {
                CHECK(channel >= 0.0f);
                CHECK(channel <= 1.0f);
            }
        }
        const std::array<float, 3> low = colormapTexel(preset, -5.0f);
        const std::array<float, 3> clampedLow = colormapTexel(preset, 0.0f);
        const std::array<float, 3> high = colormapTexel(preset, 5.0f);
        const std::array<float, 3> clampedHigh = colormapTexel(preset, 1.0f);
        CHECK(low == clampedLow);
        CHECK(high == clampedHigh);
    }
}

TEST_CASE("transfer function presets generate deterministic LUTs and hashes (6-C3)") {
    using namespace nxt::renderer;

    std::vector<std::uint64_t> hashes;
    for (std::uint32_t index = 0; index < kTransferFunctionPresetCount; ++index) {
        const auto preset = static_cast<TransferFunctionPreset>(index);
        const TransferFunctionModel model = transferFunctionPresetModel(preset);
        INFO("preset: " << transferFunctionPresetName(preset));
        CHECK(validateTransferFunctionModel(model).ok());
        CHECK(model.range.minValue == doctest::Approx(0.0f));
        CHECK(model.range.maxValue == doctest::Approx(1.0f));
        CHECK(model.lutWidth == kTransferFunctionDefaultLutWidth);
        CHECK(model.texelColor == (preset == TransferFunctionPreset::Texel));
        CHECK(model.controlPoints.size() >= kTransferFunctionMinControlPoints);
        CHECK(model.controlPoints.size() <= kTransferFunctionMaxControlPoints);

        const TransferFunctionLutResult first = generateTransferFunctionLut(model);
        const TransferFunctionLutResult second = generateTransferFunctionLut(model);
        REQUIRE(first.ok());
        REQUIRE(second.ok());
        CHECK(first.lut.width == kTransferFunctionDefaultLutWidth);
        CHECK(first.lut.texels.size() == static_cast<std::size_t>(kTransferFunctionDefaultLutWidth) *
                                             kTransferFunctionChannels);
        CHECK(first.lut == second.lut);
        CHECK(first.lut.hash != 0u);
        CHECK(first.lut.hash == hashTransferFunctionLut(first.lut.texels));
        CHECK(hashTransferFunctionModel(model) == hashTransferFunctionModel(model));
        for (const float channel : first.lut.texels) {
            CHECK(channel >= 0.0f);
            CHECK(channel <= 1.0f);
        }
        hashes.push_back(first.lut.hash);
    }

    for (std::size_t i = 0; i < hashes.size(); ++i) {
        for (std::size_t j = i + 1u; j < hashes.size(); ++j) {
            CHECK(hashes[i] != hashes[j]);
        }
    }

    const TransferFunctionModel custom = [] {
        TransferFunctionModel model{};
        model.range = TransferFunctionRange{.minValue = -5.0f, .maxValue = 5.0f};
        model.lutWidth = 512u;
        model.colormap = ColormapPreset::Viridis;
        model.controlPoints = {
            TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
            TransferFunctionControlPoint{.position = 0.25f, .opacity = 0.2f},
            TransferFunctionControlPoint{.position = 0.75f, .opacity = 0.9f},
            TransferFunctionControlPoint{.position = 1.0f, .opacity = 1.0f},
        };
        return model;
    }();
    CHECK(validateTransferFunctionModel(custom).ok());
    const TransferFunctionLutResult customLut = generateTransferFunctionLut(custom);
    REQUIRE(customLut.ok());
    CHECK(customLut.lut.width == 512u);
    CHECK(customLut.lut.texels.size() == 512u * kTransferFunctionChannels);

    std::vector<float> rangeOut(16u * kTransferFunctionChannels, 0.0f);
    CHECK(generateTransferFunctionLutRange(custom, 512u, 32u, 16u, rangeOut).ok());
    for (std::size_t i = 0; i < rangeOut.size(); ++i) {
        CHECK(rangeOut[i] == doctest::Approx(customLut.lut.texels[(32u * kTransferFunctionChannels) + i]));
    }
    CHECK(codeOf(generateTransferFunctionLutRange(custom, 8u, 0u, 4u, rangeOut).code) ==
          codeOf(TransferFunctionErrorCode::InvalidLutWidth));
    CHECK(codeOf(generateTransferFunctionLutRange(custom, 512u, 510u, 4u, rangeOut).code) ==
          codeOf(TransferFunctionErrorCode::InvalidLutWidth));
    std::vector<float> tooSmall(4u, 0.0f);
    CHECK(codeOf(generateTransferFunctionLutRange(custom, 512u, 0u, 4u, tooSmall).code) ==
          codeOf(TransferFunctionErrorCode::InvalidLutWidth));

    TransferFunctionModel invalid = custom;
    invalid.range = TransferFunctionRange{.minValue = 1.0f, .maxValue = 1.0f};
    const TransferFunctionLutResult invalidLut = generateTransferFunctionLut(invalid);
    CHECK_FALSE(invalidLut.ok());
    CHECK(codeOf(invalidLut.error.code) == codeOf(TransferFunctionErrorCode::InvalidRange));
    CHECK(hashTransferFunctionModel(invalid) == 0u);
}

TEST_CASE("transfer function model serialization roundtrips presets and custom models (6-C3)") {
    using namespace nxt::renderer;

    for (std::uint32_t index = 0; index < kTransferFunctionPresetCount; ++index) {
        const auto preset = static_cast<TransferFunctionPreset>(index);
        const TransferFunctionModel model = transferFunctionPresetModel(preset);
        const std::string text = serializeTransferFunctionModel(model);
        INFO("preset: " << transferFunctionPresetName(preset));
        CHECK(text.starts_with("nxt-tf 1\n"));

        const TransferFunctionParseResult parsed = parseTransferFunctionModel(text);
        REQUIRE(parsed.ok());
        CHECK(parsed.model == model);
        CHECK(serializeTransferFunctionModel(parsed.model) == text);
        CHECK(hashTransferFunctionModel(parsed.model) == hashTransferFunctionModel(model));
        CHECK(hashTransferFunctionPreset(preset) == hashTransferFunctionModel(model));
        CHECK(generateTransferFunctionLut(parsed.model).lut == generateTransferFunctionLut(model).lut);
    }

    TransferFunctionModel custom{};
    custom.range = TransferFunctionRange{.minValue = -2.5f, .maxValue = 10.25f};
    custom.lutWidth = 512u;
    custom.colormap = ColormapPreset::Viridis;
    custom.controlPoints = {
        TransferFunctionControlPoint{.position = 0.0f, .opacity = 0.0f},
        TransferFunctionControlPoint{.position = 0.140625f, .opacity = 0.375f},
        TransferFunctionControlPoint{.position = 1.0f, .opacity = 0.875f},
    };
    const std::string customText = serializeTransferFunctionModel(custom);
    const TransferFunctionParseResult parsedCustom = parseTransferFunctionModel(customText);
    REQUIRE(parsedCustom.ok());
    CHECK(parsedCustom.model == custom);
    CHECK(serializeTransferFunctionModel(parsedCustom.model) == customText);
    CHECK(hashTransferFunctionModel(parsedCustom.model) == hashTransferFunctionModel(custom));
    CHECK(hashTransferFunctionModel(custom) != 0u);

    CHECK(codeOf(parseTransferFunctionModel("not-a-tf\n").error.code) ==
          codeOf(TransferFunctionErrorCode::ParseError));
    CHECK(codeOf(parseTransferFunctionModel("nxt-tf 1\nrange=0,1\n").error.code) ==
          codeOf(TransferFunctionErrorCode::ParseError));
    const std::string duplicateKey =
        "nxt-tf 1\nrange=0,1\nrange=0,1\nlut=256\ncolormap=blue-red\ntexel=off\npoints=0,0;1,1\n";
    CHECK(codeOf(parseTransferFunctionModel(duplicateKey).error.code) ==
          codeOf(TransferFunctionErrorCode::ParseError));
    const std::string unknownColormap =
        "nxt-tf 1\nrange=0,1\nlut=256\ncolormap=rainbow\ntexel=off\npoints=0,0;1,1\n";
    CHECK(codeOf(parseTransferFunctionModel(unknownColormap).error.code) ==
          codeOf(TransferFunctionErrorCode::UnknownColormap));
    const std::string badLut = "nxt-tf 1\nrange=0,1\nlut=4\ncolormap=blue-red\ntexel=off\npoints=0,0;1,1\n";
    CHECK(codeOf(parseTransferFunctionModel(badLut).error.code) ==
          codeOf(TransferFunctionErrorCode::InvalidLutWidth));
    const std::string badRange = "nxt-tf 1\nrange=2,1\nlut=256\ncolormap=blue-red\ntexel=off\npoints=0,0;1,1\n";
    CHECK(codeOf(parseTransferFunctionModel(badRange).error.code) ==
          codeOf(TransferFunctionErrorCode::InvalidRange));
    const std::string badOrder =
        "nxt-tf 1\nrange=0,1\nlut=256\ncolormap=blue-red\ntexel=off\npoints=0.5,0;0.5,1\n";
    CHECK(codeOf(parseTransferFunctionModel(badOrder).error.code) ==
          codeOf(TransferFunctionErrorCode::ControlPointOrder));
    const std::string badPoints =
        "nxt-tf 1\nrange=0,1\nlut=256\ncolormap=blue-red\ntexel=off\npoints=0,0;bad\n";
    CHECK(codeOf(parseTransferFunctionModel(badPoints).error.code) ==
          codeOf(TransferFunctionErrorCode::ParseError));
}
