#version 440
layout(location=0) in vec2 surface;
layout(location=1) in vec4 wave;

layout(location=0) out vec4 fragColor;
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
void main(){
    float dark=u.radio.w;
    float fade=1.-smoothstep(.38,.5,max(abs(surface.x-.5),abs(surface.y-.5)));
    vec2 dots=surface*123.;
    // A foreshortened wave can put several point rows inside a pixel.
    // Replace those rows with their mean coverage instead of a moire.
    float fine=1.-smoothstep(.26,.86,max(fwidth(dots.x),fwidth(dots.y)));
    vec2 point=fract(dots+.5)-.5;
    float grain=mix(.16,exp(-18.*dot(point,point)),fine);
    vec2 wire=abs(point);
    float grid=mix(.11,exp(-34.*min(wire.x,wire.y)),fine);
    float base=clamp(wave.y,0.,1.3);
    float amp=abs(wave.x);
    float high=smoothstep(-.05,.78,wave.x);
    float peak=smoothstep(.53,1.02,wave.x);
    float low=smoothstep(.02,.8,-wave.x);
    vec2 slope=vec2(dFdx(wave.x),dFdy(wave.x));
    float shine=smoothstep(.05,.4,dot(slope,vec2(.76,.64)));
    vec3 deep=mix(vec3(.21,.14,.67),vec3(.47,.23,1.),dark);
    vec3 mid=mix(vec3(.02,.31,.67),vec3(.04,.44,1.),dark);
    vec3 tint=mix(vec3(0.,.61,.62),vec3(.03,1.,.90),dark);
    vec3 color=mix(mix(mid,deep,low),tint,high);
    float echo=smoothstep(.13,.78,wave.z)*smoothstep(.01,.7,wave.x);
    color=mix(color,mix(vec3(.95,.29,.03),vec3(1.,.65,.16),dark),echo);
    color=mix(color,mix(vec3(.01,.56,.81),vec3(.84,1.,1.),dark),
              clamp(.15*shine+.51*peak+.6*grain*amp,0.,.93));
    float alpha=.032+.05*base+.27*amp+.22*peak+.05*shine;
    alpha+=grain*(.39+.53*base)+grid*(.075+.25*amp);
    alpha*=fade*(.32+.68*smoothstep(0.,.73,base));
    alpha=min(.97,alpha)*u.qt_Opacity;
    fragColor=vec4(color*alpha,alpha);
}
