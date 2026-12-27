// SPDX-License-Identifier: Apache-2.0
// Shared helpers for the headless Vulkan driver tests: device set-up, small resources,
// and a harness that runs each case in a child process so a crash is a recorded result.
#pragma once
#include <vulkan/vulkan.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(x) do { VkResult r_=(x); if(r_!=VK_SUCCESS) fail("%s = %d at line %d",#x,(int)r_,__LINE__); } while(0)

static int g_out=-1;          // child's result pipe
[[noreturn]] static void finish(const char *text) {
    if(g_out>=0) { (void)!write(g_out,text,strlen(text)); }
    _exit(0);                 // no Vulkan teardown: a hang there would hide the result
}
[[noreturn]] static void fail(const char *fmt,...) {
    char b[512]="error "; va_list a; va_start(a,fmt); vsnprintf(b+6,sizeof b-6,fmt,a); va_end(a);
    finish(b);
}

// Fatal signal in the child: report signal, fault address, and the program counter as module+offset.
static void onSignal(int sig,siginfo_t *si,void *uc_) {
    auto *uc=static_cast<ucontext_t *>(uc_);
#if defined(__aarch64__)
    uintptr_t pc=uc->uc_mcontext.pc;
#elif defined(__x86_64__)
    uintptr_t pc=uc->uc_mcontext.gregs[REG_RIP];
#else
    uintptr_t pc=0;
#endif
    char mod[160]="?"; uintptr_t off=pc;
    int fd=open("/proc/self/maps",O_RDONLY);
    if(fd>=0) {
        static char buf[1<<17]; size_t n=0; ssize_t r;
        while(n<sizeof buf-1 && (r=read(fd,buf+n,sizeof buf-1-n))>0) n+=r;
        buf[n]=0; close(fd);
        for(char *l=buf;l && *l;) {
            char *e=strchr(l,'\n'); if(e)*e=0;
            unsigned long lo,hi,fo; char perm[8],path[160]="";
            if(sscanf(l,"%lx-%lx %7s %lx %*s %*s %159s",&lo,&hi,perm,&fo,path)>=4 && pc>=lo && pc<hi) {
                const char *s=strrchr(path,'/'); snprintf(mod,sizeof mod,"%s",s?s+1:path); off=pc-lo+fo; break;
            }
            l=e?e+1:nullptr;
        }
    }
    char b[400];
    snprintf(b,sizeof b,"signal %d addr=0x%" PRIxPTR " pc=%s+0x%" PRIxPTR,sig,(uintptr_t)si->si_addr,mod,off);
    finish(b);
}

// Run fn in a child. Returns its one-line result, or how the child died.
template<class F> static std::string runCase(F fn,int timeoutSeconds=30) {
    int p[2]; if(pipe(p)) return "error pipe";
    fflush(stdout);
    pid_t pid=fork();
    if(pid<0) return "error fork";
    if(pid==0) {
        close(p[0]); g_out=p[1];
        struct sigaction sa{}; sa.sa_sigaction=onSignal; sa.sa_flags=SA_SIGINFO|SA_RESETHAND;
        for(int s:{SIGSEGV,SIGBUS,SIGILL,SIGFPE,SIGABRT}) sigaction(s,&sa,nullptr);
        alarm(timeoutSeconds);
        std::string r=fn();
        finish(r.c_str());
    }
    close(p[1]);
    std::string out; char b[256]; ssize_t n;
    while((n=read(p[0],b,sizeof b))>0) out.append(b,n);
    close(p[0]);
    int st=0; waitpid(pid,&st,0);
    if(!out.empty()) return out;
    if(WIFSIGNALED(st)) return WTERMSIG(st)==SIGALRM ? "timeout" : "killed by signal "+std::to_string(WTERMSIG(st));
    return "exit "+std::to_string(WEXITSTATUS(st))+" without a result";
}

struct Ctx {
    VkInstance inst{}; VkPhysicalDevice gpu{}; VkDevice dev{}; VkQueue queue{}; uint32_t family=0;
    VkCommandPool pool{}; VkPhysicalDeviceMemoryProperties mem{}; VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceFeatures have{}; bool push=false, robust=false;
};

static bool hasExt(VkPhysicalDevice gpu,const char *name) {
    uint32_t n=0; vkEnumerateDeviceExtensionProperties(gpu,nullptr,&n,nullptr);
    std::vector<VkExtensionProperties> e(n); vkEnumerateDeviceExtensionProperties(gpu,nullptr,&n,e.data());
    for(auto &x:e) if(!strcmp(x.extensionName,name)) return true;
    return false;
}

// robust: enable robustBufferAccess. Other features are enabled only if present.
static void initCtx(Ctx &c,bool robust) {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion=VK_API_VERSION_1_1; app.pApplicationName="pacific-driver-tests";
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo=&app;
    CHECK(vkCreateInstance(&ici,nullptr,&c.inst));
    uint32_t n=0; vkEnumeratePhysicalDevices(c.inst,&n,nullptr);
    if(!n) fail("no physical device");
    std::vector<VkPhysicalDevice> g(n); vkEnumeratePhysicalDevices(c.inst,&n,g.data());
    const char *pick=getenv("VKT_DEVICE"); uint32_t idx=pick?atoi(pick):0; if(idx>=n) idx=0;
    c.gpu=g[idx];
    vkGetPhysicalDeviceProperties(c.gpu,&c.props);
    vkGetPhysicalDeviceMemoryProperties(c.gpu,&c.mem);
    vkGetPhysicalDeviceFeatures(c.gpu,&c.have);
    uint32_t qn=0; vkGetPhysicalDeviceQueueFamilyProperties(c.gpu,&qn,nullptr);
    std::vector<VkQueueFamilyProperties> q(qn); vkGetPhysicalDeviceQueueFamilyProperties(c.gpu,&qn,q.data());
    c.family=~0u;
    for(uint32_t i=0;i<qn;++i) if((q[i].queueFlags&(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))==(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT)) { c.family=i; break; }
    if(c.family==~0u) fail("no graphics+compute queue");
    float pr=1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueFamilyIndex=c.family; qi.queueCount=1; qi.pQueuePriorities=&pr;
    std::vector<const char *> ext;
    c.push=hasExt(c.gpu,VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    if(c.push) ext.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    VkPhysicalDeviceFeatures f{};
    c.robust=robust && c.have.robustBufferAccess;
    f.robustBufferAccess=c.robust;
    f.fragmentStoresAndAtomics=c.have.fragmentStoresAndAtomics;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.queueCreateInfoCount=1; di.pQueueCreateInfos=&qi;
    di.enabledExtensionCount=ext.size(); di.ppEnabledExtensionNames=ext.data(); di.pEnabledFeatures=&f;
    CHECK(vkCreateDevice(c.gpu,&di,nullptr,&c.dev));
    vkGetDeviceQueue(c.dev,c.family,0,&c.queue);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.queueFamilyIndex=c.family; pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    CHECK(vkCreateCommandPool(c.dev,&pi,nullptr,&c.pool));
}

static uint32_t memType(const Ctx &c,uint32_t bits,VkMemoryPropertyFlags want) {
    for(uint32_t i=0;i<c.mem.memoryTypeCount;++i) if((bits>>i&1) && (c.mem.memoryTypes[i].propertyFlags&want)==want) return i;
    fail("no memory type for flags 0x%x",want);
}
static const VkMemoryPropertyFlags HOST=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

struct Buf { VkBuffer b{}; VkDeviceMemory m{}; void *map=nullptr; VkDeviceSize size=0; };
static Buf makeBuf(const Ctx &c,VkDeviceSize size,VkBufferUsageFlags usage) {
    Buf o; o.size=size;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size=size; bi.usage=usage;
    CHECK(vkCreateBuffer(c.dev,&bi,nullptr,&o.b));
    VkMemoryRequirements r; vkGetBufferMemoryRequirements(c.dev,o.b,&r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize=r.size; ai.memoryTypeIndex=memType(c,r.memoryTypeBits,HOST);
    CHECK(vkAllocateMemory(c.dev,&ai,nullptr,&o.m));
    CHECK(vkBindBufferMemory(c.dev,o.b,o.m,0));
    CHECK(vkMapMemory(c.dev,o.m,0,VK_WHOLE_SIZE,0,&o.map));
    memset(o.map,0,size);
    return o;
}

struct Img { VkImage i{}; VkDeviceMemory m{}; VkImageView v{}; VkFormat fmt{}; uint32_t w=0,h=0,mips=1,layers=1; };
static Img makeImg(const Ctx &c,VkFormat fmt,uint32_t w,uint32_t h,VkImageUsageFlags usage,uint32_t mips=1,uint32_t layers=1) {
    Img o; o.fmt=fmt; o.w=w; o.h=h; o.mips=mips; o.layers=layers;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.imageType=VK_IMAGE_TYPE_2D; ii.format=fmt; ii.extent={w,h,1};
    ii.mipLevels=mips; ii.arrayLayers=layers; ii.samples=VK_SAMPLE_COUNT_1_BIT; ii.tiling=VK_IMAGE_TILING_OPTIMAL; ii.usage=usage;
    CHECK(vkCreateImage(c.dev,&ii,nullptr,&o.i));
    VkMemoryRequirements r; vkGetImageMemoryRequirements(c.dev,o.i,&r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize=r.size; ai.memoryTypeIndex=memType(c,r.memoryTypeBits,0);
    CHECK(vkAllocateMemory(c.dev,&ai,nullptr,&o.m));
    CHECK(vkBindImageMemory(c.dev,o.i,o.m,0));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vi.image=o.i; vi.viewType=layers>1?VK_IMAGE_VIEW_TYPE_2D_ARRAY:VK_IMAGE_VIEW_TYPE_2D; vi.format=fmt;
    vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,mips,0,layers};
    CHECK(vkCreateImageView(c.dev,&vi,nullptr,&o.v));
    return o;
}

static VkShaderModule shader(const Ctx &c,const uint32_t *code,size_t bytes) {
    VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; si.codeSize=bytes; si.pCode=code;
    VkShaderModule m; CHECK(vkCreateShaderModule(c.dev,&si,nullptr,&m)); return m;
}
#define SHADER(c,name) shader(c,name,sizeof name)

static VkCommandBuffer beginCmd(const Ctx &c) {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool=c.pool; ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount=1;
    VkCommandBuffer cb; CHECK(vkAllocateCommandBuffers(c.dev,&ai,&cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CHECK(vkBeginCommandBuffer(cb,&bi));
    return cb;
}
// Submit and wait. Returns the fence wait result so device loss is reported, not fatal.
static VkResult submitWait(const Ctx &c,VkCommandBuffer cb) {
    CHECK(vkEndCommandBuffer(cb));
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence f; CHECK(vkCreateFence(c.dev,&fi,nullptr,&f));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=1; si.pCommandBuffers=&cb;
    VkResult r=vkQueueSubmit(c.queue,1,&si,f);
    if(r!=VK_SUCCESS) return r;
    return vkWaitForFences(c.dev,1,&f,VK_TRUE,10000000000ull);
}

static void barrier(VkCommandBuffer cb,const Img &im,VkImageLayout from,VkImageLayout to) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.oldLayout=from; b.newLayout=to;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED; b.image=im.i;
    b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,im.mips,0,im.layers};
    b.srcAccessMask=0; b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
}

static VkSampler nearestSampler(const Ctx &c) {
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; si.magFilter=si.minFilter=VK_FILTER_NEAREST; si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; si.maxLod=VK_LOD_CLAMP_NONE;
    VkSampler s; CHECK(vkCreateSampler(c.dev,&si,nullptr,&s)); return s;
}

static std::string fmt(const char *f,...) {
    char b[1024]; va_list a; va_start(a,f); vsnprintf(b,sizeof b,f,a); va_end(a); return b;
}

static std::string deviceLine(bool robust) {
    return runCase([&]{ Ctx c; initCtx(c,robust);
        return fmt("device \"%s\" api %u.%u.%u driver 0x%x vendor 0x%x id 0x%x push_descriptor=%d robustBufferAccess=%d fragmentStores=%d maxUniformRange=%u maxStorageRange=%u",
            c.props.deviceName,VK_VERSION_MAJOR(c.props.apiVersion),VK_VERSION_MINOR(c.props.apiVersion),VK_VERSION_PATCH(c.props.apiVersion),
            c.props.driverVersion,c.props.vendorID,c.props.deviceID,c.push,c.have.robustBufferAccess,c.have.fragmentStoresAndAtomics,
            c.props.limits.maxUniformBufferRange,c.props.limits.maxStorageBufferRange); });
}
