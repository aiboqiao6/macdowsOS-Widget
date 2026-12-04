#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include "shell/shellappearance.h"

// 所有玻璃表面共用光学参数；亮暗模式改变透光与反光，画质档位只控制采样密度。
namespace LiquidGlassStyle {
inline constexpr float kShapePower = 3.8f;
inline constexpr float kRefractionPower = 1.32f;
inline constexpr float kBlurRadius = 1.15f;
inline constexpr float kFrostBlurRadius = 8.2f;
inline constexpr int kBlurIterations = 2;
inline constexpr float kNoiseAmount = 0.008f;
// Resolved Configuration.dock, size .medium, and DesignIdiom.mac on 26B131.
inline constexpr float kDockBackdropScale = .5f;
// The active AppKit _NSGlassEffectWindow uses regular glass, subvariant "menu".
inline constexpr float kMenuBackdropScale = .5f;
inline constexpr float kMenuGlassBlurRadius = 5.f;
inline constexpr float kMenuGlassFillBlurRadius = 8.f;
inline constexpr int kMenuShadowGutter = 24;

enum class DockGlassKind { Shelf, RoundLabel, CartoucheLabel };

// ECCartoucheGlassLayerController, size 1. The square rotates 45 degrees
// inside the same continuous SDF as the main label.
inline constexpr float kDockLabelRadius = 13.f;
inline constexpr float kDockLabelCartoucheSide = 16.f;
inline constexpr float kDockLabelCartoucheRadius = 2.5f;
inline constexpr float kDockLabelCartoucheInset = 4.f;
inline constexpr int kDockLabelCartoucheReserve = 8;
inline constexpr float kDockLabelCartoucheWidth = 15.f;
inline constexpr float kDockLabelCartoucheSmoothness = 25.f;
inline constexpr int kDockLabelShadowMargin = 16;

struct DockGlassFace {
    float black, white, saturation, maximumLuma, fillOpacity, fillLuma;
};
struct DockGlassOptics {
    float blurRadius;
    std::array<float, 4> blurOpacities, blurDistances;
    float innerHeight, innerAmount, outerHeight, outerAmount, outerOpacity;
    DockGlassFace face;
    float blurFillRadius = 0.f;
    float specularSpreadCosine = .258819045f;
    float highlightSpread = 1.523526993f;
    float highlightOpacity = 1.f;
    float shadowOpacity = 0.f;
    float ringShadowOpacity = 0.f;
};

// QuartzCore applies a 1.6 factor to the filter radius in the backdrop
// sampling coordinate space. The Windows host supplies the capture scale.
inline constexpr float glassBlurRadiusTexels(float filterRadius, float texelsPerPoint) {
    return 1.6f * filterRadius * texelsPerPoint;
}

inline DockGlassOptics dockGlassOptics(float power, float blurRadius, float transparency,
                                     bool dark, bool increasedContrast,
                                     DockGlassKind kind = DockGlassKind::Shelf)
{
    const float frost = 1.f - transparency;
    const float strength = power / kRefractionPower * transparency;
    const float userBlur = blurRadius / kBlurRadius;
    const float frostBlur = frost * kFrostBlurRadius;
    const float rimBlur = 1.f - .5f * transparency;
    if (kind == DockGlassKind::Shelf) {
        DockGlassFace face = dark ? DockGlassFace{.05f, .92f, 1.25f, .75f, .02f, 0.f}
                                  : DockGlassFace{.15f, .9f, 1.25f, 1.f, 0.f, 1.f};
        if (increasedContrast)
            face = dark ? DockGlassFace{.1f, .65f, .8f, .75f, .15f, 0.f}
                        : DockGlassFace{.125f, .7f, .8f, 1.f, .12f, 1.f};
        DockGlassOptics optics{1.5f * userBlur + frostBlur, {1.f, rimBlur, rimBlur, 1.f},
            {-83.f, -1.f, 0.f, 0.f}, 13.28f * transparency, -29.88f * strength, 0.f, 0.f,
            .2f * transparency, face};
        optics.highlightOpacity = increasedContrast ? .75f : 1.f;
        return optics;
    }

    // The two label recipes resolve the same face and differ at the inner lens.
    DockGlassFace face = dark ? DockGlassFace{.125f, 1.125f, 1.3f, .6f, 0.f, 0.f}
                              : DockGlassFace{.4f, 1.03f, 1.2f, .94f, .2f, 1.f};
    if (increasedContrast)
        face = dark ? DockGlassFace{.1f, .3f, .8f, .6f, .4f, .12f}
                    : DockGlassFace{.5f, 1.03f, .8f, .94f, .45f, 1.f};
    const float innerHeight = kind == DockGlassKind::CartoucheLabel ? 5.f : 12.f * transparency;
    return {5.f * userBlur + frostBlur, {frost, frost, rimBlur, 1.f},
            {-24.f, -1.f, 0.f, 0.f}, innerHeight, -24.f * strength, 16.f * transparency, 16.f * strength,
            .6f * transparency, face, 8.f, dark ? .258819045f : -.275637356f,
            1.396263402f, 1.f, .04f, .06f};
}
// Resolved SwiftUI notificationCenter glass with surfaceSize(.medium), 26B131.
// Sizes from 20 to 160 points share the same CAFilter geometry and blur inputs.
inline constexpr float kNotificationBackdropScale = .25f;
struct NotificationGlassOptics {
    float blurRadius, fillBlurRadius, fillBlurAmount;
    float black, white, tintOpacity;
    float refractionHeight, refractionAmount, refractionOpacity;
};

inline constexpr NotificationGlassOptics notificationGlassOptics(float power, bool dark,
                                                                  float subdued,
                                                                  float compactDepth = 0.f) {
    const float obscured = std::clamp(subdued, 0.f, 1.f);
    // Close buttons use the unforced size and were sampled at 20 and 24 points.
    const float blur = compactDepth > 0 ? 5.f : 10.f;
    return {blur * (1.f + obscured), 8.f, .675f,
            dark ? .05f * (1.f - obscured) : .2f,
            dark ? .8f : .95f - .07f * obscured,
            dark ? .05f : .1f,
            compactDepth > 0 ? .25f * compactDepth : 20.f,
            (compactDepth > 0 ? -.5f * compactDepth : -60.f) * (power / kRefractionPower),
            .6f - .18f * obscured};
}

// Resolved regular large glass from SwiftUICore on 26B131. The 56- and
// 500-point probes use the same filter inputs in each appearance.
inline constexpr float kSpotlightBackdropScale = .5f;
inline constexpr float kSpotlightBlurRadius = 5.f;
inline constexpr float kSpotlightFillBlurRadius = 8.f;
struct SpotlightContentLens {
    float refractionHeight, refractionAmount, refractionOffset;
    float aberrationHeight, aberrationAmount;
};
// QuartzCore glassForeground inputs measured with regular AppKit glass and
// explicit content lensing on 26B131.
inline constexpr SpotlightContentLens kSpotlightContentLens{16.f, -16.f, -3.3f, 6.6f, -5.f};
struct SpotlightFace {
    float black, white, saturation, maximumLuma;
};
inline constexpr SpotlightFace spotlightFace(bool dark) {
    return dark ? SpotlightFace{.08f, 1.125f, 1.3f, .45f}
                : SpotlightFace{.4f, .96f, 1.2f, .94f};
}

// 26B131 ControlCenterRecipe.IdiomModifier -> mac (0x195f0ad5c).
// Resolved against Spec/Refraction offsets from the native Swift runtime.
inline constexpr float kControlCenterBackdropScale = .5f;
inline constexpr float kControlCenterBlurRadius = 4.f;
// The explicit mac provider resolves this profile at the two refracted positions.
inline constexpr std::array<float, 4> kControlCenterBlurOpacities{1.f, .1f, .5f, 1.f};
inline constexpr std::array<float, 4> kControlCenterBlurDistances{-100.f, -1.f, 0.f, 0.f};
inline constexpr int kControlCenterMaxBlurLevels = 7;
inline constexpr float kControlCenterBlurKernelExtent = 3.9206759929656982f;
inline float controlCenterBlurRadiusTexels(float radius, float deviceScale) {
    return glassBlurRadiusTexels(std::max(0.f, radius) * kControlCenterBlurRadius / kBlurRadius,
                                 std::max(.001f, deviceScale) * kControlCenterBackdropScale);
}
inline float controlCenterBlurLod(float radiusTexels) {
    const float radius = std::max(0.f, radiusTexels);
    return std::max(0.f, std::log2(radius < 2.f ? 1.f + .5f * radius : radius));
}
inline int controlCenterBlurLevels(float radiusTexels) {
    return std::min(kControlCenterMaxBlurLevels, int(std::ceil(controlCenterBlurLod(radiusTexels))));
}
inline float controlCenterBlurSupport(float radiusTexels) {
    // Each level samples the previous one; include bilinear support as well as the native 13 taps.
    return (kControlCenterBlurKernelExtent + .5f) * (std::exp2(float(controlCenterBlurLevels(radiusTexels))) - 1.f);
}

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

// Face values returned by the explicit mac provider with Increase Contrast on 26B131.
inline ControlCenterOptics controlCenterAccessibleOptics(float innerDepth, float outerDepth, float power,
                                                        bool dark, bool increasedContrast) {
    auto result = controlCenterOptics(innerDepth, outerDepth, power);
    if (increasedContrast) {
        result.black = dark ? .1f : -.1f;
        result.white = dark ? .75f : 1.f;
        result.saturation = .8f;
    }
    return result;
}

struct GlassKeyFill {
    float spread, alpha;
};

inline constexpr float adaptiveKeyFillSpread(float depth) {
    return 1.396263402f + .174532925f * std::clamp((depth - 96.f) / 96.f, 0.f, 1.f);
}

inline constexpr GlassKeyFill controlCenterKeyFill(float depth, bool increasedContrast) {
    return {adaptiveKeyFillSpread(depth), increasedContrast ? .55f : 1.f};
}

// ClearSpec DarkSpecular + ControlCenterRecipe mac colorBias. AIR base SSA 31-106 / 827-853.
// The native Environment.pixelLength is 1/backingScale; convert to physical pixels once.
struct ControlCenterSpecular {
    float heightPixels, effectOffsetPixels, spreadCosine, amount, colorBias;
};
inline ControlCenterSpecular controlCenterSpecular(float deviceScale) {
    const float pixelLength = 1.f / std::max(.001f, deviceScale);
    const float height = pixelLength * (pixelLength < .5f ? 1.6f : 1.f) * deviceScale;
    return {height, -height, .25881904510252074f, .4f, -.3f};
}

struct MenuGlassOptics {
    float innerHeight, innerAmount, outerHeight, outerAmount;
    float blurReach, blurOpacity;
    float bleedRadius, bleedOpacity;
    float highlightSpread, shadowOpacity;
    SpotlightFace face;
};

// 26B131 live AppKit popup, measured from 34 to 250 points in light and dark.
inline constexpr MenuGlassOptics menuGlassOptics(float depth, bool dark) {
    const float reach = depth * .5f;
    const float blur = std::clamp((depth - 64.f) / 120.f, 0.f, .8f);
    return {std::min(20.f, reach * .5f), -std::min(60.f, reach),
            std::max(16.f, reach * .4f), std::max(16.f, reach * .5f),
            reach, blur, depth * .35f, blur * (dark ? 1.f : .625f),
            adaptiveKeyFillSpread(depth), dark ? .24f : .21f,
            dark ? SpotlightFace{.125f, 1.125f, 1.3f, .6f - std::min(.15f, .45f * blur)}
                 : SpotlightFace{.4f, 1.03f, 1.2f, .94f}};
}

inline constexpr float menuBleedRadiusTexels(const MenuGlassOptics &optics, float texelsPerPoint) {
    // QuartzCore 0x18de1a408 uses half of the recorded blur radius when bleed is active.
    return optics.bleedOpacity > 0 ? glassBlurRadiusTexels(.5f * optics.bleedRadius, texelsPerPoint) : 0.f;
}

inline float cardCornerRadius() { return float(ShellAppearance::number("widget.cornerRadius")); }
// 兼容旧调用点的别名；菜单不再持有独立材质预设。
inline constexpr float kMenuBlurRadius = 30.f;
inline constexpr int kMenuBlurIterations = kBlurIterations;

// 材质样式决定表面的光学模型，画质档位只控制采样密度。
// 液态玻璃靠曲面折射、边缘反光和超椭圆轮廓形成透镜感；
// iOS 18 模糊靠高强度磨砂、整体饱和度提升和 1 像素亮线描边，表面是平的，没有折射。
// 编号会写入设置文件，新增样式只能追加在末尾。
enum class Style { LiquidGlass = 0, Ios18Blur = 1 };
inline constexpr Style kDefaultStyle = Style::LiquidGlass;
inline constexpr int kStyleCount = 2;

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
        return StyleOptics{1.0f, 0.0f, 12.0f, 6, kNoiseAmount, 0.82f, 1.22f, 0.26f, 0.0f};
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
