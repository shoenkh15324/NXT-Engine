#pragma once

#include <cstdint>

namespace nxt::graphics::rhi {

/// @brief 렌더 타겟이나 이미지의 크기이다. 픽셀 단위이다.
struct Extent2D {
    /// @brief 가로 길이.
    std::uint32_t width = 0;

    /// @brief 세로 길이.
    std::uint32_t height = 0;
};

/// @brief 이미지 안의 2차원 위치이다. 픽셀 단위이다.
struct Offset2D {
    /// @brief 가로 위치.
    std::uint32_t x = 0;

    /// @brief 세로 위치.
    std::uint32_t y = 0;
};

/// @brief 렌더 영역 안의 scissor 사각형이다. 픽셀 단위이다.
struct ScissorRect {
    std::int32_t x{0};
    std::int32_t y{0};
    std::uint32_t width{0};
    std::uint32_t height{0};
};

/// @brief 3차원 이미지(볼륨 텍스처)나 3D 복사 영역의 크기이다. 복셀 단위이다.
struct Extent3D {
    /// @brief 가로 길이.
    std::uint32_t width = 0;

    /// @brief 세로 길이.
    std::uint32_t height = 0;

    /// @brief 깊이(슬라이스 수)이다. 2차원 복사 영역에서는 1이다.
    std::uint32_t depth = 1;
};

/// @brief 3차원 이미지 안의 위치이다. 복셀 단위이다.
struct Offset3D {
    /// @brief 가로 위치.
    std::uint32_t x = 0;

    /// @brief 세로 위치.
    std::uint32_t y = 0;

    /// @brief 깊이 위치.
    std::uint32_t z = 0;
};

} // namespace nxt::graphics::rhi
