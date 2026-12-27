// Orthographic miniatures for the workbench, in logical equipment units.
// The renderer has no device state. Qt Quick shares the texture between
// identical chassis. Live displays, sockets, lamps and selection are QML.
#include "HardwareArt.h"
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

namespace {
using Ink=quint32;
constexpr Ink outline=0x20394b,deep=0x102838,black=0x091b29,metal=0xaac0cb,light=0xe6f1f5,
    white=0xf5fbfe,dark=0x2d4b60,trim=0x527187,edge=0x7994a6;
class Workshop {
    QPainter& p;
    const bool night,power,fine;
    const Ink rim,screen;
    const int w,h;

    void paint(Ink ink){p.setPen(Qt::NoPen);p.setBrush(QColor::fromRgb(ink));}
    void box(double x,double y,double width,double height,double radius,Ink ink){
        paint(ink);
        p.drawRoundedRect(QRectF(x,y,width,height),radius,radius);
    }
    void circle(double x,double y,double r,Ink ink){
        paint(ink);p.drawEllipse(QPointF(x,y),r,r);
    }
    void shape(std::initializer_list<QPointF> points,Ink color){
        QPolygonF polygon;
        for(auto point:points)polygon.append(point);
        paint(color);p.drawPolygon(polygon);
    }
    void path(const QPainterPath& curve,double width,Ink ink){
        QPen pen(QColor::fromRgb(ink),width,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);
        p.setPen(pen);p.setBrush(Qt::NoBrush);p.drawPath(curve);
    }
    void line(double x1,double y1,double x2,double y2,double width,Ink ink){
        QPainterPath l(QPointF(x1,y1));l.lineTo(x2,y2);path(l,width,ink);
    }
    void screw(double x,double y){
        if(!fine)return;
        circle(x,y,1.35,deep);circle(x,y,1,edge);line(x-.5,y+.5,x+.5,y-.5,.6,deep);
    }
    void vent(double x,double y,int count,double height,Ink ink=deep,double step=3.1){
        if(!fine)return;
        for(int i=0;i<count;++i)box(x+step*i,y,1.45,height,.72,ink);
    }
    void jack(double x,double y,Ink ink=dark){
        box(x-7.5,y-5.8,15,11.3,1.7,ink);
        box(x-6.2,y-4.7,12.4,9,1.4,deep);
    }
    void dock(){
        // Additional Ethernet modules use the full width of the base rail.
        if(h<=60)return;
        box(.6,h-16,w-1.2,15.2,2.4,rim);
        box(2,h-15,w-4,12.6,1.6,dark);
        box(3,h-14,w-6,9,1.2,deep);
    }
    void laptop(){
        box(5,1,60,38,3.8,rim);
        box(6.5,2.4,57,35,2.6,outline);
        box(9,5,52,29.3,1.3,screen);
        circle(35,3.2,.9,black);circle(35,3.2,.45,metal);
        box(10,36,49,4,1.4,black);
        box(12,36,12,2.5,.9,edge);box(46,36,12,2.5,.9,edge);
        // Hinge, keyboard well, rows of keys and palm rest.
        shape({{6,38},{64,38},{69.6,51},{69.6,54},{67,56.5},{3,56.5},{.4,54},{.4,51}},rim);
        shape({{7,39},{63,39},{68,51.5},{2,51.5}},metal);
        shape({{11,40},{59,40},{61,46.6},{9,46.6}},outline);
        if(fine){
            for(int j=0;j<3;++j)for(int i=0;i<11;++i){
                if(j==2&&i>2&&i<8)continue;
                box(12.1+4.22*i-.48*j,40.5+j*2,3.42,1.32,.25,trim);
            }
            box(23.8,44.5,20.8,1.25,.25,edge);
            box(26,47.2,18,3.9,.8,edge);
            box(27,47.6,16,2.8,.5,0xc3d3de);
        }
        box(2,51.5,66,2.9,1.2,trim);
        box(27,51.5,16,1.4,.7,outline);
        if(h<=60)jack(58.5,49);
        if(fine)box(7,52.3,8,1.2,.6,deep);
    }
    void printer(){
        auto paper=night?0xc1d4df:white;
        box(11,7,48,20,2,rim);
        box(15,1,40,22,1.1,outline);
        box(16.5,2.5,37,19,.4,paper);
        if(fine){
            box(20,6,16,1.9,.6,0x628193);
            box(20,10,26,1.3,.5,metal);
            box(20,13.2,19,1.3,.5,metal);
        }
        box(7,40,56,15,3,rim);
        box(9,41,52,12,1.4,trim);
        box(1,17,68,29,4.3,rim);
        box(2.6,18.6,64.8,25.8,3,0x3c596f);
        box(3,19,64,5.5,2.2,0x65849a);
        box(8,19.5,54,2.8,1.3,deep);
        box(7,26.5,19,6,1.1,deep);
        box(9,27.7,15,3.4,.6,power?0x9ed7db:dark);
        vent(30,27,6,5.2);
        circle(60,29.3,3.1,deep);
        box(6,35,58,8,2,deep);
        box(11,36,43,6,1.2,black);
        // Output tray and a second page sliding under the pinch rollers.
        shape({{13,39},{48,39},{48,54},{44,58.4},{6,58.4}},rim);
        shape({{15,39},{46.5,39},{42.9,56.6},{8.5,56.6}},paper);
        shape({{15,39},{46.5,39},{46,41.5},{14,41.5}},metal);
        if(fine){
            for(int i=0;i<3;++i)box(18-i*1.3,44+i*3.4,i==2?14:22,1.5,.6,i?edge:trim);
            box(10.5,54.7,32.8,1,.4,metal);
        }
        if(h<=60)jack(58.5,51.8,outline);
    }
    void phone(){
        // Base, raised left cradle and right display with physical softkeys.
        box(9,6,58,52,5,rim);
        box(10.7,7.6,54.6,48.6,3.8,0x304f67);
        box(12,9,52,4.3,1.8,0x537188);
        box(10,8,15,46,3.6,deep);
        box(26.4,11,35.8,17.4,2.3,deep);
        box(28.6,13,31.3,13.2,1.2,power?0xb7dce3:dark);
        if(fine&&power){
            box(31,15.5,12,2,.8,0x336175);
            box(31,20,19,1.4,.7,0x5e899b);
            box(31,22.7,13,1.3,.6,0x5e899b);
            for(int i=0;i<3;++i)box(52+i*2.1,18.8-i*1.5,1.4,2+i*1.5,.4,0x21617b);
        }
        for(int i=0;i<4;++i)box(27.5+i*9,29.4,6.8,2.5,.9,edge);
        for(int i=0;i<3;++i)for(int j=0;j<4;++j){
            double x=27+i*7,y=34+j*5;
            box(x,y,5.7,4.2,1.1,deep);
            box(x+.4,y,4.9,3.2,.8,j==3?edge:metal);
        }
        circle(56,40,6.3,deep);circle(56,40,5,edge);
        circle(56,40,3.3,outline);circle(56,40,2.4,metal);
        if(h<=60)jack(58.5,52,outline);
        // A curved handset stays distinct from the keypad even at low zoom.
        QPainterPath cord(QPointF(9,49));
        cord.cubicTo(4,59,18,60,18.5,54);
        path(cord,2.3,rim);
        QPainterPath shell(QPointF(7.5,3));
        shell.cubicTo(1.7,12,1.7,42,7,51);
        shell.quadTo(8,53,12,53);
        shell.lineTo(20,53);shell.quadTo(23,53,23,50);
        shell.lineTo(23,42);shell.quadTo(23,40,20,39);
        shell.lineTo(16.5,38);shell.quadTo(13.7,28,16.5,17);
        shell.lineTo(20,16);shell.quadTo(23,15,23,12);
        shell.lineTo(23,6);shell.quadTo(23,2,20,2);
        shell.lineTo(12,2);shell.closeSubpath();
        paint(outline);p.drawPath(shell);path(shell,1.6,rim);
        QPainterPath back(QPointF(9,6));back.cubicTo(3.6,15,4,41,9,49);path(back,3,trim);
        box(9,4.7,11.7,8.2,2,0x527086);
        box(9,42,11.7,8.2,2,0x527086);
        if(fine)for(auto y:{7,44})for(int i=0;i<3;++i)box(11.5+2.5*i,y,1.3,4,.65,deep);
    }
    void camera(){
        // Network camera on an articulated wall mount, looking slightly left.
        const Ink ceramic=night?0x9eb5bf:0xd9e7ea;
        box(50,27,15,28,2.4,rim);
        box(52,29,11,24,1.4,edge);
        screw(57,32);
        QPainterPath arm(QPointF(34,32));arm.lineTo(34,44);arm.lineTo(54,44);
        path(arm,9,rim);path(arm,5,metal);
        circle(34,43,5.5,outline);circle(34,43,3.8,trim);screw(34,43);
        if(h<=60)jack(58.5,52,outline);
        p.save();
        p.translate(24,25);
        p.rotate(-12);
        // Aluminium housing, rain hood and retaining band.
        box(-10,-16,48,32,8,rim);
        box(-9,-14.5,45.5,29,6,ceramic);
        box(0,7,34,6.6,2.6,edge);
        box(22,-12,3,25,1.2,trim);
        box(26,-11,1.6,21,.7,white);
        box(30,-7,4.2,13,1.8,0x829eaa);
        shape({{-14,-18},{33,-18},{38,-14},{39,-9},{-18,-9}},rim);
        shape({{-13,-16.3},{32,-16.3},{36,-13},{36,-11},{-15,-11}},light);
        // Recessed lens, IR illuminators, glass and reflection.
        circle(-3,1,18,rim);circle(-3,1,16.3,ceramic);circle(-3,1,14.4,deep);
        if(fine){
            for(auto point:{QPointF(-13,-5),QPointF(-9,-9),QPointF(3,-9),QPointF(7,-5),QPointF(7,7),QPointF(-13,7)})
                circle(point.x(),point.y(),1.15,power?0x9cbbb8:trim);
        }
        circle(-3,1,10.2,0x477282);circle(-3,1,8.7,black);
        circle(-3,1,6.3,power?0x1d5266:deep);
        circle(-3,1,4.2,black);
        circle(-6.3,-2.5,2.1,power?0xb4e3ec:trim);
        if(fine)circle(-.4,4,.9,power?0x82c9d4:trim);
        p.restore();
    }
    void sensor(){
        // Remote temperature probe and protected screw terminals.
        box(8,3,54,54,5,rim);
        box(9.8,4.6,50.4,50.6,3.7,0x215b5b);
        box(11,6,48,5,2,0x427b79);
        screw(13,8.5);screw(57,8.5);
        box(18,7,34,2,1,0x173e47);
        box(13,13,44,19,2.8,deep);
        box(15,15,40,15,1.6,power?0xc2e3d5:0x274343);
        // Ceramic grille and gas-permeable slits.
        box(14,35,19,17,2,outline);
        box(14.7,35,17.4,15.2,1.6,metal);
        for(int i=0;i<4;++i)box(17,37+i*3.1,13,1.6,.7,0x41676c);
        if(fine){
            for(int i=0;i<3;++i){
                box(38+i*3.3,33.8,1.5,12,.3,metal);
                box(35,36.4+i*3.2,12,1.5,.4,metal);
            }
            box(36.8,35,9.5,9.5,.9,deep);
            circle(39,37,.9,metal);
            for(int i=0;i<3;++i){box(36+4*i,48,2.6,4,.4,0xc0ad7b);box(36+4*i,49,2.6,2,.4,metal);}
        }
        circle(53,38,3.4,deep);circle(53,38,2.2,0x435f69);
        if(h<=60)jack(58.5,52,outline);
    }
    void access(){
        // Dual hinged aerials. The Wi-Fi symbol and radio lamp are separate.
        for(int i:{0,1}){
            double x=i?53:8,x2=i?58:3;
            line(x,31,x2,3.4,5.9,rim);
            line(x,31,x2,3.4,3.2,0x447384);
            line(x,25,x2,3.2,1,0x95b5bd);
            box(x-3.7,18,7.4,12,2,rim);
            box(x-2.2,20,4.4,7,1,edge);
        }
        box(5,16,51,39,9,rim);
        box(6.6,17.6,47.8,35.8,7.2,0x28586a);
        box(6.6,17.6,47.8,25.9,7.2,night?0xb6ccd4:0xdfeef1);
        box(10,19,41,3,1.5,night?0xd4e1e9:white);
        if(fine){
            vent(10.2,46,3,4.7,deep,3.1);
            vent(43.2,46,3,4.7,deep,3.1);
            for(int j=0;j<3;++j)box(46,27+j*3,5,1.45,.7,0x7394a1);
        }
        box(21,44,19,10.5,2.6,deep);
    }
    void firewall(){
        box(.4,.4,w-.8,h-.8,4.5,rim);
        box(1.7,1.7,w-3.4,h-3.4,3.4,0x754433);
        box(2.4,2.2,w-4.8,5.6,2,0xa46b4f);
        box(2.8,h-5,w-5.6,3,1,0x422f2b);
        // Rack ears and a copper heat spreader distinguish the appliance.
        box(3.6,10,14,25,2.3,0x4c3431);
        box(w-17.5,10,14,25,2.3,0x4c3431);
        box(5.5,12,10,5.6,1.8,deep);
        if(fine){
            for(int i=0;i<4;++i)box(6,20+i*3.3,9.4,1.7,.8,0xa67156);
            for(int i=0;i<6;++i)box(w-15,12.4+i*3.5,9.5,1.8,.8,0xbb8061);
            screw(7,5);screw(w-7,5);
            for(int side:{-1,1}){
                double x=w*.5+side*17;
                if((side<0&&x>19)||(side>0&&x<w-19))box(x-1,11,2,23,1,0x58372d);
            }
        }
        box(4,h-20,w-8,1.2,.6,0xb3785b);
        box(4,h-18.7,w-8,1,.5,0x422f2b);
    }
public:
    Workshop(QPainter& painter,bool darkMode,bool on,bool detail,int width,int height):
        p(painter),night(darkMode),power(on),fine(detail),rim(night?0x88a3b4:outline),
        screen(!on?0x182a36:night?0x315a74:0xd4e5ef),w(width),h(height){}
    bool draw(const QString& kind){
        if(kind=="firewall"){firewall();return true;}
        if(kind=="ap"){access();return true;}
        p.save();p.translate((w-70)/2.0,0);
        if(kind=="printer")printer();
        else if(kind=="camera")camera();
        else if(kind=="iot")sensor();
        else if(kind=="phone")phone();
        else if(kind=="laptop")laptop();
        else {p.restore();return false;}
        p.restore();dock();return true;
    }
};
}

QImage HardwareArt::requestImage(const QString& id,QSize* size,const QSize& requested){
    // One cached, oversampled image per material and size. Do not generate
    // different textures while zooming, panning or forwarding a packet.
    auto fields=id.split('/');
    if(fields.size()!=6)return {};
    int width=fields[1].toInt(),height=fields[2].toInt();
    if(width<58||height<53||width>640||height>80)return {};
    if(size)*size=QSize(width,height);
    int scale=requested.width()>0?qBound(2,qRound(double(requested.width())/width),6):4;
    QImage raster(width*scale,height*scale,QImage::Format_ARGB32_Premultiplied);
    raster.fill(Qt::transparent);
    QPainter painter(&raster);
    painter.setRenderHint(QPainter::Antialiasing,true);
    painter.scale(scale,scale);
    Workshop plate(painter,fields[3]=="d",fields[4]=="on",fields[5]=="fine",width,height);
    if(!plate.draw(fields[0]))return {};
    painter.end();return raster;
}
