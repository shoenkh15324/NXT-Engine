#pragma once

#include <cstdint>
#include <memory>
#include <nxt/ui/ui_types.hpp>
#include <string>
#include <vector>

namespace nxt::ui {

/// @brief 백엔드가 소유하는 폰트 아틀라스의 RGBA8 픽셀이다.
struct UiFontAtlas {
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::vector<std::uint8_t> rgba{};

    [[nodiscard]]
    bool valid() const noexcept {
        return (width > 0) && (height > 0) && (rgba.size() == static_cast<std::size_t>(width) * height * 4u);
    }
};

struct UiBackendDesc {
    std::uint32_t displayWidth{0};
    std::uint32_t displayHeight{0};
    float contentScale{1.0f};
    float baseFontSize{16.0f};
    std::string fontPath{};
};

/// @brief UI 라이브러리와의 경계를 숨기는 백엔드 인터페이스이다.
class UiBackend {
public:
    virtual ~UiBackend() = default;

    [[nodiscard]]
    virtual bool initialize(const UiBackendDesc& desc) = 0;

    [[nodiscard]]
    virtual const UiFontAtlas& fontAtlas() const noexcept = 0;

    /// @brief 입력을 반영하고 프레임 UI를 구성한다.
    virtual void beginFrame(const UiFrameInput& input) = 0;

    /// @brief 현재 프레임의 draw 데이터를 중립 형식으로 내보낸다.
    virtual void buildDrawData(UiDrawData& out) = 0;
};

/// @brief 빌드 설정에 따라 기본 백엔드를 만든다. UI off 빌드면 nullptr이다.
[[nodiscard]]
std::unique_ptr<UiBackend> createDefaultUiBackend();

} // namespace nxt::ui
