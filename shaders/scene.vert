#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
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
layout(location = 1) out vec3 frag_world_normal;
layout(location = 3) out vec4 frag_light_position;

void main() {
    vec4 world_position = pc.model * vec4(in_position, 1.0);
    mat3 normal_matrix = transpose(inverse(mat3(pc.model)));

    gl_Position = scene.view_projection * world_position;
    frag_uv = in_uv;
    frag_world_normal = normal_matrix * in_normal;
    frag_light_position = scene.light_view_projection * world_position;
}
