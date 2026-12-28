#include "RoomDevices.h"

#include <QMatrix4x4>
#include <QVector3D>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace room {
namespace {

using V = QVector3D;
using Ink = unsigned;
constexpr Ink voidBlack=0x091b29, recess=0x102838, rim=0x20394b, steel=0x527187,
              trim=0x7994a6, metal=0xaac0cb, porcelain=0xe6f1f5, paper=0xf5fbfe,
              mint=0x69ffcf, dim=0x37536a;
constexpr V up(0,0,1), front(0,1,0);

// Model in panel units (about 100 units across a device). The same frame
// tilts a part and all the etched markings on it, including their normals.
struct Model {
    bool powered;
    std::vector<DeviceVertex> mesh;
    QMatrix4x4 pose;

    explicit Model(bool on):powered(on){mesh.reserve(900);}
    Ink lit(Ink colour=mint,Ink off=dim)const{return powered?colour:off;}

    void triangle(V a,V b,V c,Ink ink){
        V n=pose.mapVector(V::normal(a,b,c));
        for(auto p:{a,b,c}){
            p=pose.map(p);
            mesh.push_back({p.x(),p.y(),p.z(),n.x(),n.y(),n.z(),
                            float(ink>>16)/255.f,float((ink>>8)&255)/255.f,float(ink&255)/255.f});
        }
    }
    void quad(V a,V b,V c,V d,Ink ink){
        triangle(a,b,c,ink);triangle(a,c,d,ink);
    }
    void line(V a,V b,V normal,float width,Ink ink){
        V d=V::normal(normal,b-a)*(width*.5f);
        quad(a-d,b-d,b+d,a+d,ink);
    }
    void face(float x,float y,float z,float width,float height,Ink ink){
        V p(x,y,z),u(width*.5f,0,0),v(0,0,height*.5f);
        quad(p-u-v,p-u+v,p+u+v,p+u-v,ink);
    }
    void top(float x,float y,float z,float width,float depth,Ink ink){
        V p(x,y,z),u(width*.5f,0,0),v(0,depth*.5f,0);
        quad(p-u-v,p+u-v,p+u+v,p-u+v,ink);
    }

    // Corresponding counterclockwise rings viewed from the upper end.
    template<size_t N>
    void bridge(const std::array<V,N>& a,const std::array<V,N>& b,Ink ink){
        for(size_t i=0;i<N;++i){
            size_t j=(i+1)%N;
            quad(a[i],a[j],b[j],b[i],ink);
        }
    }
    template<size_t N>
    void caps(const std::array<V,N>& a,const std::array<V,N>& b,Ink ink){
        for(size_t i=1;i+1<N;++i){
            triangle(a[0],a[i+1],a[i],ink);
            triangle(b[0],b[i],b[i+1],ink);
        }
    }
    // Chassis have clipped vertical corners and a small sloping shoulder.
    // Coordinates use the centre of the base, so stacked parts meet exactly.
    void block(float x,float y,float z,float w,float d,float h,Ink ink,float cut=0,float bevel=0){
        auto ring=[&](float level,float inset){
            const float l=x-w*.5f+inset,r=x+w*.5f-inset;
            const float b=y-d*.5f+inset,f=y+d*.5f-inset;
            const float k=cut-inset*.5f;
            return std::array<V,8>{{{l+k,b,level},{r-k,b,level},{r,b+k,level},{r,f-k,level},
                                   {r-k,f,level},{l+k,f,level},{l,f-k,level},{l,b+k,level}}};
        };
        if(!cut){
            auto a=ring(z,0),b=ring(z+h,0);
            std::array<V,4> lo{a[0],a[2],a[4],a[6]},hi{b[0],b[2],b[4],b[6]};
            bridge(lo,hi,ink);caps(lo,hi,ink);
            return;
        }
        auto lo=ring(z,0),hi=ring(z+h,bevel);
        if(bevel){
            auto seam=ring(z+h-bevel,0);
            bridge(lo,seam,ink);bridge(seam,hi,ink);
        }else bridge(lo,hi,ink);
        caps(lo,hi,ink);
    }
    template<size_t N=8>
    void barrel(V a,V b,float radius,Ink ink){
        const auto axis=(b-a).normalized();
        V u=V::normal(axis,std::abs(axis.z())>.9f?front:up),v=V::crossProduct(axis,u);
        std::array<V,N> lo,hi;
        for(size_t i=0;i<N;++i){
            float phi=(i+.5f)*6.283185307f/N;
            V r=(std::cos(phi)*u+std::sin(phi)*v)*radius;
            lo[i]=a+r;hi[i]=b+r;
        }
        bridge(lo,hi,ink);caps(lo,hi,ink);
    }

    // Recessed 8P8C socket with metal surround, contact strip and latch.
    void port(float x,float y,float z,float width){
        face(x,y+.2f,z,width,width*.77f,trim);
        face(x,y+.4f,z,width*.81f,width*.56f,voidBlack);
        face(x,y+.6f,z+width*.15f,width*.55f,width*.09f,0xc0ad7b);
        face(x,y+.6f,z-width*.26f,width*.36f,width*.13f,voidBlack);
    }
    void rear(float x,float y,float z,float width,float height,Ink ink){
        V p(x,y,z),u(width*.5f,0,0),v(0,0,height*.5f);
        quad(p-u-v,p+u-v,p+u+v,p-u+v,ink);
    }
    void vents(float x,float y,float z,int count,float length,Ink ink=recess){
        for(int i=0;i<count;++i)top(x+4*i,y,z,2,length,ink);
    }
    void terminal(float x,float y,float z,float size){
        auto p=[&](float a,float b){return V(x+size*a,y,z+size*b);};
        const auto ink=lit(0xc0faff,recess);
        line(p(-.52f,.34f),p(-.15f,-.01f),front,size*.13f,ink);
        line(p(-.15f,.01f),p(-.52f,-.34f),front,size*.13f,ink);
        line(p(.01f,-.30f),p(.55f,-.30f),front,size*.12f,ink);
    }

    void keys(float x,float y,float z,float width){
        top(x,y,z,width,25,rim);
        const float spacing=(width-3)/10;
        for(int row=0;row<4;++row){
            for(int i=0;i<10;++i){
                const bool space=row==3&&i==2;
                float col=i-4.5f+(space?2.5f:0.f);
                top(x+col*spacing,y+5.8f*(row-1.5f),z+.22f,
                    spacing*(space?6:1)-1.5f,4.2f,space?metal:trim);
                if(space)i+=5;
            }
        }
    }
    void monitor(float width,float height){
        block(0,0,0,width,8,height,rim,2,1.4f);
        face(0,4.3f,height*.53f,width-8,height-11,lit(0x235975,recess));
        // A broad diagonal reflection is legible even in a small viewport.
        auto l=width*.5f-4,t=height*1.03f-5.5f,b=height*.03f+5.5f;
        quad({l-30,4.5f,b},{l-12,4.5f,t},{l-2,4.5f,t},{l-20,4.5f,b},lit(0x357694,0x163142));
        terminal(-3,4.8f,height*.53f,width*.37f);
        face(l-3,4.3f,3,6,2,lit());
        rear(0,-4.2f,height*.5f,17,5,steel);
        for(int i=0;i<8;++i)rear(i*6-21,-4.25f,11,3,7,recess);
    }
    void computer(){
        block(0,-15,0,47,30,4,steel,4,1.5f);
        block(0,-18,4,15,12,25,rim,2);
        pose.translate(0,-15,23);monitor(96,61);pose.setToIdentity();
        block(-7,24,0,76,29,4,rim,3,1.4f);
        keys(-7,24,4.15f,71);
        block(42,23,0,13,20,7,steel,4,2);
        top(42,20,7.2f,2,6,rim);
    }
    void laptop(){
        block(0,0,0,100,72,5,rim,5);
        block(0,0,5,100,72,3,metal,5,1.6f);
        keys(0,-8,8.2f,87);
        top(0,20,8.2f,32,18,steel);top(0,20,8.4f,29,15,trim);
        for(float x:{-32.f,32.f})barrel({x-10,-30,9},{x+10,-30,9},4,steel);
        pose.translate(0,-30,8);pose.rotate(14,1,0,0);monitor(98,61);
    }
    void server(){
        block(0,0,0,66,54,5,recess,3);
        block(0,0,5,70,62,95,0x435f78,4,3);
        block(0,30,7,62,5,84,rim,2);
        for(int i=0;i<3;++i){
            float z=81-19*i;
            face(0,33,z,56,16,trim);
            face(0,33.2f,z,53,13,voidBlack);
            block(-6,34,z-1,31,3,3,metal);
            face(19,33.5f,z,6,5,lit(i==0?mint:0x82c9ea));
        }
        for(int i=0;i<6;++i)face(-23+5*i,33,22,2.4f,15,steel);
        port(17,33,22,15);
        face(22,31.4f,94,9,3,lit());
        for(float x:{-23.f,7.f})vents(x,0,100.2f,5,33,rim);
        rear(0,-31.2f,50,53,78,rim);
        barrel<12>({0,-31.4f,62},{0,-32,62},23,trim);
        barrel<12>({0,-32,62},{0,-32.4f,62},20,recess);
        for(int i=0;i<5;++i)rear(0,-32.8f,50+i*6,(i==0||i==4)?26:36,2,steel);
        rear(-11,-31.5f,23,20,13,voidBlack);
        rear(13,-31.5f,23,15,9,trim);
    }
    void arrow(V a,V b,Ink ink,int size=8){
        V d=(b-a).normalized(),r=V::crossProduct(up,d);
        auto tail=b-d*size;
        line(a,tail,up,4,ink);
        triangle(tail-r*(size*.7f),b,tail+r*(size*.7f),ink);
    }
    void rackSides(float depth,float middle,Ink ink){
        const float y=-depth*.5f-.25f;
        rear(0,y,middle,87,20,ink);
        rear(-28,y-.25f,middle,18,12,voidBlack);
        rear(-28,y-.5f,middle,9,3,metal);
        for(int i=0;i<10;++i)rear(-9+5*i,y-.25f,middle,2.4f,11,voidBlack);
        for(int s:{-1,1}){
            pose.rotate(90.f*s,0,0,1);
            for(int i=0;i<6;++i)face(i*5-12,50.2f,middle,2,13,ink);
            pose.setToIdentity();
        }
    }
    void network(bool sw){
        const float h=sw?37:41,d=sw?60:74;
        block(0,0,0,92,d-5,4,recess,2);
        block(0,0,4,100,d,h-4,sw?0x2d7372:0x315e80,4,2.4f);
        face(0,d*.5f+.2f,h*.51f,93,h-8,sw?0x21595b:0x294b68);
        face(-39,d*.5f+.6f,h-9,8,3,lit());
        top(-34,d*.5f-7,h+.3f,13,3,lit());
        rackSides(d,h*.54f,sw?0x194847:rim);
        if(sw){
            for(int i=0;i<5;++i){
                for(float z:{13.f,26.f})port(-21+14*i,30.4f,z,12);
            }
            for(int i=0;i<3;++i)face(-39+i*4,30.6f,15,2,10,recess);
            arrow({-23,-8,37.4f},{23,-8,37.4f},porcelain,10);
            arrow({23,8,37.4f},{-23,8,37.4f},porcelain,10);
        }else{
            for(int i=0;i<4;++i)port(-27+18*i,37.4f,17,15);
            for(auto v:{V(1,0,0),V(-1,0,0),V(0,1,0),V(0,-1,0)}){
                V p(0,0,h+.3f);arrow(p+v*2,p+v*27,porcelain,11);
            }
        }
        for(float x:{-41.f,33.f})vents(x,0,h+.2f,3,23);
    }
    void firewall(){
        block(0,0,0,92,64,5,0x4c3431,4);
        block(0,0,5,100,74,40,0x9e5738,4,2.5f);
        face(0,37.3f,21,92,26,0x613c31);
        for(int i=0;i<4;++i)port(-27+18*i,37.5f,20,15);
        face(-37,37.4f,38,10,3,lit());
        rackSides(74,23,0x563325);
        for(int sign:{-1,1}){
            for(int i=0;i<3;++i)block(sign*(30+6*i),0,45,3,48,5,0xd78c5f);
        }
        // A pentagonal shield with a tick, printed on the copper lid.
        quad({-22,-21,45.3f},{22,-21,45.3f},{18,9,45.3f},{-18,9,45.3f},paper);
        triangle({-18,9,45.3f},{18,9,45.3f},{0,26,45.3f},paper);
        line({-11,-2,45.6f},{-3,7,45.6f},up,5,0x713623);
        line({-4,7,45.6f},{12,-11,45.6f},up,5,0x713623);
    }

    void accessPoint(){
        block(0,0,0,84,59,15,0x28586a,9);
        block(0,0,15,86,61,15,porcelain,10,4);
        for(float s:{-1.f,1.f}){
            barrel({32*s,-21,29},{32*s,-21,40},6,rim);
            V start(32*s,-21,37),end(45*s,-26,97);
            barrel(start,end,4,0x355f74);
            barrel(end,end+(end-start)*.07f,4,metal);
            for(int i=0;i<4;++i)face(s*(15+i*4),29.8f,8,2,7,recess);
        }
        port(0,29.8f,8,14);
        face(0,30.8f,20,19,3,lit());
        const auto mark=lit(0x075979,trim);
        barrel({0,14,30},{0,14,30.5f},3.6f,mark);
        for(float radius:{12.f,22.f,32.f}){
            auto arc=[&](int i,float margin){
                float angle=(i-4)*.23f;
                return V(std::sin(angle)*(radius+margin),15-std::cos(angle)*(radius+margin),30.3f);
            };
            for(int i=0;i<8;++i)quad(arc(i,-2.5f),arc(i,2.5f),arc(i+1,2.5f),arc(i+1,-2.5f),mark);
        }
    }
    void printer(){
        block(0,0,0,85,58,14,rim,4);
        block(0,0,14,100,64,35,steel,6,3);
        top(0,-17,49.3f,78,10,recess);
        face(0,32.4f,22,82,12,voidBlack);
        face(-26,32.4f,38,27,9,recess);
        face(-26,32.7f,38,22,6,lit(0xa6eaf0,recess));
        face(36,32.4f,38,7,5,lit());
        for(int i=0;i<6;++i)face(i*4-4,32.4f,38,2,6,rim);
        block(0,45,11,74,32,5,rim,3);
        block(0,45,16,63,29,1,paper);
        for(int i=0;i<3;++i)top(i?-8:-13,40+i*6,17.35f,i?34:24,2,trim);
        pose.translate(0,-17,48);pose.rotate(16,1,0,0);
        block(0,0,0,66,2,43,metal);
        face(0,1.15f,21,64,41,paper);
        rear(0,-1.15f,21,64,41,paper);
        for(int i=0;i<3;++i)face(-5-i*3,1.3f,16+i*7,40-i*6,3,i==2?steel:metal);
    }
    void phone(){
        block(0,-4,0,84,72,16,rim,6);
        block(0,-29,16,71,21,17,rim,4);
        pose.translate(0,0,23);pose.rotate(-16,1,0,0);
        block(0,0,-6,89,85,12,0x405e75,5,2);
        // Receiver and earpieces, separated from the dial by a cradle.
        block(-27,0,6,29,77,5,recess,5);
        for(float y:{-31.f,31.f})block(-27,y,11,28,21,17,rim,7,4);
        block(-27,0,19,17,60,10,rim,4,3);
        top(-31,0,29.2f,2,41,steel);
        top(15,-22,6.3f,50,27,voidBlack);
        top(15,-22,6.5f,45,22,lit(0xb7e6ea,recess));
        for(int i=0;i<2;++i)top(8-i*3,-25+i*7,6.7f,20-i*6,3,lit(0x38748a,recess));
        for(int i=0;i<3;++i)top(24+i*4,-19-i*2,6.7f,2,4+i*4,lit(0x21617b,recess));
        for(int i=0;i<3;++i)for(int j=0;j<4;++j)
            block(-5+10*i,j*10-5,6,7,7,2.5f,metal);
        barrel({31,9,6},{31,9,9},9,recess);
        barrel({31,9,9},{31,9,10},5,trim);
        top(31,27,6.2f,9,5,lit());
    }
    void camera(){
        block(0,-17,0,52,40,9,trim,8,3);
        barrel({0,-17,9},{0,-17,43},10,steel);
        barrel({-15,-17,36},{15,-17,36},10,rim);
        pose.translate(0,-17,63);pose.rotate(-7,1,0,0);
        barrel<16>({0,-29,0},{0,40,0},28,metal);
        barrel<16>({0,16,0},{0,25,0},29,steel);
        block(0,8,17,55,80,14,porcelain,7,3);
        barrel({0,-29,0},{0,-31,0},21,steel);
        rear(0,-31.3f,-3,20,13,rim);
        barrel<16>({0,40,0},{0,44,0},27,porcelain);
        barrel<16>({0,44,0},{0,47,0},23,recess);
        barrel<12>({0,47,0},{0,50,0},15,steel);
        barrel<12>({0,50,0},{0,52,0},12,voidBlack);
        barrel({0,52,0},{0,53,0},8,lit(0x137789,recess));
        barrel({3,53,4},{3,54,4},3,paper);
        for(float x:{-18.f,18.f})face(x,47.4f,0,4,6,lit(0x84f7ec,steel));
        top(0,-18,31.2f,14,5,lit());
    }
    void sensor(){
        block(0,0,0,80,37,8,rim,4);
        block(0,0,8,95,37,71,0x356565,6,3);
        top(0,0,79.4f,55,6,recess);
        rear(0,-18.8f,44,58,43,0x24494d);
        for(int i=0;i<4;++i)rear(0,-19.1f,34+7*i,36,3,recess);
        face(0,18.9f,55,70,30,rim);
        face(0,19.2f,55,64,24,lit(0xc2e3d5,recess));
        // A sample trace, deliberately without a numeric measurement.
        const std::array<V,7> sample{{{-28,19.5f,55},{-15,19.5f,55},{-9,19.5f,48},
            {-2,19.5f,63},{4,19.5f,51},{10,19.5f,55},{27,19.5f,55}}};
        for(size_t i=1;i<sample.size();++i)
            line(sample[i-1],sample[i],front,3.8f,lit(0x14625b,recess));
        face(-20,19,24,30,23,metal);
        for(int i=0;i<3;++i)face(-20,19.3f,18+i*6,22,3,rim);
        for(int i=0;i<4;++i){
            face(4+i*4,19,24,2,21,metal);
            face(10,19,18+i*4,21,2,metal);
        }
        face(10,19.4f,24,14,14,recess);
        barrel({31,18,24},{31,21,24},6,recess);
        barrel({31,21,24},{31,22,24},4,lit());
    }
};

} // namespace

std::vector<DeviceVertex> deviceMesh(const QString& type,bool powered){
    Model m(powered);
    if(type=="pc")m.computer();
    else if(type=="laptop")m.laptop();
    else if(type=="server")m.server();
    else if(type=="switch"||type=="router")m.network(type=="switch");
    else if(type=="ap")m.accessPoint();
    else if(type=="firewall")m.firewall();
    else if(type=="printer")m.printer();
    else if(type=="phone")m.phone();
    else if(type=="camera")m.camera();
    else if(type=="iot")m.sensor();
    else return {};

    V lo(1000,1000,1000),hi(-1000,-1000,-1000);
    for(const auto& v:m.mesh){
        lo={std::min(lo.x(),v.x),std::min(lo.y(),v.y),std::min(lo.z(),v.z)};
        hi={std::max(hi.x(),v.x),std::max(hi.y(),v.y),std::max(hi.z(),v.z)};
    }
    const auto size=hi-lo;
    const float scale=1/std::max({size.x(),size.y(),size.z()});
    const auto centre=(lo+hi)*.5f;
    for(auto& v:m.mesh){
        v.x=(v.x-centre.x())*scale;
        v.y=(v.y-centre.y())*scale;
        v.z=(v.z-lo.z())*scale;
    }
    return std::move(m.mesh);
}

} // namespace room
