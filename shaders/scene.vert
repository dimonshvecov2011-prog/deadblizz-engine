#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;

layout(set = 0, binding = 0, std140) uniform SceneUniform {
    mat4 view_projection;
    vec4 light_direction;
    vec4 light_color_ambient;
    vec4 camera_position;
} scene;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
} pc;

layout(location = 0) out vec2 frag_uv;
layout(location = 1) out vec3 frag_world_normal;

void main() {
    vec4 world_position = pc.model * vec4(in_position, 1.0);
    mat3 normal_matrix = transpose(inverse(mat3(pc.model)));

    gl_Position = scene.view_projection * world_position;
    frag_uv = in_uv;
    frag_world_normal = normal_matrix * in_normal;
}
