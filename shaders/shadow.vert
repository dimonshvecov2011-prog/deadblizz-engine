#version 450

layout(location = 0) in vec3 in_position;
layout(location = 2) in vec2 in_uv;

layout(set = 0, binding = 0, std140) uniform SceneUniform {
    mat4 view_projection;
    mat4 light_view_projection;
    vec4 light_direction;
    vec4 light_color_ambient;
    vec4 camera_position;
    vec4 shadow_parameters;
} scene;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
    vec4 material_parameters;
} pc;

layout(location = 0) out vec2 frag_uv;

void main() {
    gl_Position = scene.light_view_projection * pc.model * vec4(in_position, 1.0);
    frag_uv = in_uv;
}
