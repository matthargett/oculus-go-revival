#pragma once
#include "start.h"
#include <vector>
#include <cstdio>
#include <stdexcept>
#define CHECK(expr) do {if (!(expr)) throw std::runtime_error(#expr);} while(false)
#define ASSERT_EQ(a,b) CHECK((a)==(b))
#define ASSERT_NE(a,b) CHECK((a)!=(b))
#define EXPECT_EQ ASSERT_EQ
#define EXPECT_NE ASSERT_NE
#define EXPECT_BUFFER_U32_EQ(value,buf,off) do{uint32_t v_=(value); expectBytes(buf,off,&v_,4);}while(false)
#define EXPECT_BUFFER_U32_RANGE_EQ(values,buf,off,n) expectBytes(buf,off,values,4*(n))
#define ASSERT_DEVICE_ERROR(op) do{device.PushErrorScope(wgpu::ErrorFilter::Validation);op;expectValidation();}while(false)
#define DAWN_SUPPRESS_TEST_IF(cond) CHECK(!(cond))
#define DAWN_TEST_UNSUPPORTED_IF(cond) CHECK(!(cond))
#define TEST_P(group,name) void group##_##name()

// Adapter for pinned upstream Dawn native tests. No wire, capture or mock backend.
struct Fixture {
    DawnState& s;
    wgpu::Device device;
    wgpu::Queue queue;
    int passed=0, failed=0;
    explicit Fixture(DawnState &state):s(state),device(state.device),queue(state.queue){}
    bool IsCaptureReplayCheckingEnabled() const { return false; }
    bool HasToggleEnabled(const char *toggle) {
        for (const char *enabled: dawn::native::GetTogglesUsed(s.device))
            if (!strcmp(enabled,toggle)) return true;
        return false;
    }
    wgpu::Buffer makeBuffer(size_t size, wgpu::BufferUsage usage){
        wgpu::BufferDescriptor d{.usage=usage,.size=size};
        return device.CreateBuffer(&d);
    }
    wgpu::Buffer CreateMapReadBuffer(size_t size){
        return makeBuffer(size, wgpu::BufferUsage::MapRead|wgpu::BufferUsage::CopyDst);
    }
    wgpu::Buffer CreateMapWriteBuffer(size_t size){
        return makeBuffer(size, wgpu::BufferUsage::MapWrite|wgpu::BufferUsage::CopySrc);
    }
    void wait(bool& done) {
        for (int i=0;!done && i<5000;++i) {
            wgpuInstanceProcessEvents(s.instance);
            if (!done) usleep(1000);
        }
        CHECK(done);
    }
    void MapAsyncAndWait(const wgpu::Buffer& b, wgpu::MapMode mode, size_t offset, size_t size) {
        struct Map { bool done=false, ok=false; };
        auto result=std::make_shared<Map>();
        b.MapAsync(mode, offset, size, wgpu::CallbackMode::AllowProcessEvents,
            [result](wgpu::MapAsyncStatus status,wgpu::StringView){
                result->ok=status==wgpu::MapAsyncStatus::Success;
                result->done=true;
            });
        wait(result->done);
        CHECK(result->ok);
    }
    void expectValidation(){
        struct Validation { bool done=false, ok=false; };
        auto result=std::make_shared<Validation>();
        device.PopErrorScope(wgpu::CallbackMode::AllowProcessEvents,
            [result](wgpu::PopErrorScopeStatus status,wgpu::ErrorType type,wgpu::StringView){
                result->ok=status==wgpu::PopErrorScopeStatus::Success && type==wgpu::ErrorType::Validation;
                result->done=true;
            });
        wait(result->done);
        CHECK(result->ok);
    }
    void submit(wgpu::CommandEncoder enc) {
        auto cb=enc.Finish();
        queue.Submit(1,&cb);
    }
    void CheckMapping(const void *got,const void *expected,size_t size){
        CHECK(got && memcmp(got,expected,size)==0);
    }
    void expectBytes(const wgpu::Buffer& source,size_t at,const void *expected,size_t n){
        auto out=CreateMapReadBuffer(n);
        auto enc=device.CreateCommandEncoder();
        enc.CopyBufferToBuffer(source,at,out,0,n);
        submit(enc);
        MapAsyncAndWait(out,wgpu::MapMode::Read,0,n);
        CheckMapping(out.GetConstMappedRange(),expected,n);
        out.Unmap();
    }
    void UnmapBuffer(const wgpu::Buffer& b) { b.Unmap(); }
    #include "cts/cases.h"
    wgpu::ShaderModule module(const char* code) {
        wgpu::ShaderSourceWGSL source;
        source.code=code;
        wgpu::ShaderModuleDescriptor d{.nextInChain=&source};
        return device.CreateShaderModule(&d);
    }
    void compute() {
        uint32_t values[256];
        for (uint32_t i=0;i<256;++i) values[i]=3*i+7;
        auto buffer=makeBuffer(sizeof(values),wgpu::BufferUsage::CopySrc|wgpu::BufferUsage::Storage);
        wgpu::ComputePipelineDescriptor desc{};
        desc.compute.module=module(R"(
          @group(0) @binding(0) var<storage,read_write> values : array<u32>;
          @compute @workgroup_size(32) fn main(@builtin(global_invocation_id) id : vec3u) {
              values[id.x]=3u*id.x+7u;
          })");
        auto pipeline=device.CreateComputePipeline(&desc);
        wgpu::BindGroupEntry entry{.binding=0,.buffer=buffer};
        wgpu::BindGroupDescriptor bg{.layout=pipeline.GetBindGroupLayout(0),.entryCount=1,.entries=&entry};
        auto enc=device.CreateCommandEncoder();
        auto pass=enc.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0,device.CreateBindGroup(&bg));
        pass.DispatchWorkgroups(8);
        pass.End();
        submit(enc);
        expectBytes(buffer,0,values,sizeof(values));
    }
    void render(){
        auto shader=module(R"(
          @vertex fn vs(@builtin(vertex_index) id:u32)->@builtin(position) vec4f {
             return vec4f(vec2f(f32((id<<1u)&2u),f32(id&2u))*2.0-1.0,0.0,1.0);
          }
          @fragment fn fs()->@location(0) vec4f { return vec4f(1,0,1,1); }
        )");
        wgpu::TextureDescriptor td{.usage=wgpu::TextureUsage::RenderAttachment|wgpu::TextureUsage::CopySrc,
                                   .size={64,32,1}, .format=wgpu::TextureFormat::RGBA8Unorm};
        auto output=device.CreateTexture(&td);
        wgpu::ColorTargetState target{.format=td.format};
        wgpu::FragmentState frag{.module=shader,.targetCount=1,.targets=&target};
        wgpu::RenderPipelineDescriptor desc{.vertex={.module=shader},.fragment=&frag};
        auto pipeline=device.CreateRenderPipeline(&desc);
        auto enc=device.CreateCommandEncoder();
        wgpu::RenderPassColorAttachment color{.view=output.CreateView(),.loadOp=wgpu::LoadOp::Clear,.storeOp=wgpu::StoreOp::Store};
        wgpu::RenderPassDescriptor rp{.colorAttachmentCount=1,.colorAttachments=&color};
        auto pass=enc.BeginRenderPass(&rp);
        pass.SetPipeline(pipeline);
        pass.Draw(3);
        pass.End();
        auto readback=CreateMapReadBuffer(64*32*4);
        wgpu::TexelCopyTextureInfo src{.texture=output};
        wgpu::TexelCopyBufferInfo dst{.layout={.bytesPerRow=256},.buffer=readback};
        enc.CopyTextureToBuffer(&src,&dst,&td.size);
        submit(enc);
        MapAsyncAndWait(readback,wgpu::MapMode::Read,0,64*32*4);
        auto data=static_cast<const uint32_t*>(readback.GetConstMappedRange());
        CHECK(data);
        for(int i=0;i<64*32;++i) CHECK(data[i]==0xffff00ffu);
        readback.Unmap();
    }
    void run(const char* name, void (Fixture::*body)()){
        int before=s.errors.load();
        try {
            (this->*body)();
            device.Tick();
            wgpuInstanceProcessEvents(s.instance);
            CHECK(s.errors==before);
            ++passed;
            DAWNLOG("PASS %s",name);
        } catch(const std::exception& ex){
            ++failed;
            DAWNLOG("FAIL %s: %s",name,ex.what());
        }
    }
    void all(){
        #include "cts/runs.h"
        DAWNLOG("Upstream native test bodies: %d passed %d failed",passed,failed);
        run("Go.ComputeReadback", &Fixture::compute);
        run("Go.RenderReadback", &Fixture::render);
        DAWNLOG("Total: %d passed %d failed, GPU errors %d",passed,failed,s.errors.load());
    }
};
