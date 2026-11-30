#version 450

layout(set = 0, binding = 1) uniform sampler2D base_color_texture;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color_factor;
    vec4 material_parameters;
} pc;

layout(location = 0) in vec2 frag_uv;

void main() {
    if (pc.material_parameters.x > 0.5) {
        float alpha = texture(base_color_texture, frag_uv).a * pc.base_color_factor.a;
        if (alpha < pc.material_parameters.y) {
            discard;
        }
    }
}
