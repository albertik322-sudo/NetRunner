#version 440
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec4 color;
layout(location=3) in vec4 attributes;
layout(location=4) in vec3 offset;
layout(location=0) out vec3 world;
layout(location=1) out vec3 n;
layout(location=2) out vec4 paint;
layout(location=3) out vec4 info;
layout(std140,binding=0) uniform Frame {
    mat4 mvp;
    vec4 props; // seconds, dark, device size, pixels per plan unit
    vec4 area;  // drawing bounds
    vec4 view;  // viewer direction and visibility of reflected waves
    vec4 propagation; // pulse distance in metres, slowed phase velocity
} f;
void main(){
    world=position+offset*f.props.z;
    n=normal;
    paint=color;
    info=attributes;
    gl_Position=f.mvp*vec4(world,1.);
}
