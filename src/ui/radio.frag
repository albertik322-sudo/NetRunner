#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float clockPhase;
    float leftEdge;
    float topEdge;
    float spanX;
    float spanY;
    float zoom;
    float spacing;
    float mhz;
    float dbm;
    float clientDbm;
    float adjustment;
    float oneMetre;
    float slope;
    float cutoff;
    float background;
    float measured;
    float heat;
    float air;
    float dark;
    float waves;
    float reflections;
    float inset;
    float density;
    float heightDifference;
    float pulseMetres;
} u;
layout(binding = 1) uniform sampler2D lossMap;

const float tau=6.28318530718;
const float invTau=.15915494309;
const float log10e=.4342944819;
vec2 decode(vec2 packedValue){return (packedValue*255.-vec2(128.))/127.;}
float argument(vec2 value){return atan(value.y,value.x)*invTau;}
float rise(float energy){
    if(energy<.001)return 0.;
    float db=energy*127.5-130.+u.adjustment-u.background;
    return 10.*log10e*log(1.+exp(.2302585093*db));
}
// One cycle is the actual wavelength magnified forty times. Angles include
// the phase acquired in a slab. Only the animation clock is slowed.
float front(float cycles,float pixel){
    float d=fract(cycles+.5)-.5;
    float width=clamp(.011+.86*pixel,.013,.14);
    // Keep the core centred on the computed phase. The shoulder widens
    // with the pixel footprint so the same front stays legible at plan scale.
    float x=d/width;
    float line=exp(-.54*x*x);
    float shoulder=exp(-.082*x*x);
    float tail=exp(-abs(d)*12.)*(1.-smoothstep(-.02,.06,d));
    return (.52*line+.19*shoulder+.27*tail)*(1.-smoothstep(.11,.24,pixel));
}
// Signed field and soft crest of the same delayed path. The unit
// vector encodes phase, its length encodes gain in dB.
vec2 waveSample(vec2 encoded,vec2 phase,float time,float px){
    vec2 ray=decode(encoded);
    float len=length(ray);
    // Phase derivative without taking a finite difference across atan's
    // branch cut. A discontinuous ray mask cannot create a bright streak.
    vec2 tangent=vec2(-ray.y,ray.x)/max(.0025,dot(ray,ray));
    float footprint=length(vec2(dot(tangent,dFdx(ray)),dot(tangent,dFdy(ray))))*invTau;
    if(len<.01)return vec2(0.);
    float level=smoothstep(-106.,-37.,len*120.-155.+u.dbm);
    float height=dot(ray/len,phase)*(1.-smoothstep(.10,.24,px));
    return level*vec2(height,front(argument(ray)-time,max(px*1.06,footprint)));
}
// A single impulse, in geometric time. Its visible trail is widened in
// screen pixels. The leading edge follows the travelled distance.
float impulse(float lag,float pixel){
    float d=max(0.,lag)/pixel;
    float crest=exp(-.10*d*d);
    float wake=exp(-.042*d);
    return smoothstep(-.6,.6,lag/pixel)*(.68*crest+.32*wake);
}
float arrival(vec3 code,float lag,float pixel){
    if(code.b<.01)return 0.;
    float root=(code.r*256.+code.g)/code.b;
    float level=code.b*120.-155.+u.dbm;
    return smoothstep(-106.,-37.,level)*impulse(lag-root*root,pixel);
}
void main() {
    const float h=1./8.; // RadioImage::layers
    vec2 uv=qt_TexCoord0*vec2(1.,h);
    uv.y=clamp(uv.y,u.inset,h-u.inset);
    vec3 sheet=texture(lossMap,uv).rgb;
    vec3 echoes=texture(lossMap,uv+vec2(0.,h)).rgb;
    vec3 airData=texture(lossMap,uv+vec2(0.,2.*h)).rgb;
    vec3 back=texture(lossMap,uv+vec2(0.,3.*h)).rgb;

    vec2 pos=vec2(u.leftEdge,u.topEdge)+qt_TexCoord0*vec2(u.spanX,u.spanY);
    float range=length(vec3(pos,u.heightDifference));
    float freeDb=u.oneMetre-u.slope*log10e*log(max(1.,range*.1));
    vec3 teal=mix(vec3(.006,.437,.394),vec3(.135,.84,.754),u.dark);
    vec3 blue=mix(vec3(.038,.306,.685),vec3(.28,.65,1.),u.dark);
    vec3 iris=mix(vec3(.263,.235,.63),vec3(.65,.61,1.),u.dark);
    vec3 tint=u.mhz<3000.?teal:(u.mhz<5925.?blue:iris);
    vec3 echoInk=mix(vec3(.89,.305,.028),vec3(1.,.67,.235),u.dark);
    if(u.pulseMetres>=0.){
        float lag=u.pulseMetres-range*.1;
        float pixel=.1/max(.012,u.zoom);
        vec3 gates=texture(lossMap,uv+vec2(0.,7.*h)).rgb;
        vec3 edgeA=texture(lossMap,uv+vec2(0.,4.*h)).rgb;
        vec3 edgeB=texture(lossMap,uv+vec2(0.,5.*h)).rgb;
        float a=gates.r*smoothstep(-106.,-37.,freeDb-sheet.r*127.5)*impulse(lag,pixel);
        float b=u.reflections*(gates.g*arrival(echoes,lag,pixel)+gates.b*arrival(airData,lag,pixel));
        float c=back.r*arrival(edgeA,lag,pixel)+back.g*arrival(edgeB,lag,pixel);
        vec3 edgeInk=mix(vec3(.025,.43,.27),vec3(.43,1.,.67),u.dark);
        float sum=a+b+c;
        vec3 rgb=(tint*a+echoInk*b+edgeInk*c)/max(sum,.001);
        float alpha=min(.88,sum)*u.qt_Opacity;
        fragColor=vec4(rgb*alpha,alpha);
        return;
    }
    float signal=freeDb-(sheet.r*255.-64.)*.5;
    vec2 through=decode(vec2(sheet.g,back.g));
    float direct=freeDb-clamp(127.*(1.-length(through)),0.,127.);
    float shift=length(through)>.01?argument(through):0.;
    float added=rise(sheet.b);
    // Interpolate envelopes independently of carrier phase. Leave the
    // diagnostic heat map on the original gain and interference tiles.
    vec3 gates=vec3(1.);
    float spread=0.;
    if(u.heat<.5){
        vec3 soft=texture(lossMap,uv+vec2(0.,6.*h)).rgb;
        gates=texture(lossMap,uv+vec2(0.,7.*h)).rgb;
        spread=soft.g*(255./8.);
        float blend=smoothstep(.35,3.8,spread);
        signal=mix(signal,freeDb-(soft.r*255.-64.)*.5,blend);
        added=mix(added,rise(soft.b),blend);
    }
    float ratio=signal-u.background-added;
    float margin=signal-u.cutoff;
    float down=mix(min(margin,ratio-7.),margin-added,u.measured);
    float up=margin+u.clientDbm-u.dbm-rise(back.r);
    float quality=mix(down,min(down,up),u.measured);
    float strength=smoothstep(-103.,-30.,signal);
    float softness=min(19.,1.05*spread);
    float useful=smoothstep(-6.-softness,5.+softness,quality);
    float px=1./max(1.,u.zoom*u.spacing);
    float time=u.clockPhase*u.mhz;
    float primary=range/u.spacing-time-shift;
    float ring=front(primary,px)*u.waves;
    // Along a shadow boundary the optical thickness can change by several
    // carrier periods inside a single pixel. Suppress that undefined phase.
    float falloff=1.-.91*smoothstep(2.,11.,spread);
    float travel=smoothstep(-104.,-28.,direct)*gates.r*falloff;
    float filt=(1.-smoothstep(.10,.24,px))*u.waves;
    float height=travel*cos(tau*primary)*filt;
    vec2 phaseKey=vec2(cos(tau*time),sin(tau*time));
    float bounce=0.;
    if(u.reflections*u.waves>.5 && u.heat<.5){
        vec2 echoesAtTime=gates.g*waveSample(echoes.rg,phaseKey,time,px)+
                          gates.b*waveSample(vec2(echoes.b,airData.r),phaseKey,time,px);
        height+=.56*falloff*echoesAtTime.x;
        bounce=echoesAtTime.y*mix(.32,1.,falloff);
    }

    float bend=0.;
    if(u.waves>.5 && u.heat<.5){
        vec3 aTile=texture(lossMap,uv+vec2(0.,4.*h)).rgb;
        vec3 bTile=texture(lossMap,uv+vec2(0.,5.*h)).rgb;
        vec2 edgeAtTime=aTile.b*waveSample(aTile.rg,phaseKey,time,px)+
                        bTile.b*waveSample(bTile.rg,phaseKey,time,px);
        height+=.32*falloff*edgeAtTime.x;
        // The geometric shadow boundary switches the phase of an edge
        // contribution. Ease that change where the local loss varies sharply.
        bend=edgeAtTime.y*(1.-.77*smoothstep(-104.,-28.,direct))*(falloff);
    }
    // Amber is a delayed copy of our own transmission. Crimson is from a
    // different network. Their power is never summed as coherent amplitude.
    vec3 otherInk=mix(vec3(.77,.038,.227),vec3(1.,.34,.425),u.dark);
    float paint=(.017+.102*strength)*useful+ring*(.22+.58*travel)*travel;
    paint*=mix(1.,.8,u.air);
    float echoAlpha=min(.54,bounce*.43)*(1.-.38*u.air);
    vec3 color=mix(tint,echoInk,clamp(echoAlpha/max(.001,paint+echoAlpha)*1.23,0.,1.));
    float alpha=paint+echoAlpha;
    vec3 edgeInk=mix(vec3(.022,.42,.25),vec3(.32,.98,.59),u.dark);
    float edgeAlpha=min(.53,bend*.77);
    color=mix(color,edgeInk,edgeAlpha/max(.001,alpha+edgeAlpha));
    alpha+=edgeAlpha;

    // Use the display-scale field to illuminate the wave fronts. These
    // contrast weights never feed back into the radio model or meter.
    vec2 grad=vec2(dFdx(height),dFdy(height))/max(.001,tau*px);
    if(u.heat<.5 && u.waves>.5){
        // A discontinuity in a path mask is not a steep physical wave.
        grad*=1.-smoothstep(1.19,1.92,length(grad));
        float riseKey=dot(grad,vec2(-.49,-.87));
        float slope=clamp(length(grad),0.,1.15);
        float key=clamp(riseKey,-1.,1.);
        float peaks=smoothstep(.04,1.14,height);
        float troughs=smoothstep(.15,1.15,-height);
        float line=ring*travel;
        float contact=clamp(line+.7*bounce+.7*bend,0.,1.);
        vec3 blueSky=mix(vec3(.012,.33,.79),vec3(.06,.68,1.),u.dark);
        vec3 cyan=mix(vec3(.0,.56,.63),vec3(.08,.98,.90),u.dark);
        vec3 purple=mix(vec3(.36,.14,.82),vec3(.60,.24,1.),u.dark);
        vec3 sky=mix(vec3(.08,.45,.69),vec3(.16,.76,1.),u.dark);
        vec3 lowColor=u.mhz<3000.?blueSky:purple;
        vec3 peakColor=u.mhz<3000.?cyan:(u.mhz<5925.?sky:blueSky);
        vec3 relief=mix(lowColor,peakColor,.55+.4*key);
        vec3 glint=mix(vec3(.0,.59,.78),vec3(.59,1.,1.),u.dark);
        float spec=smoothstep(.59,1.03,key)*smoothstep(-.31,.68,height);
        vec2 mesh=pos*u.zoom/5.5;
        mesh.y-=height*.64;
        vec2 dist=(fract(mesh+.5)-.5)*5.5;
        float grain=exp(-dot(dist,dist)*1.00);
        float samples=grain*(.04*abs(height)+.18*peaks+.32*contact);
        float crest=.31*peaks+.072*troughs+.066*slope+.23*max(0.,key);
        float ink=(crest+samples+.29*spec)*mix(.53,1.12,u.dark)*mix(1.,.79,u.air);
        float reflected=clamp(.65*bounce+.73*bend,0.,1.);
        relief=mix(relief,echoInk,clamp(.6*bounce,0.,1.));
        relief=mix(relief,edgeInk,clamp(bend,0.,1.));
        color=mix(color,relief,ink/max(.001,ink+alpha));
        color=mix(color,glint,clamp(.61*line+.76*samples+.47*spec,0.,.88));
        color=mix(color,echoInk,clamp(.87*bounce,0.,1.));
        alpha=alpha*.96+ink+.19*reflected;
    }
    if(u.heat>.5){
        vec3 amber=vec3(.89,.44,.037);
        color=mix(amber,vec3(.89,.68,.07),smoothstep(0.,8.,quality));
        color=mix(color,teal,smoothstep(8.,20.,quality));
        color=mix(color,blue,smoothstep(20.,32.,quality));
        float edge=1.-smoothstep(.0,1.45,abs(quality));
        alpha=(.27+.12*strength+.15*edge)*smoothstep(-2.,1.,quality);
    }else if(u.air>.5){
        float material=smoothstep(.15,7.,added);
        float affected=material*(1.-smoothstep(-10.,26.,ratio))*smoothstep(0.,54.,added);
        vec2 foreign=decode(airData.gb);
        float f=length(foreign);
        float outside=0.;
        if(f>.015){
            float offset=floor(back.b*255.+.5)-128.;
            float phase=argument(foreign)-u.clockPhase*(u.mhz+5.*offset);
            outside=front(phase,px*1.05)*smoothstep(.05,.95,f)*u.waves;
        }
        // The intersecting fronts get stronger only where an independent
        // signal raises I+N. A solitary, louder transmitter stays clean.
        float interference=material*(.009+.14*affected+outside*(.14+.41*affected)
                            +.20*affected*outside*ring);
        color=mix(color,otherInk,clamp(interference/max(.001,alpha+interference)*1.22,0.,1.));
        alpha+=interference;
    }
    alpha=clamp(alpha*u.density,0.,.84)*u.qt_Opacity;
    fragColor=vec4(color*alpha,alpha);
}
