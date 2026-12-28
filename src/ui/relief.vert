#version 440
layout(location=0) in vec4 qt_Vertex;
layout(location=1) in vec2 qt_MultiTexCoord0;
layout(location=0) out vec2 surface;
layout(location=1) out vec4 wave;

layout(std140,binding=0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 area;       // atlas relative to transmitter, in canvas units
    vec4 camera;     // cos and sin of bearing, cos and sin of pitch
    vec4 frame;      // centre, horizontal scale and vertical relief in pixels
    vec4 carrier;    // spacing, cycles, direct power at 1 m and exponent x10
    vec4 radio;      // vertical separation, dBm, specular enabled, dark theme
    float naturalScale;
} u;
layout(binding=1) uniform sampler2D lossMap;
const float tau=6.28318530718;
const float h=.125;
vec2 decode(vec2 value){return (value*255.-vec2(128.))/127.;}
// Use the same delayed, display-scale carrier as the overhead map.
vec3 copyField(vec2 encoded,vec2 phase,float gate){
    vec2 v=decode(encoded);
    float len=length(v);
    float db=len*120.-155.+u.radio.y;
    return vec3(dot(v,phase)/max(.01,len),db,gate*smoothstep(.01,.08,len));
}
float volts(vec3 ray,float reference){
    // dBm differences to relative voltage. The common display gain is
    // compressed only after the signed fields have been combined.
    return exp2(min(0.,(ray.y-reference)*.1660964))*ray.z;
}
float refLevel(vec3 ray){
    return ray.z>.0001?ray.y:-180.;
}
vec3 overview(vec2 p){
    vec2 uv=clamp((p-u.area.xy)/u.area.zw,vec2(.0015),vec2(.9985))*vec2(1.,h);
    vec3 sheet=textureLod(lossMap,uv,0.).rgb;
    vec3 echoes=textureLod(lossMap,uv+vec2(0.,h),0.).rgb;
    vec3 other=textureLod(lossMap,uv+vec2(0.,2.*h),0.).rgb;
    vec3 back=textureLod(lossMap,uv+vec2(0.,3.*h),0.).rgb;
    vec3 edgeA=textureLod(lossMap,uv+vec2(0.,4.*h),0.).rgb;
    vec3 edgeB=textureLod(lossMap,uv+vec2(0.,5.*h),0.).rgb;
    vec3 gates=textureLod(lossMap,uv+vec2(0.,7.*h),0.).rgb;
    vec2 through=decode(vec2(sheet.g,back.g));
    float range=length(vec3(p,u.radio.x));
    float freeDb=u.carrier.z-u.carrier.w*.43429448*log(max(1.,range*.1));
    float direct=freeDb-clamp(127.*(1.-length(through)),0.,127.);
    float gain=gates.r;
    float angle=tau*(range/u.carrier.x-u.carrier.y);
    float primary=dot(through,vec2(cos(angle),sin(angle)))/max(.01,length(through));
    vec2 phase=vec2(cos(tau*u.carrier.y),sin(tau*u.carrier.y));
    vec3 a=copyField(echoes.rg,phase,gates.g*u.radio.z);
    vec3 b=copyField(vec2(echoes.b,other.r),phase,gates.b*u.radio.z);
    vec3 c=copyField(edgeA.rg,phase,edgeA.b);
    vec3 d=copyField(edgeB.rg,phase,edgeB.b);
    float strongest=max(direct,max(max(refLevel(a),refLevel(b)),max(refLevel(c),refLevel(d))));
    float line=volts(vec3(primary,direct,gain),strongest);
    float ra=volts(a,strongest),rb=volts(b,strongest);
    float ea=volts(c,strongest),eb=volts(d,strongest);
    float amplitude=smoothstep(-106.,-33.,strongest);
    float reflected=a.x*ra+b.x*rb;
    float sum=line*primary+reflected+c.x*ea+d.x*eb;
    float height=amplitude*sum*inversesqrt(1.+.32*sum*sum);
    return vec3(height,amplitude*min(line+ra+rb+ea+eb,1.3),amplitude*reflected);
}
// Four tiles carry real and imaginary 16-bit components with and without
// specular paths. Interpolating before decoding is linear in voltage.
float componentAt(vec2 uv, float k){
    vec2 code=textureLod(lossMap,vec2(uv.x,(uv.y+k)*.25),0.).rg;
    return (dot(code,vec2(65280.,255.))-32768.)/32767.;
}
vec3 closeUp(){
    vec2 uv=clamp(surface,vec2(.006),vec2(.994));
    vec2 total=vec2(componentAt(uv,0.),componentAt(uv,1.));
    vec2 base=vec2(componentAt(uv,2.),componentAt(uv,3.));
    vec2 field=mix(base,total,u.radio.z);
    vec2 phase=vec2(cos(tau*u.carrier.y),sin(tau*u.carrier.y));
    return vec3(dot(field,phase),length(field),dot(field-base,phase));
}
void main(){
    surface=qt_MultiTexCoord0;
    vec3 voltage;
    if(u.naturalScale>.5)
        voltage=closeUp();
    else
        voltage=overview(u.area.xy+surface*u.area.zw);
    vec2 offset=(surface-.5)*u.area.zw;
    vec2 axis=vec2(dot(offset,vec2(u.camera.x,-u.camera.y)),dot(offset,u.camera.yx));
    float fade=1.-smoothstep(.42,.5,max(abs(surface.x-.5),abs(surface.y-.5)));
    float height=voltage.x*fade;

    wave=vec4(height,voltage.yz,axis.y/max(u.area.w,1.));
    vec2 pos=u.frame.xy+axis*vec2(1.,u.camera.w)*u.frame.z;
    pos.y-=height*u.frame.w*u.camera.z;
    gl_Position=u.qt_Matrix*vec4(pos,qt_Vertex.z,1.);
}
