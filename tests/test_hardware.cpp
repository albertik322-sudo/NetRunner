#include "HardwareArt.h"
#include <QCoreApplication>
#include <QImage>
#include <QSet>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    HardwareArt art;
    int checks=0,fails=0;
    auto expect=[&](bool ok,const QString& id){
        ++checks;
        if(!ok){++fails;std::cerr<<"FAIL "<<id.toStdString()<<"\n";}
    };
    for(QString model:{"camera","iot","printer","phone","firewall","ap","laptop"}){
        bool rack=model=="firewall",ap=model=="ap";
        for(auto night:{"d","l"})for(auto state:{"on","off"})for(auto scale:{2,4,6})for(bool wide:{false,true}){
            int w=ap?61:wide?116:rack?76:70,h=ap?57:rack?58:wide?70:60;
            QString id=model+"/"+QString::number(w)+"/"+QString::number(h)+"/"+night+"/"+state+(scale==2?"/small":"/fine");
            QSize size;
            auto im=art.requestImage(id,&size,QSize(w*scale,h*scale));
            expect(!im.isNull()&&size==QSize(w,h)&&im.size()==size*scale,id);
            int visible=0;QSet<QRgb> colors;
            for(int y=1;y<im.height();y+=scale)for(int x=1;x<im.width();x+=scale){
                auto color=im.pixel(x,y);if(qAlpha(color)>=200){++visible;colors.insert(color);}
            }
            expect(visible>w*h*.35&&colors.size()>=10,id+" detail");
            int px=ap?w/2:rack||wide?w/2:w-12,py=ap?49:rack?h-10:wide?h-9:model=="laptop"?49:52;
            expect(qAlpha(im.pixel(px*scale,py*scale))>200,id+" port");
        }
    }
    for(QString key:{"","unknown/70/60/d/on/fine","phone/32000/1/d/on/fine","camera/70/60/d/on"})
        expect(art.requestImage(key,nullptr,{}).isNull(),key);
    std::cout<<checks<<" equipment checks, "<<fails<<" failures\n";
    return fails?1:0;
}
