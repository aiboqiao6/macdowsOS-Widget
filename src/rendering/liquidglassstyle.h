#pragma once

#include <algorithm>
#include "shell/shellappearance.h"

// 所有玻璃表面共用光学参数；亮暗模式改变透光与反光，画质档位只控制采样密度。
namespace LiquidGlassStyle {
inline constexpr float kShapePower = 3.8f;
inline constexpr float kRefractionPower = 1.32f;
inline constexpr float kBlurRadius = 1.15f;
inline constexpr int kBlurIterations = 2;
inline constexpr float kNoiseAmount = 0.008f;
// DesignLibrary ClearSpec initializes the Dock material's backdrop scale to one quarter.
inline constexpr float kDockBackdropScale = 0.25f;
// AppKit material 24 / 5 CABackdropLayer.scale, verified on 26B131.
inline constexpr float kMenuBackdropScale = 0.125f;

struct DockRefraction {
    float innerHeight;
    float innerAmount;
    float outerHeight;
    float outerAmount;
    // Resolved V2 thresholds use the same logical-point distance as the lobes.
    float outerDistance0;
    float outerDistance1;
    float outerOpacity;
};

// DesignLibrary ClearSpec supplies these ranges. DockRecipe.Other replaces the
// normalized coefficients. The shelf is one SDF element, so both distance
// inputs use its short side. The user setting scales the resolved amounts.
inline constexpr DockRefraction dockRefraction(float shelfDepth, float power, bool dark)
{
    const float strength = power / kRefractionPower;
    const float innerHeight = (dark ? 0.08f : 0.127f) * shelfDepth;
    const float innerAmount = (dark ? -0.18f : -0.42f) * shelfDepth;
    return {std::min(20.0f, innerHeight),
            std::max(-60.0f, innerAmount) * strength,
            0.13f * shelfDepth,
            0.42f * shelfDepth * strength,
            -1.0f, 0.0f, 0.20f};
}
// 26B131 ControlCenterRecipe.IdiomModifier -> mac (0x195f0ad5c).
// Resolved against Spec/Refraction offsets from the native Swift runtime.
inline constexpr float kControlCenterBackdropScale = .25f;
inline constexpr float kControlCenterBlurRadius = 4.f;
struct ControlCenterOptics {
    float innerHeight, innerAmount, outerHeight, outerAmount, outerOpacity;
    float black, white, saturation;
};
inline constexpr ControlCenterOptics controlCenterOptics(float innerDepth, float outerDepth, float power, bool v2 = true) {
    const float strength = power / kRefractionPower;
    return {std::min(25.f, (v2 ? .225f : .3125f) * innerDepth),
            std::max(-80.f, (v2 ? -2.f : -2.5f) * innerDepth) * strength,
            .0357f * outerDepth, .0714f * outerDepth * strength, .1525f,
            .125f, .8f, v2 ? 1.2f : 1.3f};
}

struct MenuBackdropComposition {
    float saturation;
    float fillRed;
    float fillGreen;
    float fillBlue;
    float fillAlpha;
    float brightnessLimit;
};

// 26B131 NSMenuWindowManagerBackgroundView materials 24 / 5. Menu-bar
// menus use different saturation, fill alpha and darken/lighten limits.
inline constexpr MenuBackdropComposition menuBackdropComposition(bool dark, bool menuBar = false)
{
    if (menuBar)
        return dark ? MenuBackdropComposition{2.2f, 0.1569000185f, 0.1569000185f, 0.1569000185f,
                                              0.6999999881f, 0.125f}
                    : MenuBackdropComposition{2.1f, 0.9646000862f, 0.9648000002f, 0.9646000862f,
                                              0.7200000286f, 0.9300000668f};
    return dark ? MenuBackdropComposition{2.0f, 0.1569000185f, 0.1569000185f, 0.1569000185f,
                                          0.6000000238f, 0.1099999994f}
                : MenuBackdropComposition{2.0f, 0.9646000862f, 0.9648000002f, 0.9646000862f,
                                          0.6000000238f, 0.9449999928f};
}

inline float cardCornerRadius() { return float(ShellAppearance::number("widget.cornerRadius")); }
// 兼容旧调用点的别名；菜单不再持有独立材质预设。
inline constexpr float kMenuBlurRadius = kBlurRadius;
inline constexpr int kMenuBlurIterations = kBlurIterations;

// 材质样式决定表面的光学模型，画质档位只控制采样密度。
// 液态玻璃靠曲面折射、边缘反光和超椭圆轮廓形成透镜感；
// iOS 18 模糊靠高强度磨砂、整体饱和度提升和 1 像素亮线描边，表面是平的，没有折射。
// 编号会写入设置文件，新增样式只能追加在末尾。
enum class Style { LiquidGlass = 0, Ios18Blur = 1 };
inline constexpr Style kDefaultStyle = Style::LiquidGlass;
inline constexpr int kStyleCount = 2;

inline constexpr float menuBackdropScale(Style style, float renderScale)
{
    return style == Style::LiquidGlass ? kMenuBackdropScale : renderScale;
}

enum class Surface { Standard = 0, DesktopCard = 1, Gallery = 2, ContextMenu = 3, Alert = 4, Dock = 5 };
inline constexpr float kDefaultTransparency = 1.0f;
inline constexpr auto kTransparencySetting = "material/transparency";

// 样式预设。前五项是材质页可调的参数，其余由样式本身决定、不对外暴露：
// frost 是叠在磨砂之上的中性色洗强度，saturation 是背景饱和度倍率，
// hairline 是轮廓内 1 设备像素描边的不透明度，milk 是液态玻璃在亮色模式下抬成白色的强度。
struct StyleOptics {
    float opacity;
    float refraction;
    float blurRadius;
    int blurIterations;
    float noise;
    float frost;
    float saturation;
    float hairline;
    float milk;
};

// 亮色模式把表面抬成半透明白磨砂，卡片内容同时改用深色墨（见 widgets/cardink.h）；
// 暗色模式保留原来的深玻璃与浅色文字。
// 支持亮色底板的宿主通过 lightSurface 选用浅色洗色。
// iOS 18 的磨砂比液态玻璃重得多：更大的高斯半径配合三次迭代，
// 让壁纸只剩下明暗与色彩，这正是它在真机上的观感。
inline constexpr StyleOptics optics(Style style, bool dark, bool lightSurface = false)
{
    const bool white = lightSurface && !dark;
    if (style == Style::Ios18Blur) {
        if (dark)
            return StyleOptics{1.0f, 0.0f, 12.0f, 6, kNoiseAmount, 0.50f, 1.30f, 0.20f, 0.0f};
        return white
            ? StyleOptics{1.0f, 0.0f, 12.0f, 6, kNoiseAmount, 0.82f, 1.22f, 0.26f, 0.0f}
            : StyleOptics{1.0f, 0.0f, 12.0f, 6, kNoiseAmount, 0.44f, 1.36f, 0.30f, 0.0f};
    }
    return StyleOptics{1.0f, kRefractionPower, kBlurRadius, kBlurIterations, kNoiseAmount,
                       0.0f, 1.0f, 0.0f, white ? 0.72f : 0.0f};
}

// 设置文件只保存编号；越界或旧值一律回到默认样式。
inline constexpr Style styleFromIndex(int index)
{
    return index == int(Style::Ios18Blur) ? Style::Ios18Blur : kDefaultStyle;
}

inline constexpr int styleIndex(Style style)
{
    return static_cast<int>(style);
}

// 同一材质按圆角与短边的比例形成曲面；大面板有更宽的平面，避免整面透镜变形。
inline float curvature(float halfShortSide, float cornerRadius)
{
    if (cornerRadius <= 0.0f)
        return 1.0f;
    const float ratio = cornerRadius / std::max(halfShortSide, 1.0f);
    const float t = std::clamp((ratio - 0.07f) / 0.18f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
}
