#include "RoomView.h"
#include "RoomMesh.h"
#include <QFile>
#include <QPointer>
#include <rhi/qrhi.h>
#include <array>
#include <cstring>

using namespace room;
namespace {
using Pipeline=QRhiGraphicsPipeline;
using Binding=QRhiShaderResourceBinding;
using Bindings=QRhiShaderResourceBindings;
using Batch=QRhiResourceUpdateBatch;
using Buffer=std::unique_ptr<QRhiBuffer>;
using Stages=QRhiShaderStage;
constexpr int maxSlices=24;
struct Uniforms {
    float mvp[16];
    QVector4D props,area,view,propagation;
};
struct Field {
    Uniforms scene;
    QVector4D tx,grid,tint,sampleAt;
};
static_assert(sizeof(Uniforms)==128&&sizeof(Field)==192);
static_assert(sizeof(Vertex)==17*sizeof(float));
QShader shader(const QString& name){
    QFile file(":/art/"+name+".qsb");
    if(!file.open(QIODevice::ReadOnly))return {};
    return QShader::fromSerialized(file.readAll());
}
bool makeUniforms(QRhi* rhi,Buffer& buf,quint32 size){
    buf.reset(rhi->newBuffer(QRhiBuffer::Dynamic,QRhiBuffer::UniformBuffer,size));
    return buf->create();
}
Binding params(const Buffer& buf){
    return Binding::uniformBuffer(0,Binding::VertexStage|Binding::FragmentStage,buf.get());
}
struct Geometry {
    Buffer vertices;
    int count=0;
    bool upload(QRhi* rhi,Batch* batch,const void* bytes,quint32 size,int n){
        count=n;
        if(!n)return true;
        if(!vertices||vertices->size()<size){
            vertices.reset(rhi->newBuffer(QRhiBuffer::Dynamic,QRhiBuffer::VertexBuffer,size));
            if(!vertices->create())return false;
        }
        batch->updateDynamicBuffer(vertices.get(),0,size,bytes);
        return true;
    }
    bool upload(QRhi* rhi,Batch* batch,const Mesh& mesh){
        return upload(rhi,batch,mesh.data(),quint32(mesh.size()*sizeof(Vertex)),int(mesh.size()));
    }
    void draw(QRhiCommandBuffer* cb,int limit=0)const{
        if(!count)return;
        QRhiCommandBuffer::VertexInput input(vertices.get(),0);
        cb->setVertexInput(0,1,&input);
        cb->draw(limit?limit:count);
    }
};
struct RadioLayer {
    Layer volume;
    std::unique_ptr<QRhiTexture> wave,levels,pulses;
    Buffer param;
    std::unique_ptr<Bindings> bindings;
    bool create(QRhi* rhi,QRhiSampler* sampler,Batch* batch,Layer data){
        volume=std::move(data);
        QSize size(volume->nx,volume->ny*volume->nz);
        auto set=[&](auto& texture,const QByteArray& bytes){
            texture.reset(rhi->newTexture(QRhiTexture::RGBA8,size));
            if(!texture->create())return false;
            QRhiTextureSubresourceUploadDescription rows(bytes);
            batch->uploadTexture(texture.get(),QRhiTextureUploadDescription(QRhiTextureUploadEntry(0,0,rows)));
            return true;
        };
        if(!set(wave,volume->wave)||!set(levels,volume->levels)||
           !set(pulses,volume->pulses)||!makeUniforms(rhi,param,sizeof(Field)))return false;
        bindings.reset(rhi->newShaderResourceBindings());
        bindings->setBindings({params(param),
            Binding::sampledTexture(1,Binding::FragmentStage,wave.get(),sampler),
            Binding::sampledTexture(2,Binding::FragmentStage,levels.get(),sampler),
            Binding::sampledTexture(3,Binding::FragmentStage,pulses.get(),sampler)});
        return bindings->create();
    }
};
struct Gpu {
    QRhi* rhi=nullptr;
    int samples=0;
    Buffer scene;
    std::unique_ptr<Bindings> bindings;
    Geometry solid,shadows,partitions,rays,planes,interfaces;
    std::unique_ptr<QRhiSampler> sampler;
    std::vector<std::unique_ptr<RadioLayer>> layers;
    std::unique_ptr<Pipeline> opaque,translucent,field;
    std::shared_ptr<const Scene> snapshot;
    quint64 geometryVersion=0,rayVersion=0;
    bool ready=false;
};
} // namespace

class RoomRenderer final:public QQuickRhiItemRenderer {
    Frame frame;
    QPointer<RoomView> view;
    std::unique_ptr<Gpu> gpu;
    bool error=false;
    void status(bool failed){
        if(!view||error==failed)return;
        error=failed;
        QMetaObject::invokeMethod(view,[item=view,failed](){if(item)item->setGraphicsError(failed);},
                                  Qt::QueuedConnection);
    }
    bool createPipe(std::unique_ptr<Pipeline>& dest,Bindings* bindings,bool transparent,bool field){
        auto p=std::unique_ptr<Pipeline>(rhi()->newGraphicsPipeline());
        const QString file=field?"roomfield":"room";
        const auto vs=shader(file+".vert"),fs=shader(file+".frag");
        if(!vs.isValid()||!fs.isValid())return false;
        p->setShaderStages({{Stages::Vertex,vs},{Stages::Fragment,fs}});
        QRhiVertexInputLayout layout;
        using Attribute=QRhiVertexInputAttribute;
        if(field){
            layout.setBindings({{3*sizeof(float)}});
            layout.setAttributes({{0,0,Attribute::Float3,0}});
        }else{
            layout.setBindings({{sizeof(Vertex)}});
            layout.setAttributes({{0,0,Attribute::Float3,0},
               {0,1,Attribute::Float3,offsetof(Vertex,nx)},{0,2,Attribute::Float4,offsetof(Vertex,r)},
               {0,3,Attribute::Float4,offsetof(Vertex,s)},{0,4,Attribute::Float3,offsetof(Vertex,dx)}});
        }
        p->setVertexInputLayout(layout);
        p->setSampleCount(renderTarget()->sampleCount());
        p->setDepthTest(true);
        p->setDepthWrite(!transparent);
        p->setDepthOp(Pipeline::LessOrEqual);
        if(transparent){
            Pipeline::TargetBlend blend;
            blend.enable=true;
            blend.srcColor=Pipeline::SrcAlpha;
            blend.dstColor=Pipeline::OneMinusSrcAlpha;
            blend.srcAlpha=Pipeline::One;
            blend.dstAlpha=Pipeline::OneMinusSrcAlpha;
            p->setTargetBlends({blend});
        }
        p->setShaderResourceBindings(bindings);
        p->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
        if(!p->create())return false;
        dest=std::move(p);
        return true;
    }
    bool init(){
        Gpu& g=*gpu;
        g.rhi=rhi();
        g.samples=renderTarget()->sampleCount();
        if(!makeUniforms(rhi(),g.scene,sizeof(Uniforms)))return false;
        g.bindings.reset(rhi()->newShaderResourceBindings());
        g.bindings->setBindings({params(g.scene)});
        if(!g.bindings->create())return false;
        g.sampler.reset(rhi()->newSampler(QRhiSampler::Linear,QRhiSampler::Linear,QRhiSampler::None,
            QRhiSampler::ClampToEdge,QRhiSampler::ClampToEdge));
        return g.sampler->create()&&createPipe(g.opaque,g.bindings.get(),false,false)&&
            createPipe(g.translucent,g.bindings.get(),true,false);
    }
    void initialize(QRhiCommandBuffer*)override{
        if(!gpu||gpu->rhi!=rhi()||gpu->samples!=renderTarget()->sampleCount()){
            gpu=std::make_unique<Gpu>();
            gpu->ready=init();
        }
    }
    void synchronize(QQuickRhiItem* item)override{
        view=static_cast<RoomView*>(item);
        frame=view->data->frame;
    }
    int visibleSources()const{return frame.selected?1:std::max(1,int(frame.layers.size()));}
    int slices()const{
        if(frame.section)return 1;
        // Keep the receiver's plane even when hundreds of transmitters
        // share the view. Selecting any one restores the full volume.
        return std::clamp((frame.pulseMetres>=0?27:44)/visibleSources(),1,maxSlices);
    }
    bool show(size_t slot)const{
        return frame.layers[slot]&&(!frame.selected||frame.scene->sites[slot].id==frame.selected);
    }
    bool updateBuffers(Batch* batch){
        auto& g=*gpu;
        if(g.snapshot!=frame.scene){
            g.field.reset();
            g.layers.clear();
            g.layers.resize(frame.layers.size());
            g.snapshot=frame.scene;
        }
        if(!g.planes.vertices){
            std::array<float,maxSlices*18> data;
            int k=0;
            for(int i=0;i<maxSlices;++i)for(int corner:{0,1,3,0,3,2}){
                data[k++]=float(corner&1);
                data[k++]=float(corner>>1);
                data[k++]=float(i);
            }
            if(!g.planes.upload(rhi(),batch,data.data(),sizeof(data),maxSlices*6))return false;
        }
        const bool changed=g.geometryVersion!=frame.staticRevision;
        if(changed){
            const auto meshes=buildRoom(frame);
            if(!g.solid.upload(rhi(),batch,meshes.solid)||
               !g.shadows.upload(rhi(),batch,meshes.shadows)||
               !g.partitions.upload(rhi(),batch,meshes.partitions)||
               !g.interfaces.upload(rhi(),batch,meshes.interfaces.data(),
                                    quint32(meshes.interfaces.size()*sizeof(float)),
                                    int(meshes.interfaces.size()/3)))return false;
            g.geometryVersion=frame.staticRevision;
        }
        if(changed||g.rayVersion!=frame.pathRevision){
            if(!g.rays.upload(rhi(),batch,buildRays(frame)))return false;
            g.rayVersion=frame.pathRevision;
        }
        Uniforms u;
        const auto& c=frame.camera;
        const auto matrix=rhi()->clipSpaceCorrMatrix()*c.matrix();
        std::memcpy(u.mvp,matrix.constData(),sizeof(u.mvp));
        const auto& rect=frame.scene->bounds;
        u.area=QVector4D(rect.x(),rect.y(),rect.width(),rect.height());
        u.props=QVector4D(frame.seconds,frame.dark,frame.size(),c.scale);
        u.view=QVector4D(c.sa*c.cp,c.ca*c.cp,c.sp,frame.echoes);
        const auto density=std::clamp(std::log2(visibleSources()/4.)/3.,0.,1.);
        u.propagation=QVector4D(frame.pulseMetres,net::rf::c0*2.e-8,density,0);
        batch->updateDynamicBuffer(g.scene.get(),0,sizeof(u),&u);
        for(size_t i=0;i<frame.layers.size();++i){
            if(!show(i))continue;
            auto& handle=g.layers[i];
            if(!handle){
                handle=std::make_unique<RadioLayer>();
                if(!handle->create(rhi(),g.sampler.get(),batch,frame.layers[i]))return false;
                if(!g.field&&!createPipe(g.field,handle->bindings.get(),true,true))return false;
            }
            const auto& volume=*frame.layers[i];
            const auto& ap=frame.scene->sites[i];
            const auto& at=ap.at;
            const auto ink=frame.ink(i);
            const double frequency=ap.band.frequency();
            const auto step=40.*10.*net::rf::c0/(frequency*1.e6);
            const auto rise=at.z-net::rf::elevation(frame.scene->storey);
            const double cycles=std::fmod(frequency*frame.seconds/2000.,1.);
            Field field;
            field.scene=u;
            field.tx=QVector4D(at.x,at.y,rise,step);
            field.grid=QVector4D(volume.nx,volume.ny,volume.nz,slices());
            const float focus=!frame.paths?1.f:frame.pathKey>=0||frame.fresnel?
                (frame.path.id==ap.id?.31f:.045f):.81f;
            field.tint=QVector4D(ink.redF(),ink.greenF(),ink.blueF(),1.15*focus/std::sqrt(visibleSources()));
            field.sampleAt=QVector4D((frame.z()+14.)/28.,frame.section,cycles,
                                     ap.reflections&&frame.echoes);
            batch->updateDynamicBuffer(handle->param.get(),0,sizeof(Field),&field);
        }
        return true;
    }
    void render(QRhiCommandBuffer* cb)override{
        auto& g=*gpu;
        auto batch=rhi()->nextResourceUpdateBatch();
        if(g.ready&&!updateBuffers(batch))g.ready=false;
        status(!g.ready);
        cb->beginPass(renderTarget(),frame.dark?QColor("#0c1424"):QColor("#f1f5f8"),{1.f,0},batch);
        if(g.ready){
            const auto size=renderTarget()->pixelSize();
            auto use=[&](const auto& pipe,Bindings* bindings){
                cb->setGraphicsPipeline(pipe.get());
                cb->setViewport({0,0,float(size.width()),float(size.height())});
                cb->setShaderResources(bindings);
            };
            use(g.opaque,g.bindings.get());
            g.solid.draw(cb);
            use(g.translucent,g.bindings.get());
            g.shadows.draw(cb);
            for(size_t i=0;i<g.layers.size();++i)if(show(i)){
                use(g.field,g.layers[i]->bindings.get());
                g.planes.draw(cb,slices()*6);
            }
            use(g.translucent,g.bindings.get());
            g.partitions.draw(cb);
            if(!frame.section&&visibleSources()<=8&&g.interfaces.count){
                for(size_t i=0;i<g.layers.size();++i)if(show(i)){
                    use(g.field,g.layers[i]->bindings.get());
                    g.interfaces.draw(cb);
                }
                use(g.translucent,g.bindings.get());
            }
            g.rays.draw(cb);
        }
        cb->endPass();
    }
};
QQuickRhiItemRenderer* RoomView::createRenderer(){return new RoomRenderer;}
