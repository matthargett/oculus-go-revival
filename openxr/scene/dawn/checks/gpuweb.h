#pragma once
#include "checks.h"
#include "quickjs.h"
#include <string_view>
#include "quick-cts.h"

// Embedded QuickJS runs a closed set of pinned CTS source files. This is not
// an API for loading user JS or a substitute for a browser WebGPU binding.
struct GpuWeb {
    Fixture& f;
    std::vector<wgpu::Buffer> buffers;
    wgpu::CommandEncoder encoder;
    wgpu::CommandBuffer cmd;
    int baseline=0;
    struct Text {
        JSContext *ctx;
        const char *value;
        Text(JSContext *ctx, JSValueConst v):ctx(ctx),value(JS_ToCString(ctx,v)) {}
        ~Text(){ if(value) JS_FreeCString(ctx,value); }
    };
    JSValue call(JSContext* ctx,int argc,JSValueConst *argv) {
        CHECK(argc>=1);
        Text method(ctx,argv[0]);
        CHECK(method.value);
        std::string_view op(method.value);
        auto number=[&](int i) {
            int64_t n{};
            CHECK(i<argc && JS_IsNumber(argv[i]) && JS_ToInt64(ctx,&n,argv[i])==0 && n>=0 && n<=9007199254740991);
            return size_t(n);
        };
        auto buffer=[&](int i) {return buffers.at(number(i));};
        auto bytes=[&](int i,size_t& size) {
            CHECK(i<argc);
            auto *p=JS_GetArrayBuffer(ctx,&size,argv[i]);
            CHECK(p || (!size && !JS_HasException(ctx)));
            return p;
        };
        if(op=="reset"){
            buffers.clear();
            encoder=nullptr;
            cmd=nullptr;
            baseline=f.s.errors.load();
        } else if(op=="report"){
            CHECK(argc==2);
            Text text(ctx,argv[1]);
            CHECK(text.value);
            DAWNLOG("CTS %s",text.value);
        } else if(op=="check"){
            f.device.Tick();
            wgpuInstanceProcessEvents(f.s.instance);
            CHECK(f.s.errors.load()==baseline);
        } else if(op=="allocate") {
            CHECK(argc==4);
            size_t size=number(1);
            CHECK(size<=1048576);
            bool initialize=!JS_IsUndefined(argv[3]);
            wgpu::BufferDescriptor desc{.usage=wgpu::BufferUsage(number(2)),.size=size,.mappedAtCreation=initialize};
            auto b=f.device.CreateBuffer(&desc);
            if(initialize) {
                size_t n=0;
                auto data=bytes(3,n);
                CHECK(n==size);
                if(n){
                    auto dst=b.GetMappedRange();
                    CHECK(dst);
                    memcpy(dst,data,n);
                }
                b.Unmap();
            }
            buffers.push_back(b);
            return JS_NewInt64(ctx,buffers.size()-1);
        } else if(op=="destroy"){
            buffer(1).Destroy();
        } else if(op=="write"){
            size_t n=0;
            auto data=bytes(3,n);
            f.queue.WriteBuffer(buffer(1),number(2),data,n);
        } else if(op=="begin"){
            encoder=f.device.CreateCommandEncoder();
        } else if(op=="clear"){
            CHECK(encoder);
            encoder.ClearBuffer(buffer(1),number(2),number(3));
        } else if(op=="copy"){
            CHECK(encoder);
            encoder.CopyBufferToBuffer(buffer(1),number(2),buffer(3),number(4),number(5));
        } else if(op=="finish"){
            CHECK(encoder);
            cmd=encoder.Finish();
            encoder=nullptr;
        } else if(op=="submit"){
            CHECK(cmd);
            f.queue.Submit(1,&cmd);
            cmd=nullptr;
        } else if(op=="push"){
            f.device.PushErrorScope(wgpu::ErrorFilter::Validation);
        } else if(op=="pop"){
            f.expectValidation();
        } else if(op=="compare"){
            size_t n=0;
            auto ptr=bytes(2,n);
            auto b=buffer(1);
            CHECK(n==b.GetSize());
            if(n) f.expectBytes(b,0,ptr,n);
            else {
                auto out=f.CreateMapReadBuffer(0);
                auto enc=f.device.CreateCommandEncoder();
                enc.CopyBufferToBuffer(b,0,out,0,0);
                f.submit(enc);
                f.MapAsyncAndWait(out,wgpu::MapMode::Read,0,0);
                CHECK(out.GetConstMappedRange());
                out.Unmap();
            }
        } else throw std::runtime_error("unknown bridge method");
        return JS_UNDEFINED;
    }
    static JSValue bridge(JSContext* ctx,JSValueConst,int argc,JSValueConst *argv) {
        try {
            return static_cast<GpuWeb*>(JS_GetContextOpaque(ctx))->call(ctx,argc,argv);
        } catch(const std::exception& e) {
            return JS_ThrowInternalError(ctx,"%s",e.what());
        }
    }
    void run(){
        JSRuntime *runtime=JS_NewRuntime();
        if(!runtime){DAWNLOG("CTS failed to create runtime");return;}
        JS_SetMemoryLimit(runtime,24u<<20);
        JSContext *ctx=JS_NewContext(runtime);
        if(!ctx){JS_FreeRuntime(runtime);DAWNLOG("CTS failed to create context");return;}
        JS_SetContextOpaque(ctx,this);
        JSValue root=JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx,root,"go",JS_NewCFunction(ctx,bridge,"go",1));
        JSValue result=JS_Eval(ctx,ctsSource,sizeof(ctsSource)-1,"gpuweb.js",JS_EVAL_TYPE_GLOBAL);
        if(JS_IsException(result)){
            auto ex=JS_GetException(ctx);
            auto stack=JS_GetPropertyStr(ctx,ex,"stack");
            {
                Text why(ctx,ex),where(ctx,stack);
                DAWNLOG("CTS exception: %s %s",why.value,where.value);
            }
            JS_FreeValue(ctx,stack);
            JS_FreeValue(ctx,ex);
        }
        JS_FreeValue(ctx,result);
        JS_FreeValue(ctx,root);
        JS_FreeContext(ctx);
        JS_FreeRuntime(runtime);
    }
};
