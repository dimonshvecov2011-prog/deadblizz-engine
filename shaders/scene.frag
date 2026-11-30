#version 450

layout(set = 0, binding = 0, std140) uniform SceneUniform {
    mat4 view_projection;
    mat4 light_view_projection;
    vec4 light_direction;
    vec4 light_color_ambient;
    vec4 camera_position;
    vec4 shadow_parameters;
} scene;

layout(set = 0, binding = 1) uniform sampler2D base_color_texture;
layout(set = 0, binding = 2) uniform sampler2D shadow_map;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
    vec4 material_parameters;
} pc;

layout(location = 0) in vec2 frag_uv;
layout(location = 1) in vec3 frag_world_normal;
layout(location = 3) in vec4 frag_light_position;
layout(location = 0) out vec4 out_color;

float shadow_visibility(vec3 normal) {
    if (scene.shadow_parameters.z < 0.5) {
        return 1.0;
    }

    vec4 light_position = frag_light_position +
                          scene.light_view_projection * vec4(normal * scene.shadow_parameters.y, 0.0);
    vec3 projected = light_position.xyz / light_position.w;
    vec2 uv = projected.xy * 0.5 + 0.5;
    if (projected.z < 0.0 || projected.z > 1.0 ||
        any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
        return 1.0;
    }

    vec2 texel = 1.0 / vec2(textureSize(shadow_map, 0));
    float visibility = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 sample_uv = uv + vec2(x, y) * texel;
            if (any(lessThan(sample_uv, vec2(0.0))) ||
                any(greaterThan(sample_uv, vec2(1.0)))) {
                visibility += 1.0;
            } else {
                float closest_depth = texture(shadow_map, sample_uv).r;
                visibility += projected.z - scene.shadow_parameters.x <= closest_depth ? 1.0 : 0.0;
            }
        }
    }
    return visibility / 9.0;
}

void main() {
    vec4 base_color = texture(base_color_texture, frag_uv) * pc.base_color_factor;
    if (pc.material_parameters.x > 0.5 &&
        base_color.a < pc.material_parameters.y) {
        discard;
    }
    vec3 normal = normalize(frag_world_normal);
    float lambert = max(dot(normal, normalize(scene.light_direction.xyz)), 0.0);
    float visibility = shadow_visibility(normal);
    vec3 ambient = vec3(clamp(scene.light_color_ambient.a, 0.0, 1.0));
    vec3 lighting = ambient + lambert * scene.light_color_ambient.rgb * visibility;

    out_color = vec4(base_color.rgb * lighting, base_color.a);
}
