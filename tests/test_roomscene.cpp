#include "RoomScene.h"
#include <iostream>

using namespace room;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){if(++failures<16)std::cerr<<"line "<<__LINE__<<": "<<#expr<<"\n";}}while(false)
int main(){
    QVariantMap ap{{"id",3},{"type","ap"},{"name","AP3"},{"power",true},{"wireless",true},
        {"x",-23.25},{"y",41.5},{"band",24},{"channel",6},{"rfWidth",20},{"dbm",13},{"measured",true}};
    auto off=ap;off["id"]=7;off["power"]=false;
    auto disabled=ap;disabled["id"]=8;disabled["wireless"]=false;
    auto other=ap;other["id"]=11;other["x"]=74;other["storey"]=2;
    other["channel"]=36;other["band"]=50;
    QVariantMap pc{{"id",14},{"type","pc"},{"x",134.5},{"y",38.75},{"power",true}};
    QVariantMap wall{{"id",21},{"x",41.75},{"y",-80},{"x2",41.75},{"y2",125},
        {"material","brick"},{"title","Кирпич"},{"db24",9},{"db5",13},{"db6",16}};
    auto behind=wall;behind["id"]=24;behind["x"]=behind["x2"]=44;behind["storey"]=2;
    auto corrupt=ap;corrupt["id"]=18;corrupt["x"]=qQNaN();
    QVariantMap plan{{"devices",QVariantList{ap,off,disabled,pc,other,corrupt}},
        {"walls",QVariantList{wall,behind}},{"storey",1}};
    const auto scene=Scene::read(plan);
    EXPECT(scene.nodes.size()==4);
    EXPECT(scene.sites.size()==2);
    EXPECT(scene.walls.size()==2);
    EXPECT(scene.bounds.contains({134.5,38.75}));
    EXPECT(scene.bounds.contains({41.75,-80}));
    EXPECT(scene.bounds.contains({-23.25,41.5}));
    EXPECT(scene.find(7)==nullptr&&scene.find(8)==nullptr);
    EXPECT(scene.find(3)&&scene.find(3)->at.x==-23.25&&scene.find(3)->power==13);
    EXPECT(scene.find(11)&&scene.find(11)->at.z==30&&scene.find(11)->band.frequency()==5180);
    const auto path=scene.path(3,{135.75,41.5},1.5);
    EXPECT(path.hits.size()==1&&path.hits[0].id==21&&path.wallLoss==9);
    EXPECT(path.metres==15.9);
    EXPECT(scene.path(11,{135.75,41.5},1.5).slabs==1);
    EXPECT(scene.path(3,{-23.25,41.5},.1).metres==1.4);
    EXPECT(scene.path(3,{-23.25,41.5},2.9).metres==1.4);
    EXPECT(scene.path(7,{135.75,41.5},1.5).id==0);
    EXPECT(scene.path(3,{135.75,41.5},1.5).signal==
        net::rf::receive(*scene.find(3),{135.75,41.5,0},scene.walls).signal);
    plan["storey"]=2;
    const auto upstairs=Scene::read(plan);
    EXPECT(upstairs.nodes.size()==1&&upstairs.nodes.front().id==11);
    EXPECT(upstairs.path(3,{135.75,41.5},2.9).slabs==1);
    EXPECT(upstairs.path(11,{135.75,41.5},1.5).slabs==0);
    EXPECT(Scene::read({}).bounds.isValid());
    for(double yaw:{-22.,0.,47.,90.,178.,315.})
        for(double pitch:{16.,39.,65.,87.}){
            const auto cam=Camera::fit(scene.bounds,{720,460},yaw,pitch,1.,{});
            for(QPointF p:{scene.bounds.topLeft(),scene.bounds.topRight(),scene.bounds.bottomLeft(),scene.bounds.bottomRight()}){
                for(double z:{-15.,0.,15.}){
                    auto pt=cam.project(p,z);
                    EXPECT(QRectF(0,0,720,460).contains(pt));
                    EXPECT(QLineF(cam.pick(pt,z),p).length()<.001);
                    auto ndc=cam.matrix().map(QVector3D(p.x(),p.y(),z));
                    EXPECT(qAbs(pt.x()-(ndc.x()+1)*360.)<.001);
                    EXPECT(qAbs(pt.y()-(1-ndc.y())*230.)<.001);
                    EXPECT(qAbs(ndc.z())<1.);
                }
            }
        }
    auto zoomed=Camera::fit(scene.bounds,{430,220},-18.,47.,2.3,{33,-30});
    EXPECT(QLineF(zoomed.pick(zoomed.project({1,1},10),10),{1,1}).length()<.001);
    std::cout<<"room scene checks "<<checks<<" failed "<<failures<<"\n";
    return failures?1:0;
}
