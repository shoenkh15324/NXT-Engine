#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <nxt/assets/dataset/data_parameter.hpp>
#include <set>
#include <string>
#include <string_view>

namespace {

using namespace nxt::assets::dataset;

int errorCode(DataParameterErrorCode code) {
    return static_cast<int>(code);
}

int applyClass(DataParameterApplyClass value) {
    return static_cast<int>(value);
}

int typeCode(DataParameterType value) {
    return static_cast<int>(value);
}

int idCode(DataParameterId value) {
    return static_cast<int>(value);
}

} // namespace

TEST_CASE("data parameter catalog fixes keys types defaults apply classes and validation rules (6-C5)") {
    using namespace nxt::assets::dataset;

    CHECK(kDataParameterCount == 18u);
    const auto descriptors = dataParameterDescriptors();
    REQUIRE(descriptors.size() == kDataParameterCount);

    std::set<std::string> keys;
    for (std::size_t index = 0; index < descriptors.size(); ++index) {
        const DataParameterDescriptor& descriptor = descriptors[index];
        INFO("key: " << descriptor.key);
        CHECK(idCode(descriptor.id) == static_cast<int>(index));
        CHECK_FALSE(descriptor.key.empty());
        CHECK(descriptor.key.starts_with("nxt."));
        CHECK(keys.insert(std::string{descriptor.key}).second);
        CHECK_FALSE(descriptor.labelKey.empty());
        CHECK_FALSE(descriptor.description.empty());
        CHECK(typeCode(descriptor.type) < typeCode(DataParameterType::Count));
        CHECK(applyClass(descriptor.applyClass) < applyClass(DataParameterApplyClass::Count));
        CHECK(validateDataParameterValue(descriptor, descriptor.defaultValue).ok());

        const DataParameterDescriptor* found = findDataParameterDescriptor(descriptor.id);
        REQUIRE(found != nullptr);
        CHECK(found->key == descriptor.key);
        const DataParameterDescriptor* byKey = findDataParameterDescriptorByKey(descriptor.key);
        REQUIRE(byKey != nullptr);
        CHECK(idCode(byKey->id) == idCode(descriptor.id));
    }
    CHECK(findDataParameterDescriptor(DataParameterId::Count) == nullptr);
    CHECK(findDataParameterDescriptorByKey("nxt.unknown") == nullptr);

    const auto* tf = findDataParameterDescriptor(DataParameterId::TransferFunctionPreset);
    REQUIRE(tf != nullptr);
    CHECK(tf->key == "nxt.tf.preset");
    CHECK(typeCode(tf->type) == typeCode(DataParameterType::Enum));
    CHECK(applyClass(tf->applyClass) == applyClass(DataParameterApplyClass::Live));
    CHECK(std::get<std::string>(tf->defaultValue) == "blue-red");
    CHECK(tf->options.size() == 7u);

    const auto* colormap = findDataParameterDescriptor(DataParameterId::ColormapPreset);
    REQUIRE(colormap != nullptr);
    CHECK(colormap->key == "nxt.tf.colormap");
    CHECK(std::get<std::string>(colormap->defaultValue) == "blue-red");
    CHECK(colormap->options.size() == 4u);

    const auto* resolution = findDataParameterDescriptor(DataParameterId::VolumeSize);
    REQUIRE(resolution != nullptr);
    CHECK(applyClass(resolution->applyClass) == applyClass(DataParameterApplyClass::Rebuild));
    CHECK(resolution->range.bounded);
    CHECK(resolution->range.minValue == doctest::Approx(8.0));
    CHECK(resolution->range.maxValue == doctest::Approx(128.0));
    CHECK(std::get<std::int64_t>(resolution->defaultValue) == 32);

    const auto* steps = findDataParameterDescriptor(DataParameterId::RayMarchSteps);
    REQUIRE(steps != nullptr);
    CHECK(applyClass(steps->applyClass) == applyClass(DataParameterApplyClass::Live));
    CHECK(std::get<std::int64_t>(steps->defaultValue) == 64);

    CHECK(findDataParameterDescriptor(DataParameterId::DensityScale)->key == "nxt.volume.densityScale");
    CHECK(findDataParameterDescriptor(DataParameterId::Absorption)->key == "nxt.volume.absorption");
    CHECK(findDataParameterDescriptor(DataParameterId::Scattering)->key == "nxt.volume.scattering");
    CHECK(findDataParameterDescriptor(DataParameterId::ClippingEnabled)->key == "nxt.volume.clipping.enabled");
    CHECK(findDataParameterDescriptor(DataParameterId::ClippingBoxMin)->key == "nxt.volume.clipping.boxMin");
    CHECK(findDataParameterDescriptor(DataParameterId::SamplingQuality)->key == "nxt.volume.samplingQuality");
    CHECK(applyClass(findDataParameterDescriptor(DataParameterId::SamplingQuality)->applyClass) ==
          applyClass(DataParameterApplyClass::Live));
}

TEST_CASE("data parameter validation rejects type range enum vector and cross-field errors (6-C5)") {
    using namespace nxt::assets::dataset;

    const auto* steps = findDataParameterDescriptor(DataParameterId::RayMarchSteps);
    const auto* scale = findDataParameterDescriptor(DataParameterId::DensityScale);
    const auto* tf = findDataParameterDescriptor(DataParameterId::TransferFunctionPreset);
    const auto* normal = findDataParameterDescriptor(DataParameterId::ClippingPlaneNormal);
    REQUIRE(steps != nullptr);
    REQUIRE(scale != nullptr);
    REQUIRE(tf != nullptr);
    REQUIRE(normal != nullptr);

    CHECK(errorCode(validateDataParameterValue(*steps, std::int64_t{8}).code) ==
          errorCode(DataParameterErrorCode::None));
    CHECK(errorCode(validateDataParameterValue(*steps, std::int64_t{512}).code) ==
          errorCode(DataParameterErrorCode::None));
    CHECK(errorCode(validateDataParameterValue(*steps, std::int64_t{7}).code) ==
          errorCode(DataParameterErrorCode::OutOfRange));
    CHECK(errorCode(validateDataParameterValue(*steps, std::int64_t{513}).code) ==
          errorCode(DataParameterErrorCode::OutOfRange));
    CHECK(errorCode(validateDataParameterValue(*steps, 64.0).code) ==
          errorCode(DataParameterErrorCode::TypeMismatch));

    CHECK(errorCode(validateDataParameterValue(*scale, std::numeric_limits<double>::quiet_NaN()).code) ==
          errorCode(DataParameterErrorCode::NonFiniteValue));
    CHECK(errorCode(validateDataParameterValue(*scale, std::numeric_limits<double>::infinity()).code) ==
          errorCode(DataParameterErrorCode::NonFiniteValue));
    CHECK(errorCode(validateDataParameterValue(*scale, -0.1).code) ==
          errorCode(DataParameterErrorCode::OutOfRange));
    CHECK(errorCode(validateDataParameterValue(*tf, std::string{"rainbow"}).code) ==
          errorCode(DataParameterErrorCode::InvalidEnum));
    CHECK(errorCode(validateDataParameterValue(*normal, DataParameterVec3{0.0, 0.0, 0.0}).code) ==
          errorCode(DataParameterErrorCode::InvalidVector));
    CHECK(errorCode(validateDataParameterValue(*normal, DataParameterVec3{0.0, 1.0, 0.0}).code) ==
          errorCode(DataParameterErrorCode::None));

    DataParameterState state;
    CHECK_FALSE(state.set(DataParameterId::NormalizationMin, double{2.0}).ok());
    CHECK(std::get<double>(state.value(DataParameterId::NormalizationMin)) == 0.0);
    CHECK(state.set(DataParameterId::NormalizationMax, double{4.0}).ok());
    CHECK(state.set(DataParameterId::NormalizationMin, double{2.0}).ok());
    CHECK_FALSE(state.set(DataParameterId::NormalizationMax, double{2.0}).ok());

    CHECK(state.set(DataParameterId::ClippingBoxMax, DataParameterVec3{0.0, 0.0, 0.0}).ok());
    CHECK(state.set(DataParameterId::ClippingBoxMin, DataParameterVec3{0.0, 0.0, 0.0}).ok());
    CHECK_FALSE(state.set(DataParameterId::ClippingBoxMin, DataParameterVec3{1.0, 0.0, 0.0}).ok());
    CHECK(std::get<DataParameterVec3>(state.value(DataParameterId::ClippingBoxMin)) ==
          DataParameterVec3{0.0, 0.0, 0.0});
}

TEST_CASE("data parameter text parsing and serialization round-trip deterministically (6-C5)") {
    using namespace nxt::assets::dataset;

    const auto* boolean = findDataParameterDescriptor(DataParameterId::NormalizationClamp);
    const auto* integer = findDataParameterDescriptor(DataParameterId::RayMarchSteps);
    const auto* number = findDataParameterDescriptor(DataParameterId::DensityScale);
    const auto* vector = findDataParameterDescriptor(DataParameterId::ClippingPlaneNormal);
    const auto* enumeration = findDataParameterDescriptor(DataParameterId::TransferFunctionPreset);
    REQUIRE(boolean != nullptr);
    REQUIRE(integer != nullptr);
    REQUIRE(number != nullptr);
    REQUIRE(vector != nullptr);
    REQUIRE(enumeration != nullptr);

    DataParameterValue value{};
    CHECK(parseDataParameterValue(*boolean, "off", value).ok());
    CHECK(std::get<bool>(value) == false);
    CHECK(parseDataParameterValue(*boolean, "on", value).ok());
    CHECK(std::get<bool>(value) == true);
    CHECK(errorCode(parseDataParameterValue(*boolean, "maybe", value).code) ==
          errorCode(DataParameterErrorCode::ParseError));

    CHECK(parseDataParameterValue(*integer, "128", value).ok());
    CHECK(std::get<std::int64_t>(value) == 128);
    CHECK(errorCode(parseDataParameterValue(*integer, "0", value).code) ==
          errorCode(DataParameterErrorCode::OutOfRange));
    CHECK(errorCode(parseDataParameterValue(*integer, "many", value).code) ==
          errorCode(DataParameterErrorCode::ParseError));

    CHECK(parseDataParameterValue(*number, "1.5", value).ok());
    CHECK(std::get<double>(value) == doctest::Approx(1.5));
    CHECK(errorCode(parseDataParameterValue(*number, "nan", value).code) ==
          errorCode(DataParameterErrorCode::NonFiniteValue));

    CHECK(parseDataParameterValue(*vector, "0,1,0", value).ok());
    CHECK(std::get<DataParameterVec3>(value) == DataParameterVec3{0.0, 1.0, 0.0});
    CHECK(errorCode(parseDataParameterValue(*vector, "0,1", value).code) ==
          errorCode(DataParameterErrorCode::ParseError));

    CHECK(parseDataParameterValue(*enumeration, "bone", value).ok());
    CHECK(std::get<std::string>(value) == "bone");
    CHECK(errorCode(parseDataParameterValue(*enumeration, "rainbow", value).code) ==
          errorCode(DataParameterErrorCode::InvalidEnum));

    DataParameterState state;
    REQUIRE(state.set(DataParameterId::NormalizationMin, double{-2.0}).ok());
    REQUIRE(state.set(DataParameterId::NormalizationMax, double{6.0}).ok());
    REQUIRE(state.set(DataParameterId::RayMarchSteps, std::int64_t{128}).ok());
    REQUIRE(state.set(DataParameterId::ColormapPreset, std::string{"viridis"}).ok());
    REQUIRE(state.set(DataParameterId::ClippingEnabled, true).ok());
    REQUIRE(state.set(DataParameterId::ClippingPlaneNormal, DataParameterVec3{0.0, 1.0, 0.0}).ok());

    const std::string serialized = serializeDataParameterState(state);
    CHECK(serialized.starts_with("nxt-data-parameters 1\n"));
    CHECK(serialized.find("nxt.data.normalization.min=-2\n") != std::string::npos);
    CHECK(serialized.find("nxt.volume.rayMarchSteps=128\n") != std::string::npos);
    CHECK(serialized.find("nxt.tf.colormap=viridis\n") != std::string::npos);
    CHECK(serialized.find("nxt.volume.clipping.planeNormal=0,1,0\n") != std::string::npos);

    const DataParameterParseResult parsed = parseDataParameterState(serialized);
    REQUIRE(parsed.ok());
    CHECK(serializeDataParameterState(parsed.state) == serialized);

    const DataParameterParseResult wrongVersion = parseDataParameterState("nxt-data-parameters 2\n");
    CHECK(errorCode(wrongVersion.error.code) == errorCode(DataParameterErrorCode::VersionMismatch));
    const DataParameterParseResult unknown =
        parseDataParameterState("nxt-data-parameters 1\nnxt.unknown=1\n");
    CHECK(errorCode(unknown.error.code) == errorCode(DataParameterErrorCode::UnknownParameter));
    const DataParameterParseResult missing = parseDataParameterState("nxt-data-parameters 1\n");
    CHECK(errorCode(missing.error.code) == errorCode(DataParameterErrorCode::ParseError));
}

TEST_CASE("data parameter provider applies callback and keeps state on rejection (6-C5)") {
    using namespace nxt::assets::dataset;

    DataParameterProvider provider;
    DataParameterValue value{};
    REQUIRE(provider.read(DataParameterId::RayMarchSteps, value).ok());
    CHECK(std::get<std::int64_t>(value) == 64);

    CHECK(provider.write(DataParameterId::RayMarchSteps, std::int64_t{128}).ok());
    REQUIRE(provider.read(DataParameterId::RayMarchSteps, value).ok());
    CHECK(std::get<std::int64_t>(value) == 128);
    CHECK(provider.write(DataParameterId::RayMarchSteps, std::int64_t{4}).ok() == false);

    CHECK(provider.readByKey("nxt.tf.colormap", value).ok());
    CHECK(std::get<std::string>(value) == "blue-red");
    CHECK(provider.writeByKey("nxt.tf.colormap", std::string{"viridis"}).ok());
    CHECK(errorCode(provider.writeByKey("nxt.unknown", std::string{"x"}).code) ==
          errorCode(DataParameterErrorCode::UnknownParameter));

    int callbackCalls = 0;
    DataParameterProvider applied(
        DataParameterState{},
        [&callbackCalls](DataParameterId id, const DataParameterValue& candidate) {
            ++callbackCalls;
            if (id == DataParameterId::RayMarchSteps) {
                const auto* steps = std::get_if<std::int64_t>(&candidate);
                if ((steps != nullptr) && (*steps > 256)) {
                    return DataParameterError{.code = DataParameterErrorCode::ApplyRejected, .id = id};
                }
            }
            return DataParameterError{};
        });
    CHECK(applied.write(DataParameterId::RayMarchSteps, std::int64_t{128}).ok());
    CHECK(callbackCalls == 1);
    CHECK(std::get<std::int64_t>(applied.state().value(DataParameterId::RayMarchSteps)) == 128);

    CHECK(errorCode(applied.write(DataParameterId::RayMarchSteps, std::int64_t{512}).code) ==
          errorCode(DataParameterErrorCode::ApplyRejected));
    CHECK(callbackCalls == 2);
    CHECK(std::get<std::int64_t>(applied.state().value(DataParameterId::RayMarchSteps)) == 128);

    CHECK(applied.sync(DataParameterId::DensityScale, double{2.0}).ok());
    CHECK(callbackCalls == 2);
    CHECK(formatDataParameterValue(applied.state().value(DataParameterId::DensityScale)) == "2");
}
