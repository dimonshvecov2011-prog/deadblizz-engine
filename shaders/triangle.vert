#version 450

layout(location = 0) out vec3 vertex_color;

const vec2 positions[3] = vec2[3](
    vec2(0.0, -0.65),
    vec2(0.62, 0.55),
    vec2(-0.62, 0.55)
);

const vec3 colors[3] = vec3[3](
    vec3(1.0, 0.18, 0.12),
    vec3(0.12, 0.85, 0.35),
    vec3(0.18, 0.40, 1.0)
);

void main()
{
    gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
    vertex_color = colors[gl_VertexIndex];
}
