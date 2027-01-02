#include <algorithm>
#include <nxt/assets/dataset/dataset_volume_mapping.hpp>

namespace nxt::assets::dataset {

float normalizeDatasetScalar(float value, const DatasetMetadata& metadata) noexcept {
    const float span = metadata.valueSpan();
    if (!(span > 0.0f)) {
        return kDatasetConstantNormalizedValue;
    }
    const float normalized = (value - metadata.valueMin) / span;
    return std::clamp(normalized, 0.0f, 1.0f);
}

std::size_t mapDatasetVolumeRange(const CpuDataset& dataset, std::uint32_t targetSize, std::uint64_t firstVoxel,
                                  std::uint64_t voxelCount, std::span<float> outRgba) noexcept {
    if ((targetSize == 0u) || (voxelCount == 0u)) {
        return 0u;
    }

    const DatasetMetadata& metadata = dataset.metadata;
    const std::uint64_t sourceDimsX = metadata.dims[0];
    const std::uint64_t sourceDimsY = metadata.dims[1];
    const std::uint64_t sourceDimsZ = metadata.dims[2];
    const std::uint64_t sourceVoxelCount = sourceDimsX * sourceDimsY * sourceDimsZ;
    if ((sourceDimsX == 0u) || (sourceDimsY == 0u) || (sourceDimsZ == 0u) ||
        (dataset.samples.size() < sourceVoxelCount)) {
        return 0u;
    }

    const std::uint64_t targetVoxelCount = datasetVolumeVoxelCount(targetSize);
    if (firstVoxel >= targetVoxelCount) {
        return 0u;
    }
    const std::uint64_t available = targetVoxelCount - firstVoxel;
    const std::uint64_t requested = std::min(voxelCount, available);
    if (outRgba.size() < (requested * kDatasetVolumeChannels)) {
        return 0u;
    }

    const std::uint64_t size = targetSize;
    const std::uint64_t sliceSize = size * size;
    for (std::uint64_t offset = 0; offset < requested; ++offset) {
        const std::uint64_t targetIndex = firstVoxel + offset;
        const std::uint64_t tx = targetIndex % size;
        const std::uint64_t ty = (targetIndex / size) % size;
        const std::uint64_t tz = targetIndex / sliceSize;

        const std::uint64_t sx = (tx * sourceDimsX) / size;
        const std::uint64_t sy = (ty * sourceDimsY) / size;
        const std::uint64_t sz = (tz * sourceDimsZ) / size;
        const std::uint64_t sourceIndex = sx + (sourceDimsX * (sy + (sourceDimsY * sz)));

        const float density = normalizeDatasetScalar(dataset.samples[sourceIndex], metadata);
        const std::size_t outBase = static_cast<std::size_t>(offset) * kDatasetVolumeChannels;
        outRgba[outBase + 0u] = density;
        outRgba[outBase + 1u] = density;
        outRgba[outBase + 2u] = density;
        outRgba[outBase + 3u] = density;
    }
    return static_cast<std::size_t>(requested);
}

std::vector<float> makeDatasetVolumeData(const CpuDataset& dataset, std::uint32_t targetSize) {
    if (targetSize == 0u) {
        return {};
    }
    const std::uint64_t voxelCount = datasetVolumeVoxelCount(targetSize);
    std::vector<float> output(static_cast<std::size_t>(voxelCount) * kDatasetVolumeChannels, 0.0f);
    const std::size_t written = mapDatasetVolumeRange(dataset, targetSize, 0, voxelCount, output);
    if (written != voxelCount) {
        return {};
    }
    return output;
}

} // namespace nxt::assets::dataset
