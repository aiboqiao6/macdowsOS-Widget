#version 120
// QuartzCore 26B131 variable_blur_downsample_frag_lpf, SSA 12-89.
// Keep the native fragment path's float weights (the Metal compute path uses half weights).
varying vec2 v_texcoord;
uniform sampler2D u_texture;
uniform vec2 u_texelSize;
void main() {
    vec2 nearStep = 1.9600850343704224 * u_texelSize;
    vec2 farStep = 3.9206759929656982 * u_texelSize;
    vec4 axial = texture2D(u_texture, v_texcoord + vec2(nearStep.x, 0.0))
        + texture2D(u_texture, v_texcoord - vec2(nearStep.x, 0.0))
        + texture2D(u_texture, v_texcoord + vec2(0.0, nearStep.y))
        + texture2D(u_texture, v_texcoord - vec2(0.0, nearStep.y));
    vec4 diagonal = texture2D(u_texture, v_texcoord + nearStep)
        + texture2D(u_texture, v_texcoord - nearStep)
        + texture2D(u_texture, v_texcoord + vec2(nearStep.x, -nearStep.y))
        + texture2D(u_texture, v_texcoord + vec2(-nearStep.x, nearStep.y));
    vec4 farAxial = texture2D(u_texture, v_texcoord + vec2(farStep.x, 0.0))
        + texture2D(u_texture, v_texcoord - vec2(farStep.x, 0.0))
        + texture2D(u_texture, v_texcoord + vec2(0.0, farStep.y))
        + texture2D(u_texture, v_texcoord - vec2(0.0, farStep.y));
    gl_FragColor = texture2D(u_texture, v_texcoord) * .10549700260162354
        + axial * .09018599987030029
        + diagonal * .07709799706935883
        + farAxial * .05634099990129471;
}
