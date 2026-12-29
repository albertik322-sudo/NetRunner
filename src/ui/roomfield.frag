#version 440
layout(location=0) in vec3 cell;
layout(location=1) in vec3 point;
layout(location=2) in float onWall;
layout(location=0) out vec4 fragColor;
layout(std140,binding=0) uniform Frame {
    mat4 mvp;
    vec4 props; // seconds, dark, device size, pixels per plan unit
    vec4 area;  // drawing bounds
    vec4 view;  // viewer direction and visibility of reflected waves
    vec4 propagation; // pulse distance, slowed phase velocity, crowding
    vec4 tx;       // xyz relative to current storey, period in plan units
    vec4 grid;     // nx, ny, nz, number of compositing slices
    vec4 tint;     // sRGB, normalised opacity per transmitter
    vec4 sampleAt; // normalised probe height, section mode, cycles, use echoes
} f;
layout(binding=1) uniform sampler2D waves;
layout(binding=2) uniform sampler2D levels;
layout(binding=3) uniform sampler2D pulses;

// Each sample contains the excess lengths of distinct physical paths.
// Interpolating a missing path as a zero delay would create a false front.
// Decode times independently, then blend only their current intensities.
float envelope(float age,float width){
    return smoothstep(0.,.13*width,age)*(1.-smoothstep(.10*width,1.66*width,age));
}
vec3 pathAt(vec2 uv,float age,float width){
    vec4 code=floor(texture(pulses,uv)*255.+.5);
    vec3 valid=step(vec3(.5),code.rgb);
    vec3 longer=(exp2((code.rgb-1.)*(10./254.))-1.)*.25;
    vec3 t=vec3(age)-longer;
    vec2 power=texture(levels,uv).ba*170.-140.;
    vec3 db=vec3(power.x,code.a/1.5-140.,power.y);
    vec3 gain=smoothstep(vec3(-112.),vec3(-51.),db);
    return vec3(envelope(t.x,width),envelope(t.y,width),envelope(t.z,width))*valid*gain;
}
vec3 echoesAt(vec2 point,float slice,float age,float width){
    vec2 delta=1./vec2(f.grid.x,f.grid.y*f.grid.z);
    vec2 uv=(floor(point)+vec2(.5,.5+slice*f.grid.y))*delta;
    vec2 mixBy=fract(point);
    return mix(mix(pathAt(uv,age,width),pathAt(uv+vec2(delta.x,0.),age,width),mixBy.x),
               mix(pathAt(uv+vec2(0.,delta.y),age,width),pathAt(uv+delta,age,width),mixBy.x),mixBy.y);
}
const float tau=6.28318530718;
// Width of a filtered crest in cycles per pixel. Include the local change
// of the complex phase, not just the distance from the transmitting AP.
float footprint(vec2 v,vec2 radial){
    vec2 axis=vec2(-v.y,v.x)/max(.0025,dot(v,v));
    vec2 shift=vec2(dot(axis,dFdx(v)),dot(axis,dFdy(v)))/tau;
    return length(radial+shift);
}
vec2 crest(float projected,float pixel,float base){
    float width=clamp(base+pixel*.82,.013,.125);
    float height=max(0.,1.-projected);
    float aa=1.-smoothstep(.17,.5,pixel);
    return vec2(exp2(-height/(14.*width*width)),exp2(-height/.18))*aa;
}
void main(){
    // Endpoints are texel centres, including the first and last floor slices.
    vec3 coord=clamp(cell,0.,1.)*(f.grid.xyz-1.);
    float k=min(floor(coord.z),f.grid.z-2.);
    float weight=coord.z-k;
    vec2 lower=(coord.xy+.5+vec2(0.,k*f.grid.y))/vec2(f.grid.x,f.grid.y*f.grid.z);
    vec2 upper=lower+vec2(0.,1./f.grid.z);
    vec4 data=mix(texture(levels,lower),texture(levels,upper),weight)*170.-140.;
    vec2 distEdge=min(cell.xy,1.-cell.xy)*f.area.zw;
    float taper=smoothstep(0.,min(18.,min(f.area.z,f.area.w)*.14),min(distEdge.x,distEdge.y));
    if(f.propagation.x>=0.){
        float age=f.propagation.x-distance(point,f.tx.xyz)*.1;
        if(age<0.)discard;
        float width=clamp(.65+.015*length(f.area.zw)*.1,.74,2.);
        vec3 arrivals=mix(echoesAt(coord.xy,k,age,width),echoesAt(coord.xy,k+1.,age,width),weight);
        float direct=envelope(age,width)*smoothstep(-102.,-42.,data.g);
        float mirror=max(arrivals.x,arrivals.y)*f.sampleAt.w;
        float edge=arrivals.z;
        float total=direct+mirror+edge;
        float rim=1.-smoothstep(.01,.65,abs(cell.z-f.sampleAt.x)*f.grid.w);
        vec3 ink=(f.tint.rgb*direct+vec3(1.,.57,.12)*mirror+vec3(.20,.86,.54)*edge)/max(.0001,total);
        float alpha=(f.sampleAt.y>.5?1.:onWall>.5?.79:1.55/f.grid.w+.60*rim)*total*taper;
        float head=exp2(-4.2*age*age/(width*width))*direct;
        ink=mix(ink,vec3(.86,1.,1.),clamp(head*f.props.y*.76,0.,.75));
        fragColor=vec4(ink,clamp(f.tint.w*alpha,0.,.96));
        return;
    }
    vec4 voltage=(mix(texture(waves,lower),texture(waves,upper),weight)*255.-128.)/127.;
    vec2 v=mix(voltage.ba,voltage.rg,f.sampleAt.w);
    float radius=distance(point,f.tx.xyz);
    float turn=radius/f.tx.w-f.sampleAt.z;
    vec2 phase=vec2(cos(tau*turn),-sin(tau*turn));
    vec2 base=voltage.ba;
    vec2 echo=(voltage.rg-voltage.ba)*f.sampleAt.w;
    vec2 radial=vec2(dFdx(turn),dFdy(turn));
    float blur=1.-smoothstep(.16,.53,length(radial));
    // A soft surface in the full volume, with fine crests on the selected
    // horizontal section. Each path uses its own phase and signal envelope.
    float p=dot(base,phase)/max(length(base),.02);
    float q=dot(echo,phase)/max(length(echo),.02);
    float a=dot(v,phase)/max(length(v),.02);
    float probe=1.-smoothstep(.02,.58,abs(cell.z-f.sampleAt.x)*f.grid.w);
    bool section=f.sampleAt.y>.5;
    float focus=section?1.:probe;
    float power=smoothstep(-113.,-85.,data.r)*(.23+.77*smoothstep(-89.,-37.,data.r));
    float material=smoothstep(-117.,-84.,data.b);
    float arrival=smoothstep(.04,.65,length(base));
    float reflected=smoothstep(.05,.81,length(echo))*material;
    float edge=smoothstep(-126.,-87.,data.a)*smoothstep(data.g-9.,data.g+5.,data.a);
    vec2 front=crest(p,footprint(base,radial),.018)*arrival;
    vec2 bounce=crest(q,footprint(echo,radial),.019)*reflected;
    float energy=exp2((a-1.)/.091)*smoothstep(.05,.66,length(v));
    // The survey plane stays sharp. Scale the translucent shell by its
    // thickness so changing the number of slices preserves the envelope.
    float fog=section?.15:onWall>.5?.11:1.0/f.grid.w;
    float shine=section?.90:onWall>.5?.69:.092+.65*focus;
    float primary=(front.x*shine+(.48*front.y+.68*energy)*fog)*blur;
    float secondary=(bounce.x*shine*.96+.46*bounce.y*fog)*blur;
    // Sample the same phase on the wall as at the horizontal slice.
    // The tracer, not material colour, decides whether the return exists.
    float wallLight=onWall*max(front.x,bounce.x)*smoothstep(-105.,-52.,data.r);
    taper*=smoothstep(0.,min(7.,f.tx.w*.26),radius);
    vec3 surface=mix(f.tint.rgb,vec3(.40,.81,.39),edge*.86);
    vec3 amber=mix(vec3(.94,.39,.09),vec3(1.,.72,.24),f.props.y);
    float soft=section?.094:.018/f.grid.w;
    vec3 color=mix(surface,amber,secondary/max(.0001,primary+secondary+soft));
    float spark=clamp(max(front.x,bounce.x)*.42+wallLight*.43,0.,.86);
    color=mix(color,vec3(.91,.995,1.),f.props.y*spark);
    color*=1.-(1.-f.props.y)*.17*max(front.x,bounce.x);
    float alpha=power*(primary+secondary+soft)*f.tint.w*taper;
    alpha+=wallLight*.19*f.tint.w*taper;
    if(section){
        float delta=abs(fract((data.r+80.)*.1+.5)-.5);
        float line=1.-smoothstep(0.,max(.011,fwidth(data.r)*.1),delta);
        alpha+=line*power*.10*f.tint.w*taper;
    }
    // Dozens of equally bright translucent layers would hide the room.
    // Favour the local, stronger signals only in the combined overview.
    alpha*=mix(1.,.035+.965*smoothstep(-59.,-32.,data.r),f.propagation.z);
    fragColor=vec4(color,clamp(alpha,0.,.92));
}
