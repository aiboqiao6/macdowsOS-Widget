#version 120
// 基于 QtGlassFlow 修改，增加透明度、原生像素边缘和组件合成。采用 GPL v3，见项目根目录 LICENSE。

varying vec2 v_texcoord;

// === 背景与几何 ===
uniform sampler2D u_blurredTex;
uniform vec4 u_backdropTransform;

vec2 backdropUV(vec2 ndc) {
    return clamp((ndc * 0.5 + 0.5) * u_backdropTransform.xy + u_backdropTransform.zw, 0.0, 1.0);
}
uniform sampler2D u_originalBackdrop;
uniform bool u_originalBackdropFlipY;

vec4 reflectedBackdrop(vec2 ndc, vec2 normalNdc) {
    vec2 uv = backdropUV(ndc + 3.0 * normalNdc);
    if (u_originalBackdropFlipY) uv.y = 1.0 - uv.y;
    return texture2D(u_originalBackdrop, uv);
}
uniform float u_curvature;
uniform vec2 u_objCenter;     // 标准化设备坐标，范围为负一到一。
uniform vec2 u_objHalfSize;   // 标准化设备坐标下的半尺寸。
uniform vec2 u_objHalfSizePx; // 原生像素半尺寸。
uniform float u_cornerRadiusPx;
uniform float u_bottomCornerRadiusPx;
uniform bool u_squareCorners;
uniform float u_powerFactor;
uniform vec2 u_objectRotation; // cos/sin of clockwise widget-space angle
uniform int u_pointerSide; // 0 none, 1 bottom, 2 left, 3 right, 4 top
uniform vec4 u_pointer; // edge offset, width, depth, base overlap in native pixels

// === 折射参数 ===
uniform float u_fPower;

// === 材质参数 ===
uniform float u_noise;        // 按画质限制在一个颜色量化单位内，最高档关闭。
uniform float u_edgeAaScale;  // 随画质变化的解析边缘覆盖率。
uniform bool u_darkMode;
uniform float u_devicePixelRatio;

// === 平滑并集桥接 ===
uniform int u_numConnections;
uniform vec2 u_connCenterB[8];
uniform vec2 u_connHalfSizeB[8];
uniform float u_connPowerB[8];
uniform float u_connStrength[8];

uniform float u_opacity;
uniform int u_liquidGlassSurface; // 0 通用，1 桌面卡片，2 组件库，3 菜单，4 提示弹窗
uniform float u_liquidGlassTransparency;

// === 材质样式 ===
// 0 为液态玻璃，1 为 iOS 18 模糊；后三个只在该样式下使用。
uniform int u_materialStyle;
uniform float u_frost;        // 中性色洗强度
uniform float u_saturation;
uniform float u_highlightStrength;
uniform float u_hairline;     // 轮廓内 1 设备像素描边的不透明度
uniform float u_milk;         // 亮色模式把表面抬成白色磨砂的强度
uniform bool u_lightSurface;  // 允许当前宿主使用亮色底板

uniform vec4 u_userTint;
uniform vec3 u_desktopClearTone; // luminance gain, neutral lift, chroma gain
uniform float u_desktopDarkSideReflectionReduction;
uniform vec4 u_desktopDarkOuterReflection;
uniform vec4 u_galleryDarkClearUpperTint;
uniform vec4 u_galleryDarkClearLowerTint;
uniform bool u_wallpaperTintEnabled;
vec4 applyLiquidSaturation(vec4 color) {
    if (u_materialStyle == 0 && u_saturation != 1.0) {
        float grey = dot(color.rgb, vec3(.2126, .7152, .0722));
        color.rgb = clamp(mix(vec3(grey), color.rgb, u_saturation), 0.0, 1.0);
    }
    return color;
}
vec4 applyUserStyle(vec4 color) {
    color = applyLiquidSaturation(color);
    if (!u_wallpaperTintEnabled) {
        float grey=dot(color.rgb,vec3(0.2126,0.7152,0.0722));
        color.rgb=vec3(grey);
    }
    if (u_userTint.a > 0.0) {
        float light=dot(color.rgb,vec3(0.2126,0.7152,0.0722));
        color.rgb=mix(color.rgb, u_userTint.rgb*(0.22+light*0.85), u_userTint.a);
    }
    return color;
}

vec3 decodeSrgb(vec3 rgb) {
    return mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), rgb));
}
vec3 encodeSrgb(vec3 linear) {
    linear = clamp(linear, 0.0, 1.0);
    return mix(linear * 12.92, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055,
               step(vec3(0.0031308), linear));
}
vec3 desktopClearTransmission(vec3 srgb) {
    // D65 linear RGB primary conversion. The measured tone transform runs on
    // encoded Display P3, so clipping belongs inside that working color space.
    const mat3 srgbToP3 = mat3(0.822462, 0.033194, 0.017083,
                               0.177538, 0.966806, 0.072397,
                               0.000000, 0.000000, 0.910520);
    const mat3 p3ToSrgb = mat3(1.224940, -0.042057, -0.019638,
                             -0.224940,  1.042057, -0.078636,
                              0.000000,  0.000000,  1.098274);
    vec3 p3 = encodeSrgb(srgbToP3 * decodeSrgb(srgb));
    float luma = dot(p3, vec3(0.2126, 0.7152, 0.0722));
    vec3 transmitted = vec3(luma * u_desktopClearTone.x + u_desktopClearTone.y)
                      + (p3 - vec3(luma)) * u_desktopClearTone.z;
    return encodeSrgb(p3ToSrgb * decodeSrgb(clamp(transmitted, 0.0, 1.0)));
}

vec3 desktopFrostedTransmission(vec3 backdrop) {
    const vec3 weights = vec3(0.2126, 0.7152, 0.0722);
    float luma = dot(backdrop, weights);
    vec3 chroma = backdrop - vec3(luma);
    vec3 color = u_darkMode
        ? chroma * 0.65 + vec3(luma * 0.30) + vec3(0.010, 0.012, 0.017)
        : chroma * 0.99 + vec3(luma * 0.60) + vec3(0.145, 0.145, 0.154);
    float knee = u_darkMode ? 40.0 : 105.0;
    float range = u_darkMode ? 28.0 : 70.0;
    float rolloff = smoothstep(knee / 255.0, (knee + range) / 255.0, dot(color, weights));
    vec3 tint = u_darkMode ? vec3(0.0, 1.0, 1.0) : vec3(-2.0, 1.0, 1.0);
    vec3 compression = u_darkMode ? vec3(2.0, 4.0, 5.0) : vec3(6.0);
    color += (tint - compression * rolloff) / 255.0;
    float level = dot(color, weights) * 255.0;
    float coolChroma = max(0.0, level - color.r * 255.0);
    float lightLevel = clamp((level - (u_darkMode ? 15.0 : 61.0))
                             / (u_darkMode ? 38.0 : 94.0), 0.0, 1.0);
    vec3 correction = u_darkMode
        ? mix(vec3(-3.7, 1.3, 1.8), vec3(-5.0, -2.3, -2.2), lightLevel)
            + vec3(0.19, 0.0, -0.04) * coolChroma
        : mix(vec3(0.4, 4.9, 4.1), vec3(-5.8, -5.9, -7.4), lightLevel);
    float highlightRetention = u_darkMode ? smoothstep(42.0, 66.0, level)
                                          : smoothstep(105.0, 152.0, level);
    vec3 midtoneTint = u_darkMode ? vec3(0.0, -3.0, -4.6) : vec3(-1.0, -5.7, -7.5);
    return color + (correction + midtoneTint * (1.0 - highlightRetention)) / 255.0;
}

// 超椭圆 SDF —— 形状基础
float sdSuperellipse(vec2 p, float n, float r) {
    vec2 p_abs = abs(p);
    float numerator = pow(p_abs.x, n) + pow(p_abs.y, n) - pow(r, n);
    float den_x = pow(p_abs.x, 2.0 * n - 2.0);
    float den_y = pow(p_abs.y, 2.0 * n - 2.0);
    float denominator = n * sqrt(den_x + den_y) + 0.00001;
    return numerator / denominator;
}

// 使用像素精确的圆角矩形，保持宽卡片的圆角与 QPainter 裁剪一致。
float sdRoundedBox(vec2 p, vec2 halfSize, float radius) {
    float r = clamp(radius, 0.0, min(halfSize.x, halfSize.y));
    vec2 q = abs(p) - halfSize + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

#ifdef DOCK_SHELF
uniform vec4 u_dockRefraction; // Inner/outer heights followed by inner/outer amounts.
uniform float u_dockOuterOpacity;
uniform vec4 u_dockFace; // Black point, white point, saturation, maximum luminance.
uniform vec2 u_dockFill; // Fill luminance and opacity.
uniform float u_dockBlurFillRadius;
uniform vec2 u_dockBackdropTexel;
uniform float u_dockSpecularSpread;
uniform vec3 u_dockHighlight; // Primary/diffuse cosine spread and white opacity.
uniform vec2 u_dockShadowOpacity;
uniform vec4 u_dockCartouche; // Anchor offset, inset, half side and radius in device pixels.
uniform float u_dockCartoucheSmoothness;
uniform sampler2D u_dockTrashSdf;
uniform float u_dockTrashSdfExtentPx;

vec3 dockSampleColor(vec3 rgb) {
    return rgb * step(vec3(0.000001), abs(rgb));
}
#endif

#ifdef CONTEXT_MENU
uniform bool u_controlCenterComposition;
uniform bool u_notificationComposition;
uniform bool u_spotlightComposition;
uniform vec4 u_spotlightFace;
uniform bool u_spotlightForeground;
uniform int u_spotlightShapeCount;
uniform vec4 u_spotlightShape[5]; // Device-pixel center and half size.
uniform float u_spotlightRadius[5];
uniform float u_spotlightSmoothness;
uniform vec4 u_foregroundLens; // Height, amount, offset, aberration height in device pixels.
uniform float u_foregroundAberration;
uniform vec2 u_foregroundTexel;
uniform bool u_notificationCard;
uniform vec4 u_notificationFace; // Black, white, tint opacity, blur-fill opacity.
uniform float u_notificationBlurFillRadius;
uniform vec4 u_notificationTint;
uniform float u_notificationSaturation;
uniform float u_notificationSubdued;
uniform vec3 u_menuBleed; // Height in device pixels, radius in source texels, opacity.
uniform vec2 u_menuShadow; // Opacity, supported radius in points.
uniform float u_panelRingShadow;
uniform vec2 u_glassBackdropTexel;
uniform vec3 u_panelKeyFill; // Primary/diffuse spread cosines and opacity.
uniform vec4 u_controlRefraction;
uniform vec4 u_controlRefractionMix;
uniform vec4 u_controlYcc;
uniform vec4 u_controlContrastInk;
uniform float u_controlContrastWidth;
uniform vec4 u_controlSpecular; // height/effect offset in physical pixels, cos(spread), amount
uniform float u_controlSpecularBias;
#endif

#if defined(CONTEXT_MENU) || defined(DOCK_SHELF)
const vec3 glassYccLuma = vec3(.2126, .7152, .0722);

// QuartzCore 0x18dea7e9c scales Y and centered Cb/Cr independently.
vec3 glassYccColor(vec3 rgb, vec3 levels) {
    float y = mix(levels.x, levels.y, dot(rgb, glassYccLuma));
    float cb = levels.z * dot(rgb, vec3(-.1146, -.3854, .5));
    float cr = levels.z * dot(rgb, vec3(.5, -.4542, -.0458));
    return vec3(y + 1.5748 * cr, y - .187324 * cb - .468124 * cr, y + 1.8556 * cb);
}

uniform sampler2D u_glassMips[7]; // levels 1..7, level 0 remains u_blurredTex
uniform float u_glassMaxLod;
uniform float u_glassBlurRadius; // source texels, including backdrop scale and DPR once
uniform vec4 u_glassBlurAlpha; // opacity0, then three adjacent opacity differences
uniform vec4 u_glassBlurDistances; // signed contour distances in physical pixels
float glassBlurRamp(float distance, float begin, float end) {
    // Constant native profiles contain coincident thresholds; never multiply zero by a NaN.
    if (abs(end - begin) < .000001) return step(begin, distance);
    return clamp((distance - begin) / (end - begin), 0.0, 1.0);
}
vec4 glassMip(vec2 uv, float level) {
    // Constant sampler indices keep the native LOD operation available on OpenGL 2.1.
    if (level < .5) return texture2D(u_blurredTex, uv);
    if (level < 1.5) return texture2D(u_glassMips[0], uv);
    if (level < 2.5) return texture2D(u_glassMips[1], uv);
    if (level < 3.5) return texture2D(u_glassMips[2], uv);
    if (level < 4.5) return texture2D(u_glassMips[3], uv);
    if (level < 5.5) return texture2D(u_glassMips[4], uv);
    if (level < 6.5) return texture2D(u_glassMips[5], uv);
    return texture2D(u_glassMips[6], uv);
}
float glassRadiusLod(float radius) {
    return max(0.0, log2(radius < 2.0 ? 1.0 + .5 * radius : radius));
}
vec4 glassSampleLod(vec2 uv, float lod) {
    lod = min(lod, u_glassMaxLod);
    float low = floor(lod);
    return mix(glassMip(uv, low), glassMip(uv, min(low + 1.0, u_glassMaxLod)), lod - low);
}
vec4 glassSampleRadius(vec2 ndc, float radius) {
    return glassSampleLod(backdropUV(ndc), glassRadiusLod(radius));
}
vec4 glassRefractedSample(vec2 ndc, float refractedDistance) {
    // Native AIR SSA 313-370 / 513-535: resolve the profile at each refracted position.
    vec3 ramps = vec3(glassBlurRamp(refractedDistance, u_glassBlurDistances.x, u_glassBlurDistances.y),
        glassBlurRamp(refractedDistance, u_glassBlurDistances.y, u_glassBlurDistances.z),
        glassBlurRamp(refractedDistance, u_glassBlurDistances.z, u_glassBlurDistances.w));
    float radius = max(0.0, u_glassBlurRadius * (u_glassBlurAlpha.x - dot(u_glassBlurAlpha.yzw, ramps)));
    return glassSampleRadius(ndc, radius);
}

#ifdef CONTEXT_MENU
// AIR 434-494 averages taps at opposite quarter-texel/LOD offsets. This
// stage modifies the inner ray before the outer ray is sampled and blended.
vec3 glassBlurFill(vec3 inner, vec2 base, float radius, float amount) {
    float lod = glassRadiusLod(radius);
    vec2 uv = backdropUV(base);
    vec2 offset = u_glassBackdropTexel * (.25 * lod);
    vec4 taps = .5 * (glassSampleLod(uv + offset, lod) + glassSampleLod(uv - offset, lod));
    vec3 fill = taps.rgb / max(taps.a, .000001);
    return mix(inner, u_darkMode ? min(inner, fill) : max(inner, fill), amount);
}

#endif

// Fall off smoothly in both depth and light angle to keep the rim soft at any scale.
vec2 glassEdgeLobes(float outsideDepth, float pixelWidth, float projection,
                    float height, float spreadCosine, float curvature) {
    float width = max(.0001, pixelWidth);
    float fadeWidth = max(width, height * .58);
    float edge = smoothstep(-width, width * .45, outsideDepth);
    float falloff = 1.0 - smoothstep(height - fadeWidth, height + width, outsideDepth);
    float profile = edge * falloff * mix(1.0, falloff, curvature);
    vec2 lobes = clamp((vec2(projection, -projection) - spreadCosine)
        / max(.000001, 1.0 - spreadCosine), 0.0, 1.0);
    return lobes * lobes * (3.0 - 2.0 * lobes) * profile;
}

vec2 resolveGlassEdgeAmount(vec2 lobes, float amount) {
    return lobes / max(vec2(.000001), 1.0 + amount * (1.0 - lobes));
}

float glassSpecularWeight(float signedDistance, float pixelWidth, float projection,
                          vec4 optics, float curvature) {
    vec2 lobes = glassEdgeLobes(-signedDistance - optics.y, pixelWidth, projection,
                               optics.x, optics.z, curvature);
    return clamp(dot(resolveGlassEdgeAmount(lobes, optics.w), vec2(1.0)) * u_highlightStrength, 0.0, 1.0);
}

// Blend the narrow reflection with a wider, lower-opacity fill.
float glassKeyFillAlpha(float distance, float pixelWidth, float projection, vec3 optics) {
    if (optics.z <= 0.0) return 0.0;
    float depth = -distance;
    float height = u_devicePixelRatio;
    vec2 direct = glassEdgeLobes(depth, pixelWidth, projection, height * 1.45, optics.x, .75);
    vec2 diffuse = glassEdgeLobes(depth, pixelWidth, projection, height * 8.0, optics.y, 1.0);
    vec2 contributions = .48 * resolveGlassEdgeAmount(direct, .5)
                       + .18 * resolveGlassEdgeAmount(diffuse, .5);
    return clamp(dot(contributions, vec2(optics.z)) * u_highlightStrength, 0.0, 1.0);
}
#endif

#ifdef CONTEXT_MENU
uniform bool u_appKitMenuComposition;

vec4 compositePanelEdge(vec3 color, float faceAlpha, float shadow, float distance,
                        float pixelWidth, vec2 normal, vec2 base, float ring) {
    // Dark specular also shades the backdrop just outside the antialiased face.
    vec3 original = reflectedBackdrop(base, vec2(0.0)).rgb;
    float specular = glassSpecularWeight(distance, pixelWidth, normal.x, u_controlSpecular, .75);
    // In AIR the dark ring is source-over the glass, including at fractional
    // coverage. Keep the captured backdrop out of the tint and ring stages.
    float baseAlpha = mix(faceAlpha + (1.0 - faceAlpha) * shadow, 1.0, ring);
    float alpha = baseAlpha + (1.0 - baseAlpha) * specular;
    vec3 face = u_spotlightComposition && !u_appKitMenuComposition
        ? color : applyUserStyle(vec4(color, 1.0)).rgb;
    vec3 composite = original * (1.0 - baseAlpha) + face * faceAlpha * (1.0 - ring);
    vec3 biased = composite * (1.0 + u_controlSpecularBias * specular * (3.0 - 2.0 * composite));
    vec3 premultiplied = clamp(biased - (1.0 - alpha) * original, 0.0, alpha);

    float keyFill = glassKeyFillAlpha(distance, pixelWidth, normal.y, u_panelKeyFill);
    if (keyFill > 0.0) {
        vec4 reflected = reflectedBackdrop(base, normal * u_objHalfSize / u_objHalfSizePx);
        keyFill *= reflected.a;
        premultiplied = mix(premultiplied, sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0)), keyFill);
    }
    alpha = mix(alpha, 1.0, keyFill);
    return vec4(premultiplied / max(alpha, .000001), alpha);
}

vec3 regularGlassFace(vec3 transmitted) {
    vec3 color = glassYccColor(transmitted, u_spotlightFace.xyz);
    return color * min(1.0, u_spotlightFace.w / max(dot(color, glassYccLuma), .000001));
}
uniform bool u_continuousCorners;
uniform bool u_objectFillEnabled;
uniform vec4 u_objectFillTop;
uniform vec4 u_objectFillBottom;
uniform vec4 u_objectFillRim;
uniform float u_objectFillRimWidth;
uniform float u_objectFillOpacity;
uniform vec4 u_objectFillClip;
uniform float u_objectFillClipRadius;
#endif

#if defined(CONTEXT_MENU) || defined(DOCK_SHELF)
// Round the corner distance to binary16 as AIR does. GLSL 1.20 has no half type.
float roundCornerDistance(float distance) {
    float magnitude = abs(distance);
    float stepSize = exp2(max(floor(log2(max(magnitude, 0.00006103515625))), -14.0) - 10.0);
    float scaled = magnitude / stepSize;
    float lower = floor(scaled);
    float fraction = scaled - lower;
    float roundUp = fraction == 0.5 ? mod(lower, 2.0) : step(0.5, fraction);
    return sign(distance) * (lower + roundUp) * stepSize;
}

// QuartzCore's equal-radius continuous contour (SDF mode 4).
vec3 continuousRoundedBox(vec2 p, vec2 halfSize, float radius) {
    const float cornerScale = 1.528664947;
    float extent = radius * cornerScale;
    vec2 edge = abs(p) - halfSize;
    // 26B131: 0x18dfc9670 doubles halfSize, then multiplies by -1.4457785176.
    // The factor of two is already absorbed into 2.8915570352 below.
    vec2 blend = radius > 0.0
        ? clamp(2.8915570352 * (1.0 - halfSize / extent), 0.0, 1.0) : vec2(0.0);
    float innerExtent = mix(extent, radius, max(blend.x, blend.y));
    vec2 innerCorner = edge + innerExtent;
    vec2 positiveCorner = max(innerCorner, vec2(0.0));
    float positiveLength = length(positiveCorner);
    vec2 cornerNormal = positiveLength > 0.0 ? positiveCorner / positiveLength
        : (innerCorner.x > innerCorner.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
    cornerNormal *= vec2(p.x >= 0.0 ? 1.0 : -1.0, p.y >= 0.0 ? 1.0 : -1.0);
    if (radius <= 0.0)
        return vec3(sdRoundedBox(p, halfSize, 0.0), cornerNormal);

    vec2 corner = max((edge + extent) / extent, vec2(0.0));
    float cornerLength = length(corner);
    float major = max(corner.x, corner.y);
    float t = major > 0.0 ? min(corner.x, corner.y) / major : 0.0;
    float polynomial = (((-0.926054 * t + 3.156010) * t - 3.641220) * t
        + 1.268030) * t + 0.268531;
    float continuousDistance = (cornerLength + 1.0)
        - 1.0 / (1.0 - t * t * min(cornerLength, 1.0) * polynomial);

    // Tight bounds blend each axis toward a circular corner.
    float circularDistance = length(max(corner * cornerScale - 0.5286650062, vec2(0.0)))
        * 0.654165566 + 0.345834434;
    float betweenAxes = clamp(corner.y > corner.x ? t - 0.5 : 1.5 - t, 0.0, 1.0);
    float distance = mix(continuousDistance, circularDistance, mix(blend.x, blend.y, betweenAxes)) - 1.0;
    distance = min(max(innerCorner.x, innerCorner.y), 0.0) + extent * roundCornerDistance(distance);
    return vec3(distance, cornerNormal);
}

// QuartzCore 26B131 ShaderUtils::sdf_union. Similar normals narrow the blend.
vec3 glassShapeUnion(vec3 first, vec3 second, float smoothness) {
    float span = smoothness * clamp(.5 - .5 * dot(first.yz, second.yz), 0.0, 1.0);
    if (span <= 0.0)
        return first.x <= second.x ? first : second;
    float weight = clamp(.5 + .5 * (second.x - first.x) / span, 0.0, 1.0);
    vec3 field = mix(second, first, weight);
    field.x -= span * weight * (1.0 - weight);
    return field;
}
#endif

vec2 objectLocal(vec2 ndc) {
    vec2 normalized = (ndc-u_objCenter)/u_objHalfSize;
    if (u_objectRotation.y == 0.0 && u_objectRotation.x == 1.0) return normalized;
    vec2 p = normalized*u_objHalfSizePx;
    return vec2(u_objectRotation.x*p.x-u_objectRotation.y*p.y,
                u_objectRotation.y*p.x+u_objectRotation.x*p.y)/u_objHalfSizePx;
}
vec2 objectWorld(vec2 normalized) {
    if (u_objectRotation.y == 0.0 && u_objectRotation.x == 1.0) return normalized*u_objHalfSize+u_objCenter;
    vec2 p = normalized*u_objHalfSizePx;
    vec2 world = vec2(u_objectRotation.x*p.x+u_objectRotation.y*p.y,
                     -u_objectRotation.y*p.x+u_objectRotation.x*p.y);
    return world/u_objHalfSizePx*u_objHalfSize+u_objCenter;
}
float cross2(vec2 a, vec2 b) { return a.x*b.y-a.y*b.x; }
float sdTriangle(vec2 p, vec2 a, vec2 b, vec2 c) {
    vec2 e0=b-a, e1=c-b, e2=a-c;
    vec2 v0=p-a, v1=p-b, v2=p-c;
    vec2 q0=v0-e0*clamp(dot(v0,e0)/max(dot(e0,e0),0.00001),0.0,1.0);
    vec2 q1=v1-e1*clamp(dot(v1,e1)/max(dot(e1,e1),0.00001),0.0,1.0);
    vec2 q2=v2-e2*clamp(dot(v2,e2)/max(dot(e2,e2),0.00001),0.0,1.0);
    float orientation=sign(cross2(e0,c-a));
    bool inside=orientation*cross2(e0,v0)>=0.0 && orientation*cross2(e1,v1)>=0.0 && orientation*cross2(e2,v2)>=0.0;
    return sqrt(min(dot(q0,q0),min(dot(q1,q1),dot(q2,q2))))*(inside ? -1.0 : 1.0);
}
float sdObject(vec2 p, float distance) {
    if (u_pointerSide == 0) return distance;
    vec2 halfSize=u_objHalfSizePx;
    vec2 canonical=p;
    if (u_pointerSide == 2) { canonical=vec2(p.y,p.x); halfSize=halfSize.yx; }
    else if (u_pointerSide == 3) { canonical=vec2(p.y,-p.x); halfSize=halfSize.yx; }
    else if (u_pointerSide == 4) canonical=vec2(p.x,-p.y);
    float base=-halfSize.y+u_pointer.w;
    float triangle=sdTriangle(canonical,vec2(u_pointer.x-u_pointer.y*0.5,base),
        vec2(u_pointer.x+u_pointer.y*0.5,base),vec2(u_pointer.x,-halfSize.y-u_pointer.z));
    return min(distance,triangle);
}
// 交错梯度抖动避免低频正弦哈希产生可见的方格或摩尔纹。
float rand(vec2 co) {
    vec2 pixel = floor(co);
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// 平滑并集 —— 让相邻形状融合成连续液面
float smin(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}

vec4 frostedGlass(float distancePx, float pixelWidth, vec2 normal) {
    // All surfaces use the same screen-space sample, wash and device-pixel rim.
    vec3 source = texture2D(u_blurredTex, backdropUV(v_texcoord * 2.0 - 1.0)).rgb;
    float luma = dot(source, vec3(0.2126, 0.7152, 0.0722));
    vec3 color = clamp(mix(vec3(luma), source, u_saturation), 0.0, 1.0);
    vec3 wash = u_darkMode ? vec3(0.055, 0.058, 0.067) : vec3(0.972, 0.976, 0.984);
    color = mix(color, wash, u_frost);
    color += (rand(gl_FragCoord.xy) - 0.5) * u_noise;
    float hairline = 1.0 - smoothstep(0.35, 1.15, distancePx);
    if (u_hairline * hairline > 0.0) {
        vec4 reflected = reflectedBackdrop(v_texcoord * 2.0 - 1.0, normal * u_objHalfSize / u_objHalfSizePx);
        vec3 rim = sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0));
        color = mix(color, rim, u_hairline * hairline * reflected.a);
    }
    float coverage = clamp(0.5 + distancePx / max(pixelWidth, 0.0001), 0.0, 1.0);
    return vec4(color, coverage * u_opacity);
}

#ifdef CONTEXT_MENU
// QuartzCore 26B131 fixed_frag_lpf_cpf, ShaderUtils::sdf_union:
// the dot product narrows the blend span when the normals agree.
vec3 spotlightShapeSet() {
    vec4 shape = u_spotlightShape[0];
    vec3 field = continuousRoundedBox(gl_FragCoord.xy - shape.xy, shape.zw, u_spotlightRadius[0]);
    for (int i = 1; i < 5; ++i) {
        if (i >= u_spotlightShapeCount)
            break;
        shape = u_spotlightShape[i];
        vec3 next = continuousRoundedBox(gl_FragCoord.xy - shape.xy, shape.zw, u_spotlightRadius[i]);
        field = glassShapeUnion(field, next, u_spotlightSmoothness);
    }
    return field;
}

vec4 spotlightContentSample(vec2 uv) {
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        return vec4(0.0);
    return texture2D(u_blurredTex, uv);
}

vec4 spotlightForeground() {
    vec2 pixel = (v_texcoord * 2.0 - 1.0 - u_objCenter) / u_objHalfSize * u_objHalfSizePx;
    vec3 contour = u_spotlightShapeCount > 0 ? spotlightShapeSet()
        : continuousRoundedBox(pixel, u_objHalfSizePx, u_cornerRadiusPx);
    float distance = contour.x;
    float coverage = clamp(0.5 - distance / max(fwidth(distance), .0001), 0.0, 1.0);
    if (coverage <= 0.0)
        discard;

    // QuartzCore glass_foreground_sdf_lpf (26B131): circular displacement
    // profile followed by three red/green and four green/blue samples.
    vec2 t = clamp((-distance - vec2(u_foregroundLens.z, 0.0))
                   / vec2(u_foregroundLens.x, u_foregroundLens.w), 0.0, 1.0);
    vec2 profile = 1.0 - sqrt(t * (2.0 - t));
    vec2 normal = contour.yz;
    vec2 uv = v_texcoord + normal * (u_foregroundLens.y * profile.x) * u_foregroundTexel;
    vec2 chroma = vec2(-normal.y, normal.x)
        * (u_foregroundAberration * profile.y) * u_foregroundTexel;
    if (profile.y == 0.0)
        return spotlightContentSample(uv) * coverage;

    vec3 ink = vec3(0.0);
    float alpha = 0.0;
    for (int i = 0; i < 3; ++i) {
        float ramp = float(3 - i) / 3.0;
        vec4 sampleInk = spotlightContentSample(uv + ramp * chroma);
        ink.rg += sampleInk.rg / max(sampleInk.a, .000001) * vec2(ramp, 1.0 - ramp);
        alpha += sampleInk.a;
    }
    for (int i = 0; i < 4; ++i) {
        float ramp = float(i) / 3.0;
        vec4 sampleInk = spotlightContentSample(uv - ramp * chroma);
        ink.gb += sampleInk.gb / max(sampleInk.a, .000001) * vec2(1.0 - ramp, ramp);
        alpha += sampleInk.a;
    }
    alpha *= coverage / 7.0;
    return vec4(ink * vec3(.5, 1.0 / 3.0, .5) * alpha, alpha);
}
#endif

#ifdef DOCK_SHELF
vec3 dockContour(vec2 localPx) {
    if (u_dockTrashSdfExtentPx > 0.0) {
        // The 384-texel field encodes distances from -128 to +128 in red.
        vec2 uv = vec2(.5) + vec2(localPx.x, -localPx.y) / u_dockTrashSdfExtentPx;
        vec3 field = texture2D(u_dockTrashSdf, uv).rgb;
        float distancePx = (field.r - .5) * (256.0 / 384.0) * u_dockTrashSdfExtentPx;
        vec2 normal = 2.0 * field.gb - 1.0;
        return vec3(distancePx, normal / max(length(normal), .000001));
    }
    vec3 contour = continuousRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx);
    if (u_dockCartoucheSmoothness > 0.0) {
        vec2 center = vec2(u_dockCartouche.x, -u_objHalfSizePx.y + u_dockCartouche.y);
        vec2 p = localPx - center;
        const float c = .7071067811865476;
        vec2 rotated = c * vec2(p.x + p.y, p.y - p.x);
        vec3 nub = continuousRoundedBox(rotated, vec2(u_dockCartouche.z), u_dockCartouche.w);
        nub.yz = c * vec2(nub.y - nub.z, nub.y + nub.z);
        contour = glassShapeUnion(contour, nub, u_dockCartoucheSmoothness);
    }
    return contour;
}

#endif
#if defined(CONTEXT_MENU) || defined(DOCK_SHELF)
// QuartzCore's glass_background_sdf_all_lpf shadow CDF, evaluated in float.
float glassShadowFalloff(float distanceInRadii) {
    float x = 4.0 * clamp(.25 * distanceInRadii + .5, 0.0, 1.0) - 2.0;
    float x2 = x * x;
    return .5 + x * (-.560546875 + x2 * (.168212890625
        + x2 * (-.034454345703125 + x2 * .0029544830322265625)));
}
#endif

#if defined(CONTEXT_MENU) || defined(DOCK_SHELF)
void main() {
#ifdef CONTEXT_MENU
    if (u_spotlightForeground) {
        gl_FragColor = spotlightForeground();
        return;
    }
#endif
    vec2 localP = objectLocal(v_texcoord * 2.0 - 1.0);
    vec2 localPx = localP * u_objHalfSizePx;
#ifdef DOCK_SHELF
    vec3 contour = dockContour(localPx);
    float distPx = -sdObject(localPx, contour.x);
#else
    float shapeDistance = u_continuousCorners
        ? continuousRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx).x
        : sdRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx);
    float distPx = -sdObject(localPx, shapeDistance);
    vec3 spotlightContour = vec3(0.0);
    if (u_spotlightShapeCount > 0) {
        spotlightContour = spotlightShapeSet();
        distPx = -spotlightContour.x;
    }
#endif
    vec2 gradient = vec2(dFdx(distPx), dFdy(distPx));
#ifdef DOCK_SHELF
    float fw = max(abs(gradient.x) + abs(gradient.y), 0.0001);
    float coverage = clamp(0.5 + distPx / fw, 0.0, 1.0);
#else
    // QuartzCore glass_background_sdf_r_lpf uses analytic pixel coverage for
    // the material as well as its foreground. Sampling quality does not widen it.
    float nativeWidth = max(abs(gradient.x) + abs(gradient.y), 0.0001);
    float nativeCoverage = clamp(0.5 + distPx / nativeWidth, 0.0, 1.0);
    float coverage = nativeCoverage;
    if (u_objectFillEnabled) {
        coverage = nativeCoverage;
        if (u_objectFillClip.z > 0.0 && u_objectFillClip.w > 0.0) {
            float clipDistance = -sdRoundedBox(localPx - u_objectFillClip.xy,
                u_objectFillClip.zw, u_objectFillClipRadius);
            float clipWidth = max(abs(dFdx(clipDistance)) + abs(dFdy(clipDistance)), 0.0001);
            coverage = min(coverage, clamp(0.5 + clipDistance / clipWidth, 0.0, 1.0));
        }
        if (coverage <= 0.0)
            discard;
        vec4 fill = mix(u_objectFillBottom, u_objectFillTop, clamp(localP.y * 0.5 + 0.5, 0.0, 1.0));
        float rim = u_objectFillRimWidth > 0.0
            ? 1.0 - clamp(0.5 + (distPx - u_objectFillRimWidth) / nativeWidth, 0.0, 1.0) : 0.0;
        float rimAlpha = u_objectFillRim.a * rim;
        float alpha = rimAlpha + fill.a * (1.0 - rimAlpha);
        vec3 premultiplied = u_objectFillRim.rgb * rimAlpha + fill.rgb * fill.a * (1.0 - rimAlpha);
        gl_FragColor = vec4(premultiplied / max(alpha, 0.000001),
                           alpha * coverage * u_objectFillOpacity);
        return;
    }
#endif
#ifdef CONTEXT_MENU
    bool glassPanel = u_materialStyle == 0
        && (u_controlCenterComposition || u_notificationComposition || u_spotlightComposition || u_appKitMenuComposition);
    float gutter = u_appKitMenuComposition ? u_menuShadow.y : 2.0;
    if (coverage <= 0.0 && (!glassPanel || distPx <= -gutter * u_devicePixelRatio)) discard;
#else
    if (coverage <= 0.0 && u_materialStyle != 0) discard;
#endif

    if (u_materialStyle == 1) {
        gl_FragColor = frostedGlass(distPx, abs(gradient.x) + abs(gradient.y), -normalize(gradient + vec2(.000001)));
        return;
    }

#ifdef CONTEXT_MENU
    if (glassPanel) {
        // The background filter and both lighting passes share one signed contour.
        vec3 contour = u_spotlightShapeCount > 0 ? spotlightContour
            : continuousRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx);
        vec2 outward = contour.yz;
        if (u_objectRotation.x != 1.0 || u_objectRotation.y != 0.0)
            outward = vec2(u_objectRotation.x * outward.x + u_objectRotation.y * outward.y,
                           u_objectRotation.x * outward.y - u_objectRotation.y * outward.x);
        if (u_spotlightShapeCount == 0 && abs(distPx + contour.x) > .001)
            outward = -gradient / max(length(gradient), .000001);
        vec2 normalNdc = outward * u_objHalfSize / u_objHalfSizePx;
        vec2 t = clamp(distPx / max(u_controlRefraction.xy, vec2(.0001)), 0.0, 1.0);
        vec2 displacement = u_controlRefraction.zw * (1.0 - sqrt(t * (2.0 - t)))
            * step(vec2(.000001), u_controlRefraction.xy);
        vec2 base = objectWorld(localP);
        vec4 inner = glassRefractedSample(base + normalNdc * displacement.x, -distPx + displacement.x);
        // Native AIR SSA 421-430: undo premultiplication for the inner refraction only.
        inner = vec4(inner.rgb / max(inner.a, .000001), 1.0);
        if (u_spotlightComposition || u_appKitMenuComposition || (u_notificationComposition && u_notificationCard)) {
            float fillAmount = u_notificationComposition ? u_notificationFace.w : .675;
            inner.rgb = glassBlurFill(inner.rgb, base, u_notificationBlurFillRadius, fillAmount);
        }
        float weight = u_controlRefractionMix.z * clamp((-distPx - u_controlRefractionMix.x)
            / max(.0001, u_controlRefractionMix.y - u_controlRefractionMix.x), 0.0, 1.0);
        vec4 source = inner;
        if (weight > 0.0) {
            vec4 outer = glassRefractedSample(base + normalNdc * displacement.y, -distPx + displacement.y);
            source = mix(inner, outer, weight);
        }
        float ring = 0.0;
        float shifted = 0.0;
        if (u_panelRingShadow > 0.0) {
            shifted = continuousRoundedBox(localPx + vec2(0.0, 8.0 * u_devicePixelRatio),
                u_objHalfSizePx, u_cornerRadiusPx).x / u_devicePixelRatio;
            ring = u_panelRingShadow * coverage * clamp(glassShadowFalloff(shifted * .1414213562)
                - glassShadowFalloff((shifted + 4.0) * .1414213562), 0.0, 1.0);
        }
        if (u_spotlightComposition || u_appKitMenuComposition) {
            float shadow = 0.0;
            if (u_appKitMenuComposition) {
                if (u_menuBleed.z > 0.0 && coverage > 0.0) {
                    float depth = clamp(distPx / max(u_menuBleed.x, .000001), 0.0, 1.0);
                    float reach = 1.0 - sqrt(depth * (2.0 - depth));
                    vec4 rim = glassSampleRadius(base + normalNdc * u_menuBleed.x * reach, u_menuBleed.y);
                    vec3 rimRgb = rim.rgb / max(rim.a, .000001);
                    const vec3 bleedLuma = vec3(.2125, .7154, .0721);
                    // QuartzCore AIR SSA 657-712 separates displaced sampling from
                    // the threshold and luminance weights used to mix the two colors.
                    vec3 rimColor = glassYccColor(rimRgb, u_darkMode ? vec3(.125, .5, 1.0)
                                                                               : vec3(.9, 1.0, 1.2));
                    float sourceLuminance = clamp(dot(source.rgb, bleedLuma), 0.0, 1.0);
                    float luminanceWeight = u_darkMode ? 1.0 - sourceLuminance : sourceLuminance;
                    // The menu sends signed-distance thresholds (1, 0) in points.
                    float mask = clamp(1.0 + distPx / u_devicePixelRatio, 0.0, 1.0);
                    float weight = luminanceWeight * luminanceWeight * mask;
                    source.rgb = mix(source.rgb, rimColor, u_menuBleed.z * weight * weight);
                }
                float outside = max(-distPx / u_devicePixelRatio, 0.0);
                float taper = 1.0 - smoothstep(.5 * u_menuShadow.y, u_menuShadow.y, outside);
                shadow = taper * u_menuShadow.x * glassShadowFalloff((shifted - 2.0) / 24.0);
            }
            vec3 color = regularGlassFace(source.rgb / max(source.a, .000001));
            vec4 result = compositePanelEdge(color, coverage * source.a, shadow, -distPx,
                                             nativeWidth, outward, base, ring);
            result.a *= u_opacity;
            gl_FragColor = applyLiquidSaturation(result);
            return;
        }
        if (u_notificationComposition) {
            if (u_notificationCard) {
                vec3 transmitted = source.rgb / max(source.a, .000001);
                vec3 color = mix(vec3(u_notificationFace.x), vec3(u_notificationFace.y), transmitted);
                color = mix(color, vec3(1.0), u_notificationFace.z);
                float edge = exp(-pow((distPx / u_devicePixelRatio - .85) / .85, 2.0));
                if (edge > .005) {
                    vec4 reflected = reflectedBackdrop(base, normalNdc);
                    float light = .24 + .76 * abs(dot(outward, normalize(vec2(-.45, .89))));
                    float weight = .56 * edge * light * reflected.a * u_highlightStrength;
                    color = mix(color, sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0)),
                                clamp(weight, 0.0, 1.0));
                }
                vec4 result = compositePanelEdge(color, coverage * source.a, 0.0, -distPx,
                                                 nativeWidth, outward, base, ring);
                result.a *= u_opacity;
                gl_FragColor = applyLiquidSaturation(result);
                return;
            }
            source = glassRefractedSample(base, -distPx);
            source.rgb /= max(source.a, .000001);
            float luminance = dot(source.rgb, vec3(.2126, .7152, .0722));
            float saturation = mix(u_notificationSaturation, 1.0, u_notificationSubdued);
            vec3 transmitted = mix(vec3(luminance), source.rgb, saturation);
            vec3 color = mix(transmitted, u_notificationTint.rgb, u_notificationTint.a);
            vec4 result = compositePanelEdge(color, coverage * source.a, 0.0, -distPx,
                                             nativeWidth, outward, base, 0.0);
            result.a *= u_opacity;
            gl_FragColor = applyLiquidSaturation(result);
            return;
        }
        vec3 color = glassYccColor(source.rgb / max(source.a, .000001), u_controlYcc.xyz);
        vec4 result = compositePanelEdge(color, coverage * source.a, 0.0, -distPx,
                                         nativeWidth, outward, base, 0.0);
        if (u_controlContrastWidth > 0.0) {
            float border = coverage * (1.0 - clamp(.5 + (distPx - u_controlContrastWidth) / nativeWidth, 0.0, 1.0));
            result.rgb = mix(result.rgb, u_controlContrastInk.rgb, border);
        }
        result.a *= u_opacity;
        gl_FragColor = applyLiquidSaturation(result);
        return;
    }
#endif

#ifdef DOCK_SHELF
    vec2 base = objectWorld(localP);
    vec2 outward = -gradient / max(length(gradient), .000001);
    if (-distPx == contour.x) {
        outward = vec2(u_objectRotation.x * contour.y + u_objectRotation.y * contour.z,
                       u_objectRotation.x * contour.z - u_objectRotation.y * contour.y);
    }
    const float epsilon = .000001;
    vec2 depth = clamp(distPx / max(u_dockRefraction.xy, vec2(epsilon)), 0.0, 1.0);
    vec2 displacement = u_dockRefraction.zw * (1.0 - sqrt(depth * (2.0 - depth)));
    vec2 normalNdc = outward * u_objHalfSize / u_objHalfSizePx;
    vec4 inner = glassRefractedSample(base + normalNdc * displacement.x, -distPx + displacement.x);
    inner = vec4(dockSampleColor(inner.rgb) / max(inner.a, epsilon), 1.0);
    if (u_dockBlurFillRadius > 0.0) {
        // The native label samples the same mip at opposite quarter-texel/LOD offsets.
        float lod = glassRadiusLod(u_dockBlurFillRadius);
        vec2 uv = backdropUV(base);
        vec2 offset = u_dockBackdropTexel * (.25 * lod);
        vec4 fill = .5 * (glassSampleLod(uv + offset, lod) + glassSampleLod(uv - offset, lod));
        vec3 fillRgb = dockSampleColor(fill.rgb / max(fill.a, epsilon));
        vec3 blend = u_darkMode ? min(inner.rgb, fillRgb) : max(inner.rgb, fillRgb);
        inner.rgb = mix(mix(inner.rgb, blend, .9), fillRgb, .5);
    }
    float outerWeight = u_dockOuterOpacity
        * clamp(1.0 - distPx / max(u_devicePixelRatio, epsilon), 0.0, 1.0);
    vec4 source = inner;
    if (outerWeight > 0.0) {
        vec4 outer = glassRefractedSample(base + normalNdc * displacement.y, -distPx + displacement.y);
        source = mix(inner, vec4(dockSampleColor(outer.rgb), outer.a), outerWeight);
    }
    const vec3 lumaWeights = vec3(.2126, .7152, .0722);
    vec3 sampleRgb = source.rgb / max(source.a, epsilon);
    vec3 color = glassYccColor(sampleRgb, u_dockFace.xyz);
    color = mix(color, vec3(u_dockFill.x), u_dockFill.y);
    color *= min(1.0, u_dockFace.w / max(epsilon, dot(color, lumaWeights)));

    // The SDR dark-specular filter follows the face transform.
    float pixelHeight = .5 * u_devicePixelRatio;
    float specular = glassSpecularWeight(-distPx, fw, outward.x,
        vec4(pixelHeight, -pixelHeight, u_dockSpecularSpread, .4), .75);
    float shadow = 0.0;
    float ring = 0.0;
    if (u_dockShadowOpacity.x > 0.0) {
        float shifted = dockContour(localPx + vec2(0.0, 8.0 * u_devicePixelRatio)).x
            / u_devicePixelRatio;
        shadow = u_dockShadowOpacity.x * glassShadowFalloff(shifted / 4.0);
        // inputRingShadowMask = 1 restricts the displaced annulus to the glass coverage.
        float ringStart = shifted * (.7071067812 / 5.0);
        float ringEnd = (shifted + 4.0) * (.7071067812 / 5.0);
        ring = u_dockShadowOpacity.y * coverage
            * clamp(glassShadowFalloff(ringStart) - glassShadowFalloff(ringEnd), 0.0, 1.0);
    }
    float faceAlpha = coverage * source.a;
    vec3 facePremultiplied = color * faceAlpha * (1.0 - ring);
    float baseAlpha = mix(mix(shadow, source.a, coverage), 1.0, ring);
    float alpha = baseAlpha + (1.0 - baseAlpha) * specular;
    vec3 original = texture2D(u_blurredTex, backdropUV(base)).rgb;
    vec3 composite = facePremultiplied + (1.0 - baseAlpha) * original;
    vec3 biased = composite * (1.0 - .25 * specular * (3.0 - 2.0 * composite));
    vec3 premultiplied = clamp(biased - (1.0 - alpha) * original, 0.0, alpha);

    // Sample the real scene along the edge normal for the key and fill reflections.
    float whiteAlpha = glassKeyFillAlpha(-distPx, fw, outward.y, u_dockHighlight);
    if (whiteAlpha > 0.0) {
        vec4 reflected = reflectedBackdrop(base, normalNdc);
        whiteAlpha *= reflected.a;
        premultiplied = mix(premultiplied, sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0)), whiteAlpha);
    }
    alpha = mix(alpha, 1.0, whiteAlpha);
    if (alpha <= epsilon) discard;
    color = premultiplied / alpha;
#else
    float depthPx = max(distPx, 0.0);
    float rimDepth = depthPx / max(u_devicePixelRatio, 1.0);
    vec2 normal = -gradient / max(length(gradient), 0.000001);
    float lensDecay = max(u_cornerRadiusPx * 0.17, min(u_objHalfSizePx.x, u_objHalfSizePx.y) * 0.033);
    float amplitude = mix(0.018, 0.44, u_curvature) * u_fPower * 0.90;
    vec2 sampleP = localP * (1.0 - amplitude * exp(-depthPx / max(lensDecay, 1.0)));
    vec3 backdrop = texture2D(u_blurredTex, backdropUV(objectWorld(sampleP))).rgb;
    float alpha = coverage;
    float luminance = dot(backdrop, vec3(0.2126, 0.7152, 0.0722));
    vec3 saturated = mix(vec3(luminance), backdrop, 1.354);
    vec3 color = saturated * 0.6433 + vec3(0.1191, 0.1500, 0.1525);
    float upper = max(normal.y, 0.0);
    float lower = max(-normal.y, 0.0);
    float edge = 1.0 - smoothstep(0.15, 1.05, depthPx);
    color = mix(color, vec3(0.238, 0.266, 0.248), edge * (1.0 - upper) * 0.60);
    if (depthPx < 6.0) {
        vec4 reflected = reflectedBackdrop(objectWorld(localP), normal * u_objHalfSize / u_objHalfSizePx);
        color += upper * exp(-depthPx / 1.32) * reflected.rgb * .32 * u_highlightStrength;
    }
    float lowerBand = (rimDepth - 2.28) / 1.67;
    color += lower * exp(-lowerBand * lowerBand) * vec3(-0.0807, -0.0450, 0.0587);
#endif
    gl_FragColor = applyUserStyle(vec4(color, alpha * u_opacity));
}
#else
void main() {
    vec2 fragNDC = v_texcoord * 2.0 - 1.0;

    // 局部坐标 [-1, +1]
    vec2 localP = objectLocal(fragNDC);

    float d;
    bool boxContour = u_squareCorners || u_cornerRadiusPx > 0.0 || u_pointerSide != 0;
    if (boxContour) {
        float scalePx = max(min(u_objHalfSizePx.x, u_objHalfSizePx.y), 1.0);
        vec2 localPx = localP * u_objHalfSizePx;
        float radius = localPx.y < 0.0 ? u_bottomCornerRadiusPx : u_cornerRadiusPx;
        d = sdObject(localPx, sdRoundedBox(localPx, u_objHalfSizePx, radius)) / scalePx;
    } else {
        d = sdSuperellipse(localP, u_powerFactor, 1.0);
    }

    // 没有连接时跳过平滑并集循环，避免逐片元计算不必要的超椭圆与幂函数。
    float combinedD = d;
    if (u_numConnections > 0) {
        for (int i = 0; i < 8; i++) {
            if (i >= u_numConnections) break;
            vec2 otherLocalP = (fragNDC - u_connCenterB[i]) / u_connHalfSizeB[i];
            float otherD = sdSuperellipse(otherLocalP, u_connPowerB[i], 1.0);
            float k = 0.35 * u_connStrength[i] + 0.001;
            combinedD = smin(combinedD, otherD, k);
        }
    }

    // 数学边缘外保留一像素过渡，避免小数 DPI 下二值裁剪导致锯齿。
    // 在丢弃片元前计算导数，避免轮廓边缘的非一致分支导致法线不稳定。
    vec2 surfaceGradient = vec2(dFdx(combinedD), dFdy(combinedD));
    float distanceWidth = abs(surfaceGradient.x) + abs(surfaceGradient.y);
    float edgeWidth = max(distanceWidth * u_edgeAaScale, 0.0003);
    bool desktopCard = u_materialStyle == 0 && u_liquidGlassSurface == 1;
    bool gallery = u_materialStyle == 0 && u_liquidGlassSurface == 2;
    float shadow = 0.0;
    if (desktopCard && u_cornerRadiusPx > 0.0 && u_numConnections == 0) {
        float shortSide = min(u_objHalfSizePx.x, u_objHalfSizePx.y);
        float outside = combinedD * shortSide / max(u_devicePixelRatio, 1.0);
        float lower = smoothstep(-0.55, 0.85, -localP.y);
        shadow = (1.0 - smoothstep(0.0, 3.0, outside)) * mix(0.10, 0.26, lower);
    }
    if (combinedD > edgeWidth) {
        if (shadow <= 0.0)
            discard;
        gl_FragColor = vec4(0.018, 0.037, 0.040, shadow * u_opacity);
        return;
    }

    // 仅绘制归属于当前对象的像素。
    if (u_numConnections > 0) {
        for (int i = 0; i < 8; i++) {
            if (i >= u_numConnections) break;
            vec2 otherLocalP = (fragNDC - u_connCenterB[i]) / u_connHalfSizeB[i];
            float otherD = sdSuperellipse(otherLocalP, u_connPowerB[i], 1.0);
            if (otherD < d) {
                discard;
            }
        }
    }

    float dist = -combinedD;

    // 距离场梯度换算为原生像素，宽卡片和小数 DPI 使用同一曲面厚度。
    float gradientLength = max(length(surfaceGradient), 0.000001);
    vec2 normal = surfaceGradient / gradientLength;
    float depthScale = (u_squareCorners || u_cornerRadiusPx > 0.0) && u_numConnections == 0
        ? min(u_objHalfSizePx.x, u_objHalfSizePx.y) : 1.0 / gradientLength;
    if (u_materialStyle == 1) {
        gl_FragColor = frostedGlass(dist * depthScale, distanceWidth * depthScale, normal);
        return;
    }
    float depthPx = max(dist * depthScale, 0.0);
    // 窄边缘径向折射形成凸面透镜；厚度由圆角决定，不随面板面积无界增长。
    float lensDecayPx = max(u_cornerRadiusPx * 0.15,
                            min(u_objHalfSizePx.x, u_objHalfSizePx.y) * 0.035);
    float rimCurve = exp(-depthPx / max(lensDecayPx, 1.0));
    float amplitude = mix(0.018, 0.44, u_curvature) * u_fPower;
    if (u_liquidGlassSurface == 4)
        amplitude *= u_liquidGlassTransparency;
    vec2 sampleP = localP * (1.0 - amplitude * rimCurve);
    if (desktopCard || gallery) {
        // 以圆角为尺度将背景向玻璃内侧折射，面板中央保持原位。
        float shortSide = min(u_objHalfSizePx.x, u_objHalfSizePx.y);
        float bevel = clamp(u_cornerRadiusPx, 1.0, shortSide);
        float lens = u_liquidGlassTransparency * u_fPower;
        vec2 edgeDistance = (1.0 - abs(localP)) * u_objHalfSizePx;
        // 侧边较窄的曲面过渡到长边，圆角仍使用长边的衰减宽度。
        float verticalSide = smoothstep(0.67, 0.92, abs(localP.x))
            * (1.0 - smoothstep(0.52, 0.78, abs(localP.y)));
        float normalFalloff = bevel * (desktopCard ? mix(0.61, 0.34, verticalSide) : 0.49);
        vec2 edgeWeight = exp(-max(edgeDistance, vec2(0.0)) / normalFalloff);
        vec2 outward = sign(localP) * smoothstep(vec2(0.0), vec2(0.16), abs(localP));
        vec2 opticalNormal = outward * edgeWeight / max(length(edgeWeight), 0.0001);
        float band = 1.0 - smoothstep(0.0, bevel * (desktopCard ? 0.805 : 1.7), depthPx);
        vec2 displacement;
        if (desktopCard) {
            // 轮廓处陡峭的折射在进入平面前快速衰减，避免整张卡片的壁纸被拉伸。
            float surfaceBend = smoothstep(0.02, 0.16, depthPx / bevel) * (1.0 - verticalSide);
            float shoulderWidth = bevel * mix(0.30, 0.27, surfaceBend);
            float shoulderStrength = mix(0.44, 0.405, surfaceBend);
            float shoulder = 1.0 - shoulderStrength * smoothstep(0.0, shoulderWidth, depthPx);
            float edgeProfile = pow(band, 1.50 + 0.04 * surfaceBend + 0.13 * verticalSide) * shoulder;
            // 水平沿以法线折射为主，靠近圆角时逐渐减弱垂直分量。
            float rimBend = mix(0.95, 1.02, abs(localP.x)) - 0.025 * localP.y;
            float verticalBend = mix(rimBend, mix(1.03, 0.95, abs(localP.x)), surfaceBend);
            float sideBend = 1.46 + 0.075 * localP.x * verticalSide;
            vec2 distortion = opticalNormal * vec2(sideBend, verticalBend) + localP * vec2(0.02, mix(0.50, 0.48, surfaceBend));
            // 水平长边最外侧的曲面更陡，进入倒角后折射迅速回到原有强度。
            float narrowRim = exp(-depthPx / max(bevel * 0.027, 0.5));
            float longEdge = smoothstep(0.72, 0.98, abs(normal.y));
            float rimWidth = depthPx / bevel;
            float shoulderBand = smoothstep(0.025, 0.095, rimWidth)
                * (1.0 - smoothstep(0.11, 0.23, rimWidth));
            float rimAdjustment = narrowRim * (0.66 + 0.07 * normal.y)
                - shoulderBand * mix(0.071, 0.052, normal.y * 0.5 + 0.5);
            // 暗色玻璃底边的额外折射集中在最外轮廓。
            if (u_darkMode)
                rimAdjustment += 0.15 * max(-normal.y, 0.0) * exp(-depthPx / 0.72);
            distortion.y += normal.y * longEdge * rimAdjustment;
            displacement = distortion * bevel * min(lens * 0.76, 1.35) * edgeProfile;
        } else {
            displacement = (opticalNormal * 0.79 + localP * 0.30)
                * bevel * min(0.26, lens * 0.18) * band;
        }
        sampleP = localP - displacement / u_objHalfSizePx;
    }
    vec2 targetNDC = objectWorld(sampleP);
    vec2 texCoord = backdropUV(targetNDC);

    // 统一的柔化透光避免清晰原图与模糊图混合后出现双重边缘。
    vec4 color = texture2D(u_blurredTex, texCoord);

    // 反光带与解析覆盖率只与距离场有关，两种材质共用；提前算好以便分层。
    float fw = max(edgeWidth, 0.0003);
    float rimDepth = depthPx / max(u_devicePixelRatio, 1.0);

    // 对启用亮色底板的宿主，按当前主题选择底板颜色。
    bool whiteSurface = u_lightSurface && !u_darkMode;

    if (u_liquidGlassSurface == 4) {
        // Alert glass shares capture, blur and optical parameters with the other surfaces.
        // A neutral frost keeps the reference's dark charcoal surface readable over bright apps.
        float luma = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
        vec3 transmitted = clamp(vec3(luma) + (color.rgb - vec3(luma)) * 1.05, 0.0, 1.0);
        float transmission = u_liquidGlassTransparency * 0.15;
        vec3 neutral = whiteSurface ? vec3(0.965, 0.967, 0.974) : vec3(0.145);
        color.rgb = mix(neutral, transmitted, transmission);
        if (u_materialStyle == 0 && rimDepth < 3.5) {
            float edge = exp(-pow((rimDepth - 0.65) / 0.75, 2.0));
            float light = 0.35 + 0.65 * abs(dot(normal, normalize(vec2(-0.55, 0.84))));
            vec4 reflected = reflectedBackdrop(fragNDC, normal * u_objHalfSize / u_objHalfSizePx);
            color.rgb = mix(color.rgb, sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0)),
                            clamp(.33 * edge * light * reflected.a * u_highlightStrength, 0.0, 1.0));
        }
        color.rgb += (rand(gl_FragCoord.xy) - 0.5) * u_noise;
        color.a = smoothstep(-fw, fw, dist) * u_opacity;
        gl_FragColor = applyUserStyle(color);
        return;
    }



    if (desktopCard || gallery) {
        float frost = 1.0 - u_liquidGlassTransparency;
        if (desktopCard) {
            vec3 backdrop = color.rgb;
            color.rgb = desktopClearTransmission(backdrop);
            if (frost > 0.0)
                color.rgb = mix(color.rgb, desktopFrostedTransmission(backdrop), frost);
        } else {
            // 图库需要更强的洗色，使搜索、分类与按钮在不同壁纸下保持可读。
            const vec3 lightClearTint = vec3(0.80, 0.91, 0.87);
            float lowerPanel = smoothstep(-0.45, 0.12, -localP.y);
            vec3 clearTint = u_darkMode
                ? mix(u_galleryDarkClearUpperTint.rgb, u_galleryDarkClearLowerTint.rgb, lowerPanel)
                : lightClearTint + vec3(0.073, 0.052, -0.018) * lowerPanel;
            vec3 frostedTint = u_darkMode ? vec3(0.20, 0.24, 0.22) : vec3(0.885, 0.945, 0.900);
            vec3 tint = mix(clearTint, frostedTint, frost);
            float wash = u_darkMode ? mix(0.30, 0.71, frost) : mix(0.53, 0.86, frost);
            if (u_darkMode) {
                float luma = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
                color.rgb *= 1.0 - 0.38 * smoothstep(0.28, 1.0, luma);
                color.rgb *= mix(vec3(1.15, 1.09, 1.03), vec3(1.0), frost);
            }
            color.rgb = mix(color.rgb, tint, wash);
        }

        // 以逻辑像素控制边缘亮线和内阴影，保留亮边反射的背景色。
        float incidence = dot(normal, vec2(-0.34, 0.94));
        float rim = 1.0 - smoothstep(0.15, 1.45, rimDepth);
        float inner = smoothstep(0.35, 1.35, rimDepth) * (1.0 - smoothstep(1.45, 3.8, rimDepth));
        float side = 1.0 - abs(incidence);
        // 卡片侧边只压暗最靠近轮廓的部分，保留内侧壁纸原有的明暗过渡。
        float innerShade = desktopCard ? (u_darkMode ? 0.09 : 0.07)
                                       : (u_darkMode ? 0.26 : 0.20);
        float horizontalRim = pow(abs(normal.y), 3.0);
        float shade = mix(0.05, innerShade, side);
        if (desktopCard)
            shade *= mix(0.22, 1.0, horizontalRim);
        color.rgb *= 1.0 - inner * shade;
        float highlight = rim * (0.035 + (u_darkMode ? 0.19 : 0.30) * max(incidence, 0.0)
                                      + 0.10 * max(-incidence, 0.0));
        if (desktopCard)
            highlight *= mix(0.24, 1.0, horizontalRim);
        if (highlight > 0.0) {
            vec4 reflected = reflectedBackdrop(fragNDC, normal * u_objHalfSize / u_objHalfSizePx);
            color.rgb = mix(color.rgb, sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0)),
                            clamp(highlight * reflected.a * u_highlightStrength, 0.0, 1.0));
        }
        float sideContactAlpha = 0.0;
        if (desktopCard) {
            // 按原生像素控制水平反光的宽度，避免高 DPI 下亮线变成白边。
            float peak = mix(0.216, 0.175, frost) + 0.025 * max(-normal.y, 0.0);
            float glintDepth = depthPx - mix(0.38, 0.32, frost);
            float glint = (peak - 0.030) * exp(-glintDepth * glintDepth * mix(0.55, 0.47, frost));
            float scatter = mix(0.082, 0.087, frost) * exp(-depthPx * 0.198);
            // 最外一行保留壁纸的明暗，反射峰值落在轮廓内侧。
            float outer = 1.0 - smoothstep(0.3, 1.35, depthPx);
            float upperEdge = max(normal.y, 0.0);
            float clearReduction = u_darkMode ? 0.043 : mix(0.027, 0.077, upperEdge);
            float frostReduction = u_darkMode ? 0.021 : 0.077 * upperEdge;
            float edgeReduction = mix(clearReduction, frostReduction, frost);
            float glintLevel = glint + scatter - outer * edgeReduction;
            // Desktop-card rim intensity follows the underlying color; avoid
            // introducing extra warm and cyan bands on neutral backdrops.
            vec3 channel = clamp(color.rgb, 0.0, 1.0);
            vec3 reflectance = u_darkMode ? channel * channel : channel;
            if (abs(glintLevel) > .001) {
                vec4 reflected = reflectedBackdrop(fragNDC, normal * u_objHalfSize / u_objHalfSizePx);
                color.rgb += (1.0 - reflectance) * reflected.rgb * horizontalRim * glintLevel * u_highlightStrength;
            }

            // 侧边接触线在暗色和磨砂材质上更明显，宽度小于一个原生像素。
            float contactDistance = dist * depthScale;
            float contact = (1.0 - horizontalRim) * exp(-contactDistance * contactDistance * 2.8);
            float contactOpacity = u_darkMode ? 0.82 : 0.72 * frost;
            sideContactAlpha = contact * contactOpacity;
            color.rgb = mix(color.rgb, vec3(0.008, 0.021, 0.025), sideContactAlpha);
        }
        if (desktopCard && u_darkMode) {
            // The native outermost horizontal reflection rolls off within two backing pixels.
            float outerReflection = 1.0 - smoothstep(0.0, u_desktopDarkOuterReflection.w, depthPx);
            color.rgb -= u_desktopDarkOuterReflection.rgb
                * (u_liquidGlassTransparency * horizontalRim * outerReflection);
        }
        color.rgb += (rand(gl_FragCoord.xy) - 0.5) * u_noise;
        // 透明长边的轮廓更锐利，磨砂边缘和圆角保留较宽的抗锯齿过渡。
        float coverageWidth = desktopCard
            ? fw * (1.0 - 0.28 * horizontalRim * u_liquidGlassTransparency) : fw;
        float surfaceAlpha = smoothstep(-coverageWidth, coverageWidth, dist);
        // 在抗锯齿混合区也保留窄接触阴影，否则壁纸会从暗线下漏亮。
        float contactShadow = u_darkMode ? sideContactAlpha : 0.0;
        float shadowAlpha = mix(shadow, 1.0, contactShadow) * (1.0 - surfaceAlpha);
        color.a = surfaceAlpha + shadowAlpha;
        color.rgb = (clamp(color.rgb, 0.0, 1.0) * surfaceAlpha
                    + vec3(0.018, 0.037, 0.040) * shadowAlpha)
                    / max(0.0001, color.a);
        color.a *= u_opacity;
        gl_FragColor = applyUserStyle(color);
        return;
    }

    if (u_fPower != 0.0) {
        // 固定的环境反射压缩背景明暗，保留色彩差异，形成参考玻璃的灰阶与厚度。
        float luminance = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
        if (u_darkMode) {
            // 深色透光压低灰白反射，仍保留壁纸色彩与边缘折射。
            color.rgb = clamp(color.rgb * 0.630 - vec3(luminance * 0.347)
                              + vec3(0.015, 0.017, 0.021), 0.0, 1.0);
        } else {
            color.rgb = clamp(color.rgb * 0.94 - vec3(luminance * 0.35)
                              + vec3(0.129, 0.147, 0.159), 0.0, 1.0);
        }
    }
    // 亮色模式：磨砂背景再抬成半透明白色表面，文字与描边同时换成深色墨。
    if (whiteSurface && u_milk > 0.0)
        color.rgb = mix(color.rgb, vec3(0.972, 0.976, 0.984), u_milk);
    if (u_noise > 0.0) {
        vec4 noiseVal = vec4(vec3(rand(gl_FragCoord.xy) - 0.5), 0.0);
        color += noiseVal * u_noise;
    }

    // 方向性反光只占原生像素轮廓，不在整个玻璃表面叠加明暗遮罩。
    float outerRim = exp(-pow((rimDepth - 0.70) / 0.80, 2.0));
    float innerRim = exp(-pow((rimDepth - 2.0) / 0.65, 2.0));
    float directionalLight = dot(normal, normalize(vec2(-0.55, 0.84)));
    float keyLight = pow(max(directionalLight, 0.0), 1.6);
    float returnLight = pow(max(-directionalLight, 0.0), 2.0);
    // The same contour normal controls both reflection lobes.
    float reflection = outerRim * (0.57 * keyLight + 0.28 * returnLight);
    color.rgb *= 1.0 - innerRim * (u_darkMode ? 0.28 : 0.19);
    if (reflection > .005) {
        vec4 reflected = reflectedBackdrop(fragNDC, normal * u_objHalfSize / u_objHalfSizePx);
        color.rgb = mix(color.rgb, sqrt(clamp(reflected.rgb / max(reflected.a, .000001), 0.0, 1.0)),
                        clamp(reflection * reflected.a * u_highlightStrength, 0.0, 1.0));
    }

    // 解析覆盖率保持圆角透明边缘平滑。
    float alpha = smoothstep(-fw, fw, dist);
    color.a = alpha * u_opacity;

    gl_FragColor = applyUserStyle(color);
}
#endif
