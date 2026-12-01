#version 120
// 基于 QtGlassFlow 修改，增加透明度、原生像素边缘和组件合成。采用 GPL v3，见项目根目录 LICENSE。

varying vec2 v_texcoord;

// === 背景与几何 ===
uniform sampler2D u_blurredTex;
uniform vec4 u_backdropTransform;

vec2 backdropUV(vec2 ndc) {
    return clamp((ndc * 0.5 + 0.5) * u_backdropTransform.xy + u_backdropTransform.zw, 0.0, 1.0);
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
uniform float u_saturation;   // 磨砂背景的饱和度倍率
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
vec4 applyUserStyle(vec4 color) {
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
uniform vec4 u_dockRefraction; // Inner/outer height, then inner/outer amount in device pixels.
uniform vec4 u_dockRefractionMix; // Distance thresholds in device pixels, outer opacity, unused.
const float dockSampleEpsilon = 0.000001;

vec3 dockSampleColor(vec3 rgb) {
    return rgb * step(vec3(dockSampleEpsilon), abs(rgb));
}
#endif

#ifdef CONTEXT_MENU
uniform bool u_controlCenterComposition;
uniform bool u_notificationComposition;
uniform bool u_centerOpaque;
uniform vec4 u_centerOpaqueColor;
uniform bool u_notificationCard;
uniform vec4 u_notificationFace; // Black, white, tint opacity, blur-fill opacity.
uniform float u_notificationBlurFillRadius;
uniform vec4 u_notificationTint;
uniform vec4 u_notificationRim;
uniform vec2 u_notificationOptics;
uniform float u_notificationSubdued;
uniform vec4 u_menuMaterialRim;
uniform float u_menuMaterialRimWidth;
uniform vec4 u_controlRefraction;
uniform vec4 u_controlRefractionMix;
uniform vec4 u_controlYcc;
uniform vec4 u_controlContrastInk;
uniform float u_controlContrastWidth;
uniform vec4 u_controlSpecular; // height/effect offset in physical pixels, cos(spread), amount
uniform float u_controlSpecularBias;
uniform sampler2D u_controlOriginalTex;
uniform bool u_controlOriginalFlipY;
uniform bool u_controlMipsEnabled;
uniform sampler2D u_controlMips[7]; // levels 1..7, level 0 remains u_blurredTex
uniform float u_controlMaxLod;
uniform float u_controlBlurRadius; // source texels, including backdrop scale and DPR once
uniform vec4 u_controlBlurAlpha; // opacity0, then three adjacent opacity differences
uniform vec4 u_controlBlurDistances; // signed contour distances in physical pixels
float controlBlurRamp(float distance, float begin, float end) {
    // Constant native profiles contain coincident thresholds; never multiply zero by a NaN.
    if (abs(end - begin) < .000001) return step(begin, distance);
    return clamp((distance - begin) / (end - begin), 0.0, 1.0);
}
vec4 controlMip(vec2 uv, float level) {
    // Constant sampler indices keep the native LOD operation available on OpenGL 2.1.
    if (level < .5) return texture2D(u_blurredTex, uv);
    if (level < 1.5) return texture2D(u_controlMips[0], uv);
    if (level < 2.5) return texture2D(u_controlMips[1], uv);
    if (level < 3.5) return texture2D(u_controlMips[2], uv);
    if (level < 4.5) return texture2D(u_controlMips[3], uv);
    if (level < 5.5) return texture2D(u_controlMips[4], uv);
    if (level < 6.5) return texture2D(u_controlMips[5], uv);
    return texture2D(u_controlMips[6], uv);
}
vec4 glassSampleRadius(vec2 ndc, float radius) {
    vec2 uv = backdropUV(ndc);
    if (!u_controlMipsEnabled) return texture2D(u_blurredTex, uv);
    float lod = clamp(log2(radius < 2.0 ? 1.0 + .5 * radius : radius), 0.0, u_controlMaxLod);
    float low = floor(lod);
    return mix(controlMip(uv, low), controlMip(uv, min(low + 1.0, u_controlMaxLod)), lod - low);
}
vec4 controlBlurredSample(vec2 ndc, float refractedDistance) {
    // Native AIR SSA 313-370 / 513-535: resolve the profile at each refracted position.
    vec3 ramps = vec3(controlBlurRamp(refractedDistance, u_controlBlurDistances.x, u_controlBlurDistances.y),
        controlBlurRamp(refractedDistance, u_controlBlurDistances.y, u_controlBlurDistances.z),
        controlBlurRamp(refractedDistance, u_controlBlurDistances.z, u_controlBlurDistances.w));
    float radius = max(0.0, u_controlBlurRadius * (u_controlBlurAlpha.x - dot(u_controlBlurAlpha.yzw, ramps)));
    return glassSampleRadius(ndc, radius);
}

// QuartzCore glass_background_sdf_all_lpf, key/fill weight SSA 31-106.
float controlSpecularWeight(float signedDistance, float pixelWidth, vec2 normal) {
    float height = max(.000001, u_controlSpecular.x);
    float shifted = signedDistance + u_controlSpecular.y;
    float outsideDepth = -shifted;
    if (shifted >= pixelWidth * .5 || outsideDepth >= height + pixelWidth * .5) return 0.0;
    float ramp = 1.0 - clamp(outsideDepth / height, 0.0, 1.0);
    float profile = mix(ramp > 0.0 ? 1.0 : 0.0, ramp, .75);
    profile *= clamp((shifted + height) / pixelWidth + .5, 0.0, 1.0)
        * clamp(outsideDepth / pixelWidth + .5, 0.0, 1.0);
    // The native sin/cos conversion maps pi/2 to (1,0); opposite lobes use +/- dot.
    vec2 lobes = clamp((vec2(normal.x, -normal.x) - u_controlSpecular.z)
        / max(.000001, 1.0 - u_controlSpecular.z), 0.0, 1.0) * profile;
    lobes /= 1.0 + u_controlSpecular.w * (1.0 - lobes);
    return lobes.x + lobes.y;
}
uniform bool u_appKitMenuComposition;
uniform vec4 u_menuBackdropFill;
uniform float u_menuBackdropSaturation;
uniform float u_menuBackdropLimit;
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

#if defined(CONTEXT_MENU) || defined(DOCK_SHELF)
void main() {
    vec2 localP = objectLocal(v_texcoord * 2.0 - 1.0);
    vec2 localPx = localP * u_objHalfSizePx;
#ifdef DOCK_SHELF
    vec3 contour = continuousRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx);
    float distPx = -sdObject(localPx, contour.x);
#else
    float shapeDistance = u_continuousCorners
        ? continuousRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx).x
        : sdRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx);
    float distPx = -sdObject(localPx, shapeDistance);
#endif
    vec2 gradient = vec2(dFdx(distPx), dFdy(distPx));
#ifdef DOCK_SHELF
    float fw = max(abs(gradient.x) + abs(gradient.y), 0.0001);
    float coverage = clamp(0.5 + distPx / fw, 0.0, 1.0);
#else
    float fw = max((abs(gradient.x) + abs(gradient.y)) * u_edgeAaScale, 0.0003);
    // QuartzCore glass_background_sdf_r_lpf uses analytic pixel coverage for
    // the material as well as its foreground. Sampling quality does not widen it.
    float nativeWidth = max(abs(gradient.x) + abs(gradient.y), 0.0001);
    float nativeCoverage = clamp(0.5 + distPx / nativeWidth, 0.0, 1.0);
    float coverage = u_materialStyle == 0 ? nativeCoverage : smoothstep(-fw, fw, distPx);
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
    if (coverage <= 0.0 && !(u_controlCenterComposition && u_materialStyle == 0)) discard;
#else
    if (coverage <= 0.0) discard;
#endif

#ifdef CONTEXT_MENU
    if (u_centerOpaque) {
        gl_FragColor = vec4(u_centerOpaqueColor.rgb, coverage * u_opacity);
        return;
    }
    if ((u_controlCenterComposition || u_notificationComposition) && u_materialStyle == 0) {
        // QuartzCore two-lobe geometry, shared by Control Center and notification cards.
        vec3 contour = continuousRoundedBox(localPx, u_objHalfSizePx, u_cornerRadiusPx);
        vec2 outward = contour.yz;
        if (u_objectRotation.x != 1.0 || u_objectRotation.y != 0.0)
            outward = vec2(u_objectRotation.x * outward.x + u_objectRotation.y * outward.y,
                           u_objectRotation.x * outward.y - u_objectRotation.y * outward.x);
        vec2 normalNdc = outward * u_objHalfSize / u_objHalfSizePx;
        vec2 t = clamp(distPx / max(u_controlRefraction.xy, vec2(.0001)), 0.0, 1.0);
        vec2 displacement = u_controlRefraction.zw * (1.0 - sqrt(t * (2.0 - t)))
            * step(vec2(.000001), u_controlRefraction.xy);
        vec2 base = objectWorld(localP);
        vec4 inner = controlBlurredSample(base + normalNdc * displacement.x, -distPx + displacement.x);
        // Native AIR SSA 421-430: undo premultiplication for the inner refraction only.
        inner = vec4(inner.rgb / max(inner.a, .000001), 1.0);
        float weight = u_controlRefractionMix.z * clamp((-distPx - u_controlRefractionMix.x)
            / max(.0001, u_controlRefractionMix.y - u_controlRefractionMix.x), 0.0, 1.0);
        vec4 outer = controlBlurredSample(base + normalNdc * displacement.y, -distPx + displacement.y);
        vec4 source = mix(inner, outer, weight);
        if (u_notificationComposition) {
            if (u_notificationCard) {
                vec4 blurFill = glassSampleRadius(base, u_notificationBlurFillRadius);
                vec3 face = source.rgb / max(source.a, .000001);
                vec3 fill = blurFill.rgb / max(blurFill.a, .000001);
                vec3 transmitted = mix(face, u_darkMode ? min(face, fill) : max(face, fill), u_notificationFace.w);
                vec3 color = mix(vec3(u_notificationFace.x), vec3(u_notificationFace.y), transmitted);
                color = mix(color, vec3(1.0), u_notificationFace.z);
                float specular = controlSpecularWeight(-distPx, nativeWidth, outward);
                color *= 1.0 + u_controlSpecularBias * specular * (3.0 - 2.0 * color);
                gl_FragColor = applyUserStyle(vec4(clamp(color, 0.0, 1.0), coverage * source.a * u_opacity));
                return;
            }
            source = controlBlurredSample(base, -distPx);
            source.rgb /= max(source.a, .000001);
            float luminance = dot(source.rgb, vec3(.2126, .7152, .0722));
            float saturation = mix(u_notificationOptics.y, 1.0, u_notificationSubdued);
            vec3 transmitted = mix(vec3(luminance), source.rgb, saturation);
            vec3 color = mix(transmitted, u_notificationTint.rgb, u_notificationTint.a);
            float depth = max(distPx, 0.0) / max(u_devicePixelRatio, 1.0);
            float rim = 1.0 - smoothstep(0.0, u_notificationOptics.x, depth);
            float direction = mix(0.55, 1.0, max(outward.y, 0.0));
            color = mix(color, u_notificationRim.rgb,
                        rim * direction * u_notificationRim.a * (1.0 - u_notificationSubdued));
            gl_FragColor = applyUserStyle(vec4(color, coverage * source.a * u_opacity));
            return;
        }
        float luma = dot(source.rgb, vec3(.2126, .7152, .0722));
        vec3 saturated = mix(vec3(luma), source.rgb, u_controlYcc.z);
        vec3 color = clamp(vec3(u_controlYcc.x) + saturated * (u_controlYcc.y - u_controlYcc.x), 0.0, 1.0);
        float specular = controlSpecularWeight(-distPx, nativeWidth, outward);
        float faceAlpha = coverage * source.a;
        float alpha = faceAlpha + (1.0 - faceAlpha) * specular;
        if (alpha <= .000001) discard;
        // Native SSA 827-853: shade the composited edge, then recover straight RGB for Qt blending.
        vec2 originalUV = backdropUV(base);
        if (u_controlOriginalFlipY) originalUV.y = 1.0 - originalUV.y;
        vec3 original = texture2D(u_controlOriginalTex, originalUV).rgb;
        vec3 composite = original * (1.0 - faceAlpha) + color * coverage;
        vec3 biased = composite * (1.0 + u_controlSpecularBias * specular * (3.0 - 2.0 * composite));
        color = clamp((biased - (1.0 - alpha) * original) / alpha, 0.0, 1.0);
        if (u_controlContrastWidth > 0.0) {
            float border = coverage * (1.0 - clamp(.5 + (distPx - u_controlContrastWidth) / nativeWidth, 0.0, 1.0));
            color = mix(color, u_controlContrastInk.rgb, border);
        }
        gl_FragColor = applyUserStyle(vec4(color, alpha * u_opacity));
        return;
    }
    if (u_appKitMenuComposition && u_materialStyle == 0) {
        // NSVisualEffectViewCoreUIImpl materials 24 / 5: sample without lensing.
        vec3 source = texture2D(u_blurredTex, backdropUV(objectWorld(localP))).rgb;
        // QuartzCore colorSaturate, 0x18deb30a0. The red diagonal uses
        // 0.7873, not 1 - 0.2126; retain the native matrix coefficients.
        float amount = u_menuBackdropSaturation;
        vec3 weights = vec3(0.2126, 0.7152, 0.0722);
        vec3 offDiagonal = weights - amount * weights;
        vec3 diagonal = vec3(0.2126, 0.7152, 0.0722)
            + amount * vec3(0.7873, 0.2848, 0.9278);
        vec3 saturated = vec3(dot(source, vec3(diagonal.x, offDiagonal.y, offDiagonal.z)),
                              dot(source, vec3(offDiagonal.x, diagonal.y, offDiagonal.z)),
                              dot(source, vec3(offDiagonal.x, offDiagonal.y, diagonal.z)));
        vec3 color = mix(saturated, u_menuBackdropFill.rgb, u_menuBackdropFill.a);
        color = u_darkMode ? max(color, vec3(u_menuBackdropLimit))
                           : min(color, vec3(u_menuBackdropLimit));
        float rim = u_menuMaterialRimWidth > 0.0
            ? 1.0 - smoothstep(0.0, max(nativeWidth, u_menuMaterialRimWidth), max(0.0, distPx)) : 0.0;
        color = mix(color, u_menuMaterialRim.rgb, rim * u_menuMaterialRim.a);
        gl_FragColor = applyUserStyle(vec4(color, coverage * u_opacity));
        return;
    }
#endif

    float depthPx = max(distPx, 0.0);
    float rimDepth = depthPx / max(u_devicePixelRatio, 1.0);
    vec2 normal = -gradient / max(length(gradient), 0.000001);
#ifdef DOCK_SHELF
    vec2 base = objectWorld(localP);
    vec4 backdrop;
    if (u_materialStyle == 0) {
        // QuartzCore glass_background_sdf_r_lpf, with resolved lobe parameters.
        vec2 height = max(u_dockRefraction.xy, vec2(0.0001));
        vec2 t = clamp(depthPx / height, 0.0, 1.0);
        vec2 displacement = u_dockRefraction.zw * (1.0 - sqrt(t * (2.0 - t)));
        vec2 refractionNormal = normal;
        if (-distPx == contour.x) {
            refractionNormal = vec2(u_objectRotation.x * contour.y + u_objectRotation.y * contour.z,
                                    u_objectRotation.x * contour.z - u_objectRotation.y * contour.y);
        }
        vec2 normalNdc = refractionNormal * u_objHalfSize / u_objHalfSizePx;
        vec4 inner = texture2D(u_blurredTex, backdropUV(base + normalNdc * displacement.x));
        backdrop = vec4(dockSampleColor(inner.rgb) / max(inner.a, dockSampleEpsilon), 1.0);
        float outerWeight = u_dockRefractionMix.z * clamp(
            (-distPx - u_dockRefractionMix.x)
                / (u_dockRefractionMix.y - u_dockRefractionMix.x), 0.0, 1.0);
        if (outerWeight > 0.0) {
            // QuartzCore mixes all four channels with the premultiplied outer sample.
            vec4 outer = texture2D(u_blurredTex, backdropUV(base + normalNdc * displacement.y));
            backdrop = mix(backdrop, vec4(dockSampleColor(outer.rgb), outer.a), outerWeight);
        }
    } else {
        backdrop = vec4(texture2D(u_blurredTex, backdropUV(base)).rgb, 1.0);
    }
#else
    float lensDecay = max(u_cornerRadiusPx * 0.17, min(u_objHalfSizePx.x, u_objHalfSizePx.y) * 0.033);
    float amplitude = mix(0.018, 0.44, u_curvature) * u_fPower * 0.90;
    vec2 sampleP = localP * (1.0 - amplitude * exp(-depthPx / max(lensDecay, 1.0)));
    vec3 backdrop = texture2D(u_blurredTex, backdropUV(objectWorld(sampleP))).rgb;
#endif

    // 对下层窗口的合成画面统一洗色；亮度随真实背景变化，不在面板底部叠加固定渐变。
#ifdef DOCK_SHELF
    // A light smoke tint transmits the desktop color, with reflections at the thin outer rim.
    float transmission = mix(u_materialStyle == 1 ? 0.30 : 0.46, 0.80, u_liquidGlassTransparency);
    // The Qt blend state expects straight RGB and applies the alpha itself.
    vec3 backdropColor = backdrop.rgb / max(backdrop.a, dockSampleEpsilon);
    vec3 color = mix(vec3(0.083, 0.112, 0.084), backdropColor, transmission);
    float rim = 1.0 - smoothstep(0.0, 1.25, rimDepth);
    color = mix(color, vec3(1.0), rim * mix(0.08, 0.21, abs(normal.y)));
    coverage *= backdrop.a;
#else
    float luminance = dot(backdrop, vec3(0.2126, 0.7152, 0.0722));
    vec3 saturated = mix(vec3(luminance), backdrop, 1.354);
    vec3 color = saturated * 0.6433 + vec3(0.1191, 0.1500, 0.1525);
    float upper = max(normal.y, 0.0);
    float lower = max(-normal.y, 0.0);
    float edge = 1.0 - smoothstep(0.15, 1.05, depthPx);
    color = mix(color, vec3(0.238, 0.266, 0.248), edge * (1.0 - upper) * 0.60);
    color += upper * exp(-depthPx / 1.32) * vec3(0.2265, 0.2270, 0.1282);
    float lowerBand = (rimDepth - 2.28) / 1.67;
    color += lower * exp(-lowerBand * lowerBand) * vec3(-0.0807, -0.0450, 0.0587);
#endif
    gl_FragColor = applyUserStyle(vec4(color, coverage * u_opacity));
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
        float transmission = u_liquidGlassTransparency * (u_materialStyle == 1 ? 0.085 : 0.15);
        vec3 neutral = whiteSurface ? vec3(0.965, 0.967, 0.974) : vec3(0.145);
        color.rgb = mix(neutral, transmitted, transmission);
        if (u_materialStyle == 0) {
            float edge = exp(-pow((rimDepth - 0.65) / 0.75, 2.0));
            float light = 0.35 + 0.65 * abs(dot(normal, normalize(vec2(-0.55, 0.84))));
            color.rgb += edge * light * (whiteSurface ? -0.055 : 0.06);
        }
        color.rgb += (rand(gl_FragCoord.xy) - 0.5) * u_noise;
        color.a = smoothstep(-fw, fw, dist) * u_opacity;
        gl_FragColor = applyUserStyle(color);
        return;
    }

    if (u_materialStyle == 1) {
        // iOS 18 材质：磨砂之上只叠一层中性色洗，没有曲面折射与边缘反光。
        // 先按亮度放大色差，让壁纸的冷暖在被磨平之后仍然可辨。
        float luma = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
        color.rgb = clamp(vec3(luma) + (color.rgb - vec3(luma)) * u_saturation, 0.0, 1.0);
        vec3 washColor = whiteSurface ? vec3(0.972, 0.976, 0.984)
                                      : (u_darkMode ? vec3(0.055, 0.058, 0.067)
                                                    : vec3(0.086, 0.094, 0.110));
        color.rgb = mix(color.rgb, washColor, u_frost);
        if (u_noise > 0.0) {
            vec4 noiseVal = vec4(vec3(rand(gl_FragCoord.xy) - 0.5), 0.0);
            color.rgb += noiseVal.rgb * u_noise;
        }
        // 描边按距离场贴住轮廓内侧，宽度固定为一设备像素；亮色表面上改用深描边。
        float hairline = 1.0 - smoothstep(0.35, 1.15, rimDepth * u_devicePixelRatio);
        vec3 hairColor = whiteSurface ? vec3(0.24, 0.25, 0.28) : vec3(1.0);
        color.rgb = mix(color.rgb, hairColor, hairline * u_hairline);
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
        vec3 reflection = mix(vec3(0.76, 0.89, 0.92), sqrt(clamp(color.rgb, 0.0, 1.0)), 0.38);
        color.rgb = mix(color.rgb, reflection, highlight);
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
            // 透明沿最外侧的反射偏中性，内侧带保留折射颜色。
            float innerColor = smoothstep(0.8, 2.6, depthPx) * (1.0 - smoothstep(3.3, 7.0, depthPx));
            float rimChroma = u_liquidGlassTransparency * horizontalRim
                * (innerColor * (u_darkMode ? 0.16 : 0.23) - outer * 0.15);
            float rimLuma = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
            color.rgb += (color.rgb - vec3(rimLuma)) * rimChroma;
            // 按每个通道剩余的亮度空间叠加反光，避免高光把亮色纹理截成同一颜色。
            vec3 channel = clamp(color.rgb, 0.0, 1.0);
            // The light transmission expands chroma. Use linear headroom so a
            // bright reflection preserves separation between saturated colors.
            vec3 reflectance = u_darkMode ? channel * channel : channel;
            vec3 glintHeadroom = vec3(1.0) - reflectance * u_liquidGlassTransparency;
            vec3 glintTint = mix(vec3(0.84, 0.96, 0.92), vec3(0.84, 0.96, 1.0), frost);
            color.rgb += glintHeadroom * glintTint * horizontalRim * glintLevel;

            // 折射色随最外侧的反射增强，主色已占优势时保留原有层次。
            vec3 rimColor = clamp(color.rgb, 0.0, 1.0);
            float strongest = max(max(rimColor.r, rimColor.g), rimColor.b);
            float weakest = min(min(rimColor.r, rimColor.g), rimColor.b);
            float middle = rimColor.r + rimColor.g + rimColor.b - strongest - weakest;
            float dominance = (strongest - middle) / max(strongest - weakest, 0.001);
            float warmth = smoothstep(0.0, u_darkMode ? 0.11 : 0.17, rimColor.r - rimColor.b);
            float colorRetention = mix(0.30, 1.0, warmth) * (1.0 - smoothstep(0.46, 0.78, dominance));
            float outerColor = exp(-depthPx / 1.14) * (u_darkMode ? 2.1 : 2.45);
            float colorBoost = u_liquidGlassTransparency * horizontalRim * outerColor;
            float reflectedLuma = dot(rimColor, vec3(0.2126, 0.7152, 0.0722));
            vec3 reflectedColor = clamp(rimColor + (rimColor - vec3(reflectedLuma)) * colorBoost, 0.0, 1.0);
            color.rgb += (reflectedColor - rimColor) * colorRetention;

            // 底边的冷色反光主要落在透明轮廓的第一行，并保留高饱和暖色的折射。
            float lowerRim = max(-normal.y, 0.0) * horizontalRim;
            float clearGlint = lowerRim * u_liquidGlassTransparency * exp(-depthPx * 0.92);
            float coolReflection = 1.0 - smoothstep(0.015, 0.19, rimColor.r - rimColor.b);
            vec3 lowerGlint = u_darkMode ? vec3(4.0, 7.0, 13.0) : vec3(3.0, 15.0, 22.0);
            color.rgb += lowerGlint * (clearGlint * coolReflection / 255.0);

            // 反射在轮廓内侧有一层较宽的暖色过渡，外侧的尖峰仍保留底图色。
            float reflectionOffset = (depthPx - 1.72) / 1.24;
            float innerReflection = exp(-reflectionOffset * reflectionOffset) * horizontalRim;
            vec3 upperReflection = u_darkMode
                ? mix(vec3(0.0), vec3(7.5, 2.0, 0.75), frost)
                : mix(vec3(11.0, 5.0, 3.0), vec3(5.0, 1.5, 0.75), frost);
            vec3 lowerReflection = u_darkMode ? vec3(0.0)
                : mix(vec3(3.8, 0.50, 0.0), vec3(1.5, 3.8, 0.75), frost);
            color.rgb += innerReflection * mix(lowerReflection, upperReflection, upperEdge) / 255.0;

            // 侧边接触线在暗色和磨砂材质上更明显，宽度小于一个原生像素。
            float contactDistance = dist * depthScale;
            float contact = (1.0 - horizontalRim) * exp(-contactDistance * contactDistance * 2.8);
            float contactOpacity = u_darkMode ? 0.82 : 0.72 * frost;
            sideContactAlpha = contact * contactOpacity;
            color.rgb = mix(color.rgb, vec3(0.008, 0.021, 0.025), sideContactAlpha);
        }
        float hairline = 1.0 - smoothstep(0.35, 1.35, depthPx);
        // 保留边缘后方的颜色对比，描边只增加窄带反光。
        if (desktopCard && u_darkMode)
            hairline *= 1.0 - u_desktopDarkSideReflectionReduction * u_liquidGlassTransparency * (1.0 - horizontalRim);
        color.rgb += hairline * (u_darkMode ? vec3(0.09, 0.13, 0.14) : vec3(0.04, 0.07, 0.08));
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
    // 外沿反射天空色，内沿细暗边表现厚度；反光沿圆角连续转向。
    float reflection = outerRim * (0.22 + 0.65 * keyLight + 0.25 * returnLight);
    vec3 rimColor = u_darkMode ? vec3(0.56, 0.76, 0.80) : vec3(0.82, 0.94, 0.98);
    color.rgb *= 1.0 - innerRim * (u_darkMode ? 0.28 : 0.19);
    color.rgb = mix(color.rgb, rimColor, reflection * (u_darkMode ? 0.38 : 0.44));

    // 解析覆盖率保持圆角透明边缘平滑。
    float alpha = smoothstep(-fw, fw, dist);
    color.a = alpha * u_opacity;

    gl_FragColor = applyUserStyle(color);
}
#endif
