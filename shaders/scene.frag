#version 450

layout(set = 0, binding = 0, std140) uniform SceneUniform {
    mat4 view_projection;
    vec4 light_direction;
    vec4 light_color_ambient;
    vec4 camera_position;
} scene;

layout(set = 0, binding = 1) uniform sampler2D base_color_texture;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
} pc;

layout(location = 0) in vec2 frag_uv;
layout(location = 1) in vec3 frag_world_normal;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 base_color = texture(base_color_texture, frag_uv) * pc.base_color_factor;
    vec3 normal = normalize(frag_world_normal);
    float lambert = max(dot(normal, normalize(scene.light_direction.xyz)), 0.0);
    vec3 ambient = vec3(clamp(scene.light_color_ambient.a, 0.0, 1.0));
    vec3 lighting = ambient + lambert * scene.light_color_ambient.rgb;

    out_color = vec4(base_color.rgb * lighting, base_color.a);
}
