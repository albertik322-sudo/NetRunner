#version 440
layout(location=0) in vec3 world;
layout(location=1) in vec3 n;
layout(location=2) in vec4 paint;
layout(location=3) in vec4 info;
layout(location=0) out vec4 fragColor;
layout(std140,binding=0) uniform Frame {
    mat4 mvp;
    vec4 props; // seconds, dark, device size, pixels per plan unit
    vec4 area;  // drawing bounds
    vec4 view;  // viewer direction and visibility of reflected waves
    vec4 propagation; // pulse distance in metres, slowed phase velocity
} f;
float grid(vec2 p){
    vec2 d=max(fwidth(p),vec2(.0001));
    vec2 proximity=abs(fract(p+.5)-.5)/d;
    return (1.-smoothstep(.05,.87,min(proximity.x,proximity.y)))*
        (1.-smoothstep(.24,.54,max(d.x,d.y)));
}
void main(){
    float dark=f.props.y;
    float kind=info.z;
    float alpha=paint.a;
    vec3 rgb=paint.rgb;
    vec2 uv=info.xy;
    vec3 light=normalize(vec3(-.44,-.35,.86));
    if(kind<.5){
        float direct=max(0.,dot(n,light));
        float rim=pow(max(0.,1.-abs(dot(n,f.view.xyz))),3.);
        rgb=rgb*(.71+.34*direct+.08*n.z)+vec3(.05,.085,.10)*rim;
        rgb+=.04*max(0.,n.x);
    }else if(kind<1.5){
        vec2 st=(world.xy-f.area.xy)/f.area.zw;
        vec2 side=min(st,1.-st)*f.area.zw*f.props.w;
        float border=min(side.x,side.y);
        float shade=dot(st-.5,st-.5);
        rgb=mix(vec3(.868,.911,.936),vec3(.082,.150,.224),dark);
        rgb+=.026-.108*shade;
        float fine=grid(world.xy/10.);
        float major=grid(world.xy/50.);
        rgb+=mix(-1.,1.,dark)*(.053*fine+.045*major)*vec3(.83,.94,1.);
        rgb=mix(rgb,mix(vec3(.55,.65,.71),vec3(.28,.42,.54),dark),1.-smoothstep(0.,1.5,border));
    }else if(kind<2.5){
        if(info.w>.5)alpha=.18*pow(1.-clamp(uv.y/4.7,0.,1.),2.);
        else{
            vec2 q=uv-vec2(.04,.08);
            alpha=.55*(1.-smoothstep(.20,1.,length(q*vec2(1.,1.2))));
        }
    }else if(kind<3.5){
        float r=length(uv);
        float edge=1.-smoothstep(.014,.054,abs(r-.78));
        alpha=.65*edge+.23*(1.-smoothstep(.55,1.,r));
    }else if(kind<9.5){
        if(abs(kind-5.)<.1){
            float shine=.5+.5*cos((uv.x-.52*uv.y)*.71);
            rgb+=vec3(.23,.18,.16)*pow(shine,8.);
            alpha+=.05*shine;
        }
        if(abs(kind-7.)<.1){
            vec2 brick=uv/vec2(5.,2.4);
            brick.x+=step(.5,fract(brick.y*.5))*.5;
            rgb+=.095*grid(brick);
        }
        if(abs(kind-6.)<.1)rgb+=.05*sin(uv.x*2.83+.28*sin(uv.y*.7));
        if(abs(kind-9.)<.1)rgb+=.14*grid(uv/vec2(9.,15.));
        rgb*=.86+.12*abs(dot(n,light))+.09*uv.y/30.;
        rgb+=.09*smoothstep(27.,30.,uv.y);
        alpha*=.77+.22*uv.y/30.;
    }else if(kind<10.5){
        rgb*=.84+.19*max(0.,dot(n,light));
    }else if(kind<11.5){
        // A common presentation speed preserves relative path delays.
        float travel=fract((uv.x-f.props.x*f.propagation.y)/13.);
        float head=exp(-pow(min(travel,1.-travel)*34.,2.));
        float tail=smoothstep(.72,1.,travel);
        if(f.propagation.x>=0.){
            float age=f.propagation.x-uv.x;
            head=step(0.,age)*(1.-smoothstep(0.,.54,age));
            tail=step(0.,age)*(1.-smoothstep(0.,2.7,age));
            alpha=.16+.72*max(head,tail);
        }else alpha=.51+.47*max(head,tail);
        alpha=mix(alpha,.64+.35*max(head,tail),info.w);
        rgb=mix(rgb,vec3(1.),min(.95,.82*head+.24*tail));
    }else if(kind<12.5){
        // The glint is timed by distance along the entire broken ray.
        float rel=f.propagation.x-uv.x;
        float impact=step(-.0001,rel)*(1.-smoothstep(.0,.93,max(0.,rel)));
        rgb=rgb*(.84+.33*max(0.,dot(n,light)));
        rgb=mix(rgb,vec3(1.),.92*impact);
        if(f.propagation.x>=0.)alpha=.58+.42*impact;
    }else{
        float side=abs(dot(normalize(n),f.view.xyz));
        float rim=1.-smoothstep(.04,.47,side);
        float ring=1.-smoothstep(.0,max(.012,1.35*fwidth(uv.x)),abs(uv.x));
        float section=abs(fract(uv.y*8.+.5)-.5);
        float seam=(1.-smoothstep(.0,max(.021,fwidth(uv.y)*8.),section))
                   *(1.-smoothstep(.75,1.,abs(uv.x)));
        alpha=clamp(.06+.31*rim+.26*ring+.15*seam,0.,.78);
        rgb=mix(rgb,vec3(.78,1.,.89),dark*(.5*rim+.24*ring));
    }
    fragColor=vec4(clamp(rgb,0.,1.),alpha);
}
