#include <doctest/doctest.h>
#include <filesystem>
#include <nxt/assets/dataset/dataset_reference.hpp>
#include <string>

namespace {

using namespace nxt::assets::dataset;

DatasetMetadata sampleMetadata() {
    DatasetMetadata metadata;
    metadata.sourcePath = "fixtures/dataset/scalar_4x3x2.csv";
    metadata.format = DatasetFormat::Csv;
    metadata.dims = {4u, 3u, 2u};
    metadata.scalarType = DatasetScalarType::Float32;
    metadata.channels = 1u;
    metadata.valueMin = -1.5f;
    metadata.valueMax = 4.25f;
    metadata.voxelSpacing = {0.5f, 0.5f, 1.0f};
    metadata.unit = "m";
    metadata.axisOrder = DatasetAxisOrder::Xyz;
    metadata.coordinateSystem = DatasetCoordinateSystem::RightHandedYUp;
    metadata.recommendedTransfer = "bone";
    metadata.formatVersion = 1u;
    metadata.fileBytes = 168u;
    metadata.contentHash = 0xc2481a7a447c86b4ULL;
    return metadata;
}

} // namespace

TEST_CASE("dataset reference summarizes metadata and matches only the same content (6-C5)") {
    using namespace nxt::assets::dataset;

    const DatasetMetadata metadata = sampleMetadata();
    const DatasetMetadataSummary summary = summarizeDatasetMetadata(metadata);
    CHECK(std::string{toString(summary.format)} == "csv");
    CHECK(summary.dims == std::array<std::uint32_t, 3>{4u, 3u, 2u});
    CHECK(std::string{toString(summary.scalarType)} == "float32");
    CHECK(summary.channels == 1u);
    CHECK(summary.valueMin == doctest::Approx(-1.5f));
    CHECK(summary.valueMax == doctest::Approx(4.25f));
    CHECK(summary.voxelSpacing == std::array<float, 3>{0.5f, 0.5f, 1.0f});
    CHECK(summary.unit == "m");
    CHECK(std::string{toString(summary.axisOrder)} == "xyz");
    CHECK(std::string{toString(summary.coordinateSystem)} == "right-handed-y-up");
    CHECK(summary.recommendedTransfer == "bone");
    CHECK(summary.formatVersion == 1u);
    CHECK(summary.fileBytes == 168u);
    CHECK(summary.contentHash == 0xc2481a7a447c86b4ULL);

    const DatasetReference reference = makeDatasetReference(metadata);
    CHECK(reference.schemaVersion == 1u);
    CHECK(reference.path == "fixtures/dataset/scalar_4x3x2.csv");
    CHECK(reference.contentHash == metadata.contentHash);
    CHECK(datasetReferenceMatches(reference, metadata));

    DatasetMetadata different = metadata;
    different.contentHash += 1u;
    CHECK_FALSE(datasetReferenceMatches(reference, different));

    DatasetMetadata differentDims = metadata;
    differentDims.dims = {4u, 3u, 3u};
    CHECK_FALSE(datasetReferenceMatches(reference, differentDims));
}

TEST_CASE("dataset reference serialization round-trips and rejects malformed text (6-C5)") {
    using namespace nxt::assets::dataset;

    const DatasetReference reference = makeDatasetReference(sampleMetadata());
    const std::string serialized = serializeDatasetReference(reference);
    CHECK(serialized.starts_with("nxt-dataset-ref 1\n"));
    CHECK(serialized.find("path=fixtures/dataset/scalar_4x3x2.csv\n") != std::string::npos);
    CHECK(serialized.find("format=csv\n") != std::string::npos);
    CHECK(serialized.find("dims=4,3,2\n") != std::string::npos);
    CHECK(serialized.find("hash=" + std::to_string(reference.contentHash) + "\n") != std::string::npos);

    const DatasetReferenceParseResult parsed = parseDatasetReference(serialized);
    REQUIRE(parsed.ok());
    CHECK(serializeDatasetReference(parsed.reference) == serialized);

    const DatasetReferenceParseResult version = parseDatasetReference("nxt-dataset-ref 2\n");
    CHECK(std::string{toString(version.error.code)} == "version_mismatch");
    const DatasetReferenceParseResult missing = parseDatasetReference("nxt-dataset-ref 1\npath=x\n");
    CHECK(std::string{toString(missing.error.code)} == "missing_field");
    const DatasetReferenceParseResult invalid = parseDatasetReference(
        "nxt-dataset-ref 1\npath=fixtures/dataset/a.csv\nhash=1\nformat=csv\ndims=4,3,2\n"
        "scalar=float32\nchannels=1\nvalueMin=0\nvalueMax=1\nspacing=1,1,1\nunit=\naxes=xyz\n"
        "coordinateSystem=right-handed-y-up\ntransfer=bone\nformatVersion=1\nfileBytes=42\n"
        "unknown=x\n");
    CHECK(std::string{toString(invalid.error.code)} == "invalid_field");
    CHECK(invalid.error.key == "unknown");
}

TEST_CASE("preset reference hashes parameter state and serializes source identity (6-C5)") {
    using namespace nxt::assets::dataset;

    DataParameterState state;
    const PresetReference first = makePresetReference("nxt.preset.science.bone", PresetSource::Builtin, state);
    CHECK(first.schemaVersion == 1u);
    CHECK(first.key == "nxt.preset.science.bone");
    CHECK(std::string{toString(first.source)} == "builtin");
    CHECK(first.parametersHash != 0u);

    REQUIRE(state.set(DataParameterId::RayMarchSteps, std::int64_t{128}).ok());
    const PresetReference second = makePresetReference("nxt.preset.science.bone", PresetSource::User, state);
    CHECK(second.parametersHash != first.parametersHash);

    const std::string serialized = serializePresetReference(second);
    CHECK(serialized.starts_with("nxt-preset-ref 1\n"));
    CHECK(serialized.find("source=user\n") != std::string::npos);
    const PresetReferenceParseResult parsed = parsePresetReference(serialized);
    REQUIRE(parsed.ok());
    CHECK(serializePresetReference(parsed.reference) == serialized);

    REQUIRE(presetSourceFromName("builtin").has_value());
    CHECK(std::string{toString(*presetSourceFromName("builtin"))} == "builtin");
    REQUIRE(presetSourceFromName("user").has_value());
    CHECK(std::string{toString(*presetSourceFromName("user"))} == "user");
    REQUIRE(presetSourceFromName("project").has_value());
    CHECK(std::string{toString(*presetSourceFromName("project"))} == "project");
    CHECK_FALSE(presetSourceFromName("unknown").has_value());
    CHECK(std::string{toString(parsePresetReference("nxt-preset-ref 1\nkey=x\nsource=builtin\n").error.code)} ==
          "missing_field");
    CHECK(std::string{toString(PresetSource::Project)} == "project");
    CHECK(std::string{toString(DatasetReferenceErrorCode::VersionMismatch)} == "version_mismatch");
}
