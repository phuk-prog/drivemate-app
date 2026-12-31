#pragma once
// The programs that the map runs on the graphics chip.

namespace dm::map::parts {

inline const char* const kFillVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
uniform mat4 u_matrix;
void main() { gl_Position = u_matrix * vec4(a_pos, 0.0, 1.0); }
)";

inline const char* const kLineVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_normal;
uniform mat4 u_matrix;
uniform float u_half;
void main() { gl_Position = u_matrix * vec4(a_pos + a_normal * u_half, 0.0, 1.0); }
)";

inline const char* const kColorFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
out vec4 o_color;
void main() { o_color = u_color; }
)";

// Screen-space haze: full opacity at the top, none at u_half (fraction of height).
inline const char* const kHazeVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
out float v_y;
void main() {
  v_y = 1.0 - a_pos.y;  // 0 at the top of the screen
  gl_Position = vec4(a_pos.x * 2.0 - 1.0, a_pos.y * 2.0 - 1.0, 0.0, 1.0);
}
)";

inline const char* const kHazeFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
uniform vec4 u_passed;  // the sky higher up
uniform float u_half;
in float v_y;
out vec4 o_color;
void main() {
  float a = 1.0 - smoothstep(0.0, u_half, v_y);
  o_color = vec4(mix(u_passed.rgb, u_color.rgb, smoothstep(0.0, 0.7 * u_half, v_y)), u_color.a * a * 0.92);
}
)";

inline const char* const kRouteVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_normal;
layout(location = 2) in float a_dist;
uniform mat4 u_matrix;
uniform float u_half;
uniform float u_farW;  // beyond this depth the line stops getting thinner
out highp float v_dist;
void main() {
  v_dist = a_dist;
  float w = (u_matrix * vec4(a_pos, 0.0, 1.0)).w;
  gl_Position = u_matrix * vec4(a_pos + a_normal * u_half * max(1.0, w / u_farW), 0.0, 1.0);
}
)";

inline const char* const kRouteFs = R"(#version 300 es
precision highp float;
uniform vec4 u_color;
uniform vec4 u_passed;
uniform float u_progress;
uniform highp vec2 u_back[8];  // from and to along the route: the next stretches of the way back, beside the way there (kBacks)
uniform highp float u_dash;  // metres from one white stripe to the next, 0: none
uniform highp float u_gap;   // where in that the stripe begins, 0 to 1
in highp float v_dist;
out vec4 o_color;
void main() {
  o_color = v_dist < u_progress ? u_passed : u_color;
  if (v_dist >= u_progress)
    for (int k = 0; k < 8; ++k)
      if (v_dist > u_back[k].x && v_dist < u_back[k].y) {
        o_color.rgb = mix(o_color.rgb, u_passed.rgb, 0.55);
        break;
      }
  if (u_dash > 0.0 && v_dist >= u_progress && fract(v_dist / u_dash) > u_gap) o_color = vec4(1.0, 1.0, 1.0, u_color.a);
}
)";

// Buildings with their height: fainter the further off, and gone before they are far.
inline const char* const kHighVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_up;  // metres above the ground, light
layout(location = 2) in vec2 a_part;  // wall, roof or tree, and metres along the wall
uniform mat4 u_matrix;
uniform highp float u_farW;
uniform highp float u_carW;  // the depth at the car: nothing stands behind it
out mediump float v_light;
out mediump float v_near;
out highp vec3 v_part;  // which part, along the wall, up it
void main() {
  gl_Position = u_matrix * vec4(a_pos, a_up.x, 1.0);
  v_light = a_up.y;
  v_part = vec3(a_part, a_up.x);
  v_near = (1.0 - smoothstep(0.55 * u_farW, u_farW, gl_Position.w)) * smoothstep(0.84 * u_carW, 0.97 * u_carW, gl_Position.w);
}
)";

inline const char* const kHighFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
uniform vec4 u_passed;  // roofs
uniform vec4 u_tree;
uniform vec4 u_glass;  // alpha: how strong the windows are, 0 for none
in float v_light;
in float v_near;
in highp vec3 v_part;
out vec4 o_color;
void main() {
  vec3 c = v_part.x > 1.5 ? u_tree.rgb : v_part.x > 0.5 ? u_passed.rgb : u_color.rgb;
  // Where a pixel is the size of a window there are none: they would only flicker.
  highp vec2 at = v_part.yz * vec2(1.0 / 2.7, 1.0 / 2.8);
  highp float blur = max(fwidth(at.x), fwidth(at.y));
  if (u_glass.a > 0.0 && v_part.x < 0.5 && v_part.y >= 0.0) {
    highp vec2 f = fract(at);
    float e = clamp(blur, 0.02, 0.5);
    float pane = smoothstep(0.26 - e, 0.26 + e, f.x) * (1.0 - smoothstep(0.74 - e, 0.74 + e, f.x)) *
                 smoothstep(0.34 - e, 0.34 + e, f.y) * (1.0 - smoothstep(0.78 - e, 0.78 + e, f.y));
    c = mix(c, u_glass.rgb, pane * u_glass.a * (1.0 - smoothstep(0.18, 0.45, blur)));
  }
  o_color = vec4(min(c * v_light, 1.0), u_color.a * v_near);
}
)";

// Hills: how light (up to 1) or dark (down to -1) the slope is, at each corner of the net over the ground.
inline const char* const kHillVs = R"(#version 300 es
layout(location = 0) in vec3 a_at;
uniform mat4 u_matrix;
out float v_shade;
void main() { v_shade = a_at.z; gl_Position = u_matrix * vec4(a_at.xy, 0.0, 1.0); }
)";

// u_color: how strong the light side is, then the dark one.
inline const char* const kHillFs = R"(#version 300 es
precision mediump float;
in float v_shade;
uniform vec4 u_color;
out vec4 o_color;
void main() { o_color = v_shade > 0.0 ? vec4(1.0, 1.0, 1.0, v_shade * u_color.x) : vec4(0.0, 0.0, 0.0, -v_shade * u_color.y); }
)";

// What stands on the road: coloured shapes in metres. u_color: how light and how plain.
inline const char* const kSceneVs = R"(#version 300 es
layout(location = 0) in vec3 a_at;
layout(location = 1) in vec4 a_color;
uniform mat4 u_matrix;
uniform highp float u_farW;
out mediump vec4 v_color;
void main() {
  gl_Position = u_matrix * vec4(a_at, 1.0);
  v_color = vec4(a_color.rgb, a_color.a * (1.0 - smoothstep(0.6 * u_farW, u_farW, gl_Position.w)));
}
)";

inline const char* const kSceneFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
in vec4 v_color;
out vec4 o_color;
void main() { o_color = v_color * u_color; }
)";

// A picture of the ground on its square. u_color: how bright it is.
inline const char* const kPictureVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
uniform mat4 u_matrix;
out vec2 v_at;
void main() { v_at = a_pos; gl_Position = u_matrix * vec4(a_pos, 0.0, 1.0); }
)";

inline const char* const kPictureFs = R"(#version 300 es
precision mediump float;
uniform sampler2D u_picture;
uniform vec4 u_color;
in vec2 v_at;
out vec4 o_color;
void main() { o_color = vec4(texture(u_picture, v_at).rgb * u_color.rgb, 1.0); }
)";

}  // namespace dm::map::parts
