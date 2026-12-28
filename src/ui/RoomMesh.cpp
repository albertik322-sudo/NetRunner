#include "RoomMesh.h"
#include "RoomDevices.h"
#include <map>

namespace room {
namespace {
using V=QVector3D;
using UV=QVector2D;
constexpr float base=-15.f;
constexpr float roof=15.f;
enum Material { Hardware=0, Floor=1, Shadow=2, Beacon=3, Plaster=4, Edge=10, Pulse=11, Contact=12 };

Vertex vertex(V p,V n,const QColor& c,UV st,int kind,float extra,V local={}){
    return {p.x(),p.y(),p.z(),n.x(),n.y(),n.z(),c.redF(),c.greenF(),c.blueF(),c.alphaF(),
            st.x(),st.y(),float(kind),extra,local.x(),local.y(),local.z()};
}
void quad(Mesh& dst,V a,V b,V c,V d,V n,const QColor& ink,int kind,float sx=1,float sy=1,float extra=0){
    auto v0=vertex(a,n,ink,{0,0},kind,extra);
    auto v1=vertex(b,n,ink,{sx,0},kind,extra);
    auto v2=vertex(c,n,ink,{sx,sy},kind,extra);
    auto v3=vertex(d,n,ink,{0,sy},kind,extra);
    dst.insert(dst.end(),{v0,v1,v2,v0,v2,v3});
}
void horizontal(Mesh& dst,V a,V b,V shift,const QColor& ink,int kind,float extra=0){
    quad(dst,a,b,b+shift,a+shift,{0,0,1},ink,kind,(b-a).length(),shift.length(),extra);
}
void floorBase(Architecture& m,const Frame& f){
    const auto rect=f.scene->bounds;
    V corner(rect.left(),rect.top(),base),other(rect.right(),rect.top(),base),side(0,rect.height(),0);
    horizontal(m.solid,corner,other,side,Qt::white,Floor);
    const V down(0,0,-1.7);
    auto edge=[&](V a,V b){
        quad(m.solid,a,b,b+down,a+down,V::crossProduct(b-a,down).normalized(),
             f.dark?QColor("#253f58"):QColor("#a3b8c5"),Edge);
    };
    edge(corner,other);edge(other,other+side);edge(other+side,corner+side);edge(corner+side,corner);
}
void addWall(Architecture& m,const Frame& f,const net::rf::Wall& wall){
    if(wall.storey!=f.scene->storey)return;
    const int id=int(wall.material);
    const bool glass=id==1;
    const V a(wall.start.x,wall.start.y,base),b(wall.end.x,wall.end.y,base);
    const V up(0,0,roof-base);
    const V dir=(b-a).normalized(),normal(-dir.y(),dir.x(),0);
    // RF treats the partition as a material interface. A minimum screen-space
    // stroke keeps thin glass visible, without shifting the interface or ends.
    static constexpr float thickness[]={.75f,.36f,.81f,1.15f,1.44f,.56f};
    const float half=std::max(wall.specimen==2?1.015f:.5f*thickness[id],
                              float(std::clamp(.08*f.size(),.24,2.4)));
    const V across=normal*half;
    const float length=(b-a).length();
    const auto shadowColor=QColor(f.dark?"#03091a":"#284c69");
    for(int sign:{-1,1}){
        const V out=normal*sign;
        horizontal(m.shadows,a+out*.4f,b+out*.4f,out*4.7f,shadowColor,Shadow,1);
    }
    static const QRgb shades[]={0x90a7bb,0x55ccdc,0xc9946c,0xc37759,0x8497a7,0x55798f};
    QColor side=QColor::fromRgb(shades[id]);
    if(f.dark)side=side.darker(121);
    const QColor top=side.lighter(f.dark?164:134);
    side.setAlphaF(glass?.20f:f.solid?1.f:.46f);
    auto& shell=f.solid&&!glass?m.solid:m.partitions;
    // Transparent partitions have a single two-sided central face. Drawing both
    // surfaces would double the opacity of every glass pane.
    if(f.solid&&!glass){
        for(int sign:{-1,1}){
            const auto v=across*sign;
            quad(shell,a+v,b+v,b+v+up,a+v+up,normal*sign,side,Plaster+id,length,up.z());
        }
    }else{
        quad(shell,a,b,b+up,a+up,normal,side,Plaster+id,length,up.z());
    }
    for(int sign:{-1,1}){
        V p=sign==1?b:a;
        quad(shell,p-across,p+across,p+across+up,p-across+up,dir*sign,top,Edge);
    }
    horizontal(shell,a-across+up,b-across+up,2*across,top,Edge);
    // Visible lintel and skirting. The centre of the wall remains at the
    // drawn location in both transparent and opaque views.
    const V lip(0,0,glass?.53f:.85f);
    if(!f.solid||glass){
        quad(shell,a+up-lip,b+up-lip,b+up,a+up,normal,top,Edge);
        quad(shell,a,b,b+lip,a+lip,normal,top.darker(134),Edge);
    }
}
void decal(Mesh& m,V at,float scale,QColor color,int material){
    const auto v=[&](float x,float y){
        return vertex(at,{0,0,1},color,{x,y},material,0,{x*scale,y*scale,0});
    };
    auto a=v(-1,-1),b=v(1,-1),c=v(1,1),d=v(-1,1);
    m.insert(m.end(),{a,b,c,a,c,d});
}
void segment(Mesh& out,V a,V b,float radius,QColor color,float start,float end,float extra){
    const auto direction=(b-a).normalized();
    if(direction.isNull())return;
    const V axis=std::abs(direction.z())>.95?V{0,1,0}:V{0,0,1};
    const auto right=V::crossProduct(direction,axis).normalized();
    const auto vertical=V::crossProduct(right,direction);
    const auto at=[&](int i){
        const float angle=i*net::rf::pi/4.;
        return (right*std::cos(angle)+vertical*std::sin(angle))*radius;
    };
    for(int i=0;i<8;++i){
        const auto v=at(i),w=at(i+1);
        auto p=vertex(a+v,right,color,{start,0},Pulse,extra);
        auto q=vertex(b+v,right,color,{end,0},Pulse,extra);
        auto r=vertex(b+w,right,color,{end,0},Pulse,extra);
        auto s=vertex(a+w,right,color,{start,0},Pulse,extra);
        out.insert(out.end(),{p,q,r,p,r,s});
    }
}
void contact(Mesh& m,V p,float r,const QColor& ink){
    const V top(0,0,r),left(r,0,0),down(0,r,0);
    const V around[]={left,down,-left,-down,left};
    for(int i=0;i<4;i++)for(int sign:{-1,1}){
        const auto n=(top*sign+around[i]+around[i+1]).normalized();
        for(auto offset:{top*sign,around[i],around[i+1]})
            m.push_back(vertex(p+offset,n,ink,{},Contact,0));
    }
}
} // namespace

Architecture buildRoom(const Frame& f){
    Architecture m;
    floorBase(m,f);
    for(const auto& wall:f.scene->walls)addWall(m,f,wall);
    std::map<std::pair<QString,bool>,std::vector<DeviceVertex>> cache;
    for(const auto& d:f.scene->nodes){
        V at(d.at.x(),d.at.y(),base+.12f);
        const auto ap=f.scene->find(d.id);
        const bool detail=f.scene->nodes.size()<=180||
            (ap&&(f.scene->sites.size()<=180||ap->id==f.selected));
        if(ap){
            const auto idx=size_t(ap-f.scene->sites.data());
            decal(m.shadows,at,.86f,f.ink(idx),Beacon);
        }
        decal(m.shadows,at,.79f,f.dark?QColor("#030814"):QColor("#193651"),Shadow);
        if(!detail){
            // A whole campus can have thousands of workstations. Do not copy
            // each full high-detail casing if it would occupy only a few pixels.
            for(auto v:{V{-1,-1,0},V{1,-1,0},V{0,0,1},V{1,-1,0},V{1,1,0},V{0,0,1},
                        V{1,1,0},V{-1,1,0},V{0,0,1},V{-1,1,0},V{-1,-1,0},V{0,0,1}})
                m.solid.push_back(vertex(at,{0,0,1},d.power?QColor("#527996"):QColor("#818891"),{},Hardware,0,v*.36f));
            continue;
        }
        auto& mesh=cache[{d.type,d.power}];
        if(mesh.empty())mesh=deviceMesh(d.type,d.power);
        for(auto& v:mesh)
            m.solid.push_back({at.x(),at.y(),at.z(),v.nx,v.ny,v.nz,v.r,v.g,v.b,1,
                               0,0,Hardware,0,v.x,v.y,v.z});
    }
    return m;
}
Mesh buildRays(const Frame& f){
    Mesh out;
    const auto* ap=f.scene->find(f.path.id);
    if(!ap||!f.paths)return out;
    const double level=net::rf::elevation(f.scene->storey);
    auto v=[&](net::rf::Point p){return V(p.x,p.y,p.z-level);};
    const V start=v(ap->at),end(f.probe.x(),f.probe.y(),f.z());
    const float width=std::clamp(.94/f.camera.scale,.065,3.);
    auto ray=[&](std::initializer_list<V> points,QColor color,float radius){
        float dist=0;
        V a=start;
        for(auto b:points){
            const float length=(a-b).length()*.1f;
            segment(out,a,b,radius*width,color,dist,dist+length,0);
            if(b!=end)contact(out,b,3.8f*width,color.lighter(123));
            dist+=length;
            a=b;
        }
    };
    ray({end},f.dark?QColor("#9afafa"):QColor("#087b90"),1.1f);
    for(const auto& hit:f.path.hits)
        contact(out,start+(end-start)*hit.position,width*3.1f,QColor("#fe7b40"));
    int count=0;
    if(f.echoes)for(const auto& e:f.path.echoes){
        if(++count>3)break;
        const QColor ink=e.id<0?QColor("#e79bff"):QColor(f.dark?"#ffc25a":"#d58720");
        if(e.twice())ray({v(e.point),v(e.second),end},ink,.86f);
        else ray({v(e.point),end},ink,.86f);
    }
    if(!f.path.edges.empty())
        ray({v(f.path.edges.front().point),end},QColor(f.dark?"#bbabff":"#7353d6"),.93f);
    contact(out,end,width*4.4f,QColor("#f9ffff"));
    return out;
}
} // namespace room
