#include "RoomDevices.h"

#include <QVector3D>
#include <algorithm>
#include <cmath>
#include <iostream>

using room::DeviceVertex;
using V = QVector3D;
static V point(const DeviceVertex& v){return {v.x,v.y,v.z};}
static V normal(const DeviceVertex& v){return {v.nx,v.ny,v.nz};}
static V paint(const DeviceVertex& v){return {v.r,v.g,v.b};}

static bool check(const QString& kind){
    auto mesh=room::deviceMesh(kind,true);
    auto off=room::deviceMesh(kind,false);
    if(mesh.empty()||mesh.size()%3||mesh.size()>1800||mesh.size()!=off.size())return false;
    V lo(1,1,1),hi(-1,-1,-1);
    bool light=false;
    for(size_t i=0;i<mesh.size();i+=3){
        const auto a=point(mesh[i]),b=point(mesh[i+1]),c=point(mesh[i+2]);
        const auto cross=V::crossProduct(b-a,c-a);
        if(cross.lengthSquared()<1e-14f)return false;
        for(size_t j=i;j<i+3;++j){
            const auto v=mesh[j];
            if(point(v)!=point(off[j])||normal(v)!=normal(off[j]))return false;
            if(paint(v)!=paint(mesh[i])||(normal(v)-cross.normalized()).length()>0.0001f)return false;
            for(int k=0;k<3;++k){
                if(!std::isfinite(point(v)[k])||!std::isfinite(normal(v)[k]))return false;
                for(auto rgb:{paint(v),paint(off[j])})if(!(rgb[k]>=0&&rgb[k]<=1))return false;
                lo[k]=std::min(lo[k],point(v)[k]);
                hi[k]=std::max(hi[k],point(v)[k]);
            }
            light|=paint(v).length()>paint(off[j]).length()+.25f;
        }
    }
    const auto size=hi-lo;
    constexpr float epsilon=.00001f;
    std::cout<<kind.toStdString()<<"  "<<mesh.size()/3<<" triangles\n";
    return light&&std::abs(lo.z())<epsilon&&std::abs(lo.x()+hi.x())<epsilon&&
           std::abs(lo.y()+hi.y())<epsilon&&std::abs(std::max({size.x(),size.y(),size.z()})-1)<epsilon;
}

int main(){
    int failed=0;
    for(const char* type:{"pc","laptop","server","switch","router","ap","firewall","printer","phone","camera","iot"}){
        if(!check(QString::fromLatin1(type))){
            std::cerr<<"Invalid device mesh for "<<type<<"\n";
            ++failed;
        }
    }
    if(!room::deviceMesh(QStringLiteral("unknown"),true).empty())++failed;
    return failed?1:0;
}
