// SPDX-License-Identifier: GPL-2.0-only
// Run Prism's three WGSL passes without a surface, OpenXR or Android framework.
// WebGPU issues two draws per pass, selecting the eye with firstInstance.
#include "start.h"
#include "shader.h"
#include "quality.h"
#include <cstdio>
#include <cmath>
#include <cstdarg>
#include <memory>
#include <vector>

extern "C" int __wrap___android_log_print(int,const char*,const char* fmt,...) {
    va_list va;
    va_start(va,fmt);
    int n=vfprintf(stderr,fmt,va);
    va_end(va);
    fputc('\n',stderr);
    return n;
}

extern "C" void* __real_dlopen(const char*,int);
extern "C" void* __wrap_dlopen(const char* name,int flags) {
    if(name) {
        const char* base=strrchr(name,'/');
        if(!strcmp(base?base+1:name,"libvulkan.so")) {
            void* handle=__real_dlopen("libgo_vk.so",flags);
            if(!handle) fprintf(stderr,"dawn HAL load failed: %s\n",dlerror());
            return handle;
        }
    }
    return __real_dlopen(name,flags);
}

using namespace wgpu;
#define CHECK(x) do {if(!(x)){fprintf(stderr,"dawn FAIL at %d: %s\n",__LINE__,#x);return false;}}while(false)

static bool map(DawnState& state,const Buffer& buf,size_t size) {
    struct Mapping { bool done=false,ok=false; };
    auto m=std::make_shared<Mapping>();
    buf.MapAsync(MapMode::Read,0,size,CallbackMode::AllowProcessEvents,
        [m](MapAsyncStatus status,StringView){
            m->ok=status==MapAsyncStatus::Success;
            m->done=true;
        });
    for(int i=0;i<5000 && !m->done;++i) {
        wgpuInstanceProcessEvents(state.instance);
        if(!m->done) usleep(1000);
    }
    return m->done && m->ok && !state.errors;
}

static ShaderModule module(const Device& dev,const char* code) {
    ShaderSourceWGSL src;
    src.code=code;
    ShaderModuleDescriptor desc{.nextInChain=&src};
    return dev.CreateShaderModule(&desc);
}

static void submit(const Queue& queue,const CommandEncoder& enc) {
    auto commands=enc.Finish();
    queue.Submit(1,&commands);
}

static bool compute(DawnState& state,const Device& dev,const Queue& queue) {
    constexpr unsigned count=256, bytes=count*4;
    BufferDescriptor storage{.usage=BufferUsage::Storage|BufferUsage::CopySrc,.size=bytes};
    BufferDescriptor cpu{.usage=BufferUsage::MapRead|BufferUsage::CopyDst,.size=bytes};
    auto buffer=dev.CreateBuffer(&storage), readback=dev.CreateBuffer(&cpu);
    ComputePipelineDescriptor desc{};
    desc.compute.module=module(dev,R"(
        @group(0) @binding(0) var<storage,read_write> values: array<u32>;
        @compute @workgroup_size(32) fn main(@builtin(global_invocation_id) id:vec3u) {
            values[id.x]=3u*id.x+7u;
        })");
    auto pipeline=dev.CreateComputePipeline(&desc);
    CHECK(pipeline && !state.errors);
    BindGroupEntry entry{.binding=0,.buffer=buffer};
    BindGroupDescriptor bg{.layout=pipeline.GetBindGroupLayout(0),.entryCount=1,.entries=&entry};
    auto enc=dev.CreateCommandEncoder();
    auto pass=enc.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0,dev.CreateBindGroup(&bg));
    pass.DispatchWorkgroups(count/32);
    pass.End();
    enc.CopyBufferToBuffer(buffer,0,readback,0,bytes);
    submit(queue,enc);
    CHECK(map(state,readback,bytes));
    auto data=static_cast<const uint32_t*>(readback.GetConstMappedRange());
    CHECK(data);
    bool ok=true;
    for(unsigned i=0;i<count;++i) if(data[i]!=3*i+7) ok=false;
    readback.Unmap();
    CHECK(ok);
    fputs("dawn WGSL compute PASS 256/256\n",stdout);
    return true;
}

struct Frame {
    float eye[2][4],rot[2][4],tan[2][4],anim[4],opts[4];
};
static_assert(sizeof(Frame)==128);

static bool prism_scene(DawnState& state,const Device& dev,const Queue& q) {
    prism::Quality setup;
    CHECK(prism::quality(setup,"","","",""));
    unsigned side=setup.width, inner=setup.inner;
    CHECK(side==1024 && inner==384);
    constexpr auto rgba=TextureFormat::RGBA8Unorm;
    auto shader=module(dev,prismShader);
    CHECK(shader && !state.errors);
    RenderPipeline pipelines[3];
    const char* names[]={"shade","bounceAt","resolve"};
    for(int i=0;i<3;++i) {
        printf("dawn compile %s\n",names[i]);
        ColorTargetState target{.format=rgba};
        FragmentState frag{.module=shader,.entryPoint=names[i],.targetCount=1,.targets=&target};
        RenderPipelineDescriptor desc{.vertex={.module=shader,.entryPoint=i==2?"warp":"vs"},.fragment=&frag};
        pipelines[i]=dev.CreateRenderPipeline(&desc);
        CHECK(pipelines[i] && !state.errors);
    }
    TextureDescriptor td{.usage=TextureUsage::RenderAttachment|TextureUsage::TextureBinding,
                         .size={inner,inner,2},.format=rgba};
    Texture image[]={dev.CreateTexture(&td),dev.CreateTexture(&td),{}};
    td.size={side,side,2};
    td.usage=TextureUsage::RenderAttachment|TextureUsage::CopySrc;
    image[2]=dev.CreateTexture(&td);
    SamplerDescriptor sampling{.magFilter=FilterMode::Linear,.minFilter=FilterMode::Linear};
    auto sampler=dev.CreateSampler(&sampling);
    TextureView view[3][2];
    Buffer uniform[2];
    BindGroup group[3][2];
    for(unsigned eye=0;eye<2;++eye) {
        BufferDescriptor data{.usage=BufferUsage::Uniform|BufferUsage::CopyDst,.size=sizeof(Frame)};
        uniform[eye]=dev.CreateBuffer(&data);
        for(int i=0;i<3;++i) {
            TextureViewDescriptor layer{.dimension=TextureViewDimension::e2D,.baseArrayLayer=eye,.arrayLayerCount=1};
            view[i][eye]=image[i].CreateView(&layer);
            BindGroupEntry entries[3]={{.binding=0,.buffer=uniform[eye]},
                                       {.binding=1},{.binding=2,.sampler=sampler}};
            if(i) entries[1].textureView=image[i-1].CreateView();
            BindGroupDescriptor bg{.layout=pipelines[i].GetBindGroupLayout(0),
                                   .entryCount=i?3u:1u,.entries=entries};
            group[i][eye]=dev.CreateBindGroup(&bg);
        }
    }
    CHECK(!state.errors);
    size_t pixels=side*side, bytes=pixels*8;
    BufferDescriptor cpu{.usage=BufferUsage::MapRead|BufferUsage::CopyDst,.size=bytes};
    auto readback=dev.CreateBuffer(&cpu);
    uint32_t first[2]={};
    for(int frame=0; frame<3; ++frame) {
        float t=frame==1 ? 1.f : 0.f;
        Frame f={{{-.03175f,0,0,0},{.03175f,0,0,0}},{{0,0,0,1},{0,0,0,1}},
            {{-1,1,-1,1},{-1,1,-1,1}}, {cosf(.66f*t),sinf(.66f*t),cosf(.95f*t),sinf(.95f*t)},
            {float(inner)/side,float(inner)/side,setup.center,0}};
        auto enc=dev.CreateCommandEncoder();
        for(unsigned eye=0;eye<2;++eye) {
            f.opts[3]=float(eye);
            q.WriteBuffer(uniform[eye],0,&f,sizeof(f));
        }
        for(int i=0;i<3;++i) for(unsigned eye=0;eye<2;++eye) {
            RenderPassColorAttachment color{.view=view[i][eye],.loadOp=LoadOp::Clear,.storeOp=StoreOp::Store};
            RenderPassDescriptor d{.colorAttachmentCount=1,.colorAttachments=&color};
            auto pass=enc.BeginRenderPass(&d);
            pass.SetPipeline(pipelines[i]);
            pass.SetBindGroup(0,group[i][eye]);
            pass.Draw(3,1,0,i==2?0:eye);
            pass.End();
        }
        TexelCopyTextureInfo src{.texture=image[2]};
        TexelCopyBufferInfo dst{.layout={.bytesPerRow=side*4,.rowsPerImage=side},.buffer=readback};
        enc.CopyTextureToBuffer(&src,&dst,&td.size);
        submit(q,enc);
        CHECK(map(state,readback,bytes));
        auto data=static_cast<const uint32_t*>(readback.GetConstMappedRange());
        CHECK(data);
        uint32_t hash[2]={2166136261u,2166136261u};
        unsigned changed=0, opaque[2]={},lit[2]={};
        for(size_t p=0;p<pixels;++p) {
            changed+=data[p]!=data[p+pixels];
            for(unsigned eye=0;eye<2;++eye) {
                uint32_t v=data[p+pixels*eye];
                hash[eye]=(hash[eye]^v)*16777619u;
                opaque[eye]+=(v>>24)==255;
                lit[eye]+=(v&0xffffff)!=0;
            }
        }
        readback.Unmap();
        printf("dawn frame=%d hashes=%08x/%08x eye_diff=%u opaque=%u/%u lit=%u/%u\n",
               frame,hash[0],hash[1],changed,opaque[0],opaque[1],lit[0],lit[1]);
        CHECK(changed>pixels/1000 && hash[0]!=hash[1]);
        for(unsigned eye=0;eye<2;++eye) {
            CHECK(opaque[eye]==pixels && lit[eye]>pixels/2);
            if(!frame) first[eye]=hash[eye];
            else CHECK((hash[eye]==first[eye])==(frame==2));
        }
    }
    CHECK(!state.errors);
    puts("dawn Prism WGSL PASS two draws per pass 384 to 1024");
    return true;
}

static bool run() {
    DawnState s;
    bool ok=s.start(WGPUBackendType_Vulkan,nullptr);
    if(ok) {
        const Device dev(s.device);
        const Queue queue(s.queue);
        ok=compute(s,dev,queue) && prism_scene(s,dev,queue);
    }
    s.stop();
    return ok && !s.errors;
}

int main() {
    setbuf(stdout,nullptr); setbuf(stderr,nullptr);
    puts("dawn begin Vulkan");
    bool ok=run();
    printf("dawn end %s\n",ok?"PASS":"FAIL");
    return ok?0:1;
}
