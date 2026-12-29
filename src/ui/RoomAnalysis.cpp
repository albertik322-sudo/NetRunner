#include "RoomAnalysis.h"

namespace room {
using namespace net::rf;
Fresnel Fresnel::first(double metres,double frequencyMHz){
    if(!(metres>0&&frequencyMHz>0)||!std::isfinite(metres+frequencyMHz))return {};
    // ITU-R P.526, section 2.1: |TX-P| + |P-RX| = d + lambda/2.
    // The usual sqrt(lambda*d/4) is the far-field approximation.
    const double extra=.25*c0/(frequencyMHz*1.e6);
    return {metres*.5+extra,std::sqrt(extra*(metres+extra))};
}
std::optional<Fresnel::Contact> Fresnel::contact(const Wall& wall,Point from,Point to)const{
    if(!(major>0&&radius>0))return {};
    const auto axis=unit(to-from);
    const Point mid{(from.x+to.x)*.5,(from.y+to.y)*.5,(from.z+to.z)*.5};
    const Point a{wall.start.x,wall.start.y,elevation(wall.storey)-storeyPitch*.5};
    const Point b{wall.end.x,wall.end.y,a.z};
    const Point p=a-mid, u=b-a, v{0.,0.,storeyPitch};
    // Transform the ellipsoid to a sphere. Minimise the squared distance
    // on the finite wall, including the four edges and the interior.
    const double axial=radius/major;
    const auto metric=[&](Point l,Point r){
        return dot(l,r)-(1.-axial*axial)*dot(l,axis)*dot(r,axis);
    };
    const double uu=metric(u,u),uv=metric(u,v),vv=metric(v,v);
    if(!(uu>0.&&vv>0.))return {};
    const double up=metric(u,p),vp=metric(v,p);
    double best=100.*radius*radius+1.e-9;
    std::optional<Contact> result;
    const auto consider=[&](double s,double t){
        const auto d=p-scaled(u,-std::clamp(s,0.,1.))-scaled(v,-std::clamp(t,0.,1.));
        const auto value=metric(d,d);
        if(value>best)return;
        best=value;
        const double x=dot(d,axis);
        result=Contact{.1*(x+.5*(to-from).length()),.1*(d-scaled(axis,x)).length()};
    };
    const double det=uu*vv-uv*uv;
    if(det>0){
        const double s=(uv*vp-vv*up)/det,t=(uv*up-uu*vp)/det;
        if(s>=0.&&s<=1.&&t>=0.&&t<=1.){
            consider(s,t);
            return result;
        }
    }
    consider(0,-vp/vv);
    consider(1,-(vp+uv)/vv);
    consider(-up/uu,0);
    consider(-(up+uv)/uu,1);
    return result;
}

void describePaths(QVariantMap& m,const Scene& scene,const Path& p,const Point& target){
    const Site* ap=scene.find(p.id);
    if(!ap)return;
    const double ns=1.e9/c0;
    m["arrivalNs"]=p.metres*ns;
    m["pointLevel"]=p.pointLevel;
    m["spread"]=p.spread;
    const auto zone=Fresnel::first(p.metres,ap->band.frequency());
    m["fresnelRadius"]=zone.radius;
    m["fresnelMajor"]=zone.major;
    QVariantList obstructions;
    for(const auto& wall:scene.walls){
        const auto cut=zone.contact(wall,ap->at,target);
        if(!cut)continue;
        obstructions<<QVariantMap{{"name",scene.title(wall.id)},{"storey",wall.storey},
            {"along",cut->along},{"offset",cut->offset},
            {"crossed",std::any_of(p.hits.begin(),p.hits.end(),[&](const Hit& h){return h.id==wall.id;})}};
    }
    std::stable_sort(obstructions.begin(),obstructions.end(),[](const QVariant& a,const QVariant& b){
        return a.toMap()["along"].toDouble()<b.toMap()["along"].toDouble();
    });
    m["obstructions"]=obstructions;

    // Keys index power-ranked paths. The diagram is time-ordered, so the
    // user can inspect even a weaker early reflection without conflating them.
    QVariantList arrivals;
    auto add=[&](int key,const QString& name,double d,double power,const QVariantList& via){
        arrivals<<QVariantMap{{"key",key},{"name",name},{"distance",d},{"dbm",power},
            {"time",d*ns},{"delay",std::max(0.,d-p.metres)*ns},{"via",via}};
    };
    auto stop=[&](int id,double d){
        return QVariantMap{{"name",scene.title(id)},{"distance",d},{"time",d*ns},{"slab",id<0}};
    };
    add(directPath,QStringLiteral("Прямой луч"),p.metres,p.directLevel,{});
    int key=firstEcho;
    for(const auto& ray:p.echoes){
        auto name=scene.title(ray.id);
        QVariantList via{stop(ray.id,ray.firstLeg)};
        if(ray.twice()){
            name+=QStringLiteral(" → ")+scene.title(ray.secondId);
            via<<stop(ray.secondId,ray.firstLeg+ray.middleLeg);
        }
        add(key++,name,ray.metres,ray.dbm,via);
    }
    key=firstEdge;
    for(const auto& ray:p.edges){
        auto name=QStringLiteral("Край · ")+scene.title(ray.id);
        add(key++,name,ray.metres,ray.dbm,{stop(ray.id,ray.firstLeg)});
    }
    std::stable_sort(arrivals.begin(),arrivals.end(),[](const QVariant& a,const QVariant& b){
        return a.toMap()["distance"].toDouble()<b.toMap()["distance"].toDouble();
    });
    m["arrivals"]=arrivals;
}
} // namespace room
