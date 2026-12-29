#version 440
layout(location=0) in vec3 vertex;
layout(location=0) out vec3 cell;
layout(location=1) out vec3 point;
layout(location=2) out float onWall;
layout(std140,binding=0) uniform Frame {
    mat4 mvp;
    vec4 props; // seconds, dark, device size, pixels per plan unit
    vec4 area;  // drawing bounds
    vec4 view;  // viewer direction and visibility of reflected waves
    vec4 propagation; // pulse distance in metres, slowed phase velocity
    vec4 tx;       // xyz relative to current storey, period in plan units
    vec4 grid;     // nx, ny, nz, number of compositing slices
    vec4 tint;     // sRGB, normalised opacity per transmitter
    vec4 sampleAt; // normalised probe height, section mode, cycles, use echoes
} f;
void main(){
    onWall=vertex.z<0.?1.:0.;
    float z=onWall>.5?-1.-vertex.z:(vertex.z+.5)/f.grid.w;
    if(onWall<.5&&(f.sampleAt.y>.5||vertex.z==min(f.grid.w-1.,floor(f.grid.w*f.sampleAt.x))))z=f.sampleAt.x;
    cell=vec3(vertex.xy,z);
    point=vec3(f.area.xy+cell.xy*f.area.zw,mix(-14.,14.,z));
    gl_Position=f.mvp*vec4(point,1.);
}
