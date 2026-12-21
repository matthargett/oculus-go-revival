from pathlib import Path
import hashlib,os,sys,subprocess
scene=Path(os.environ['REPO'])/'openxr'
root=scene/'runtime'
hx=Path(os.environ['HYPERXR'])
if hashlib.sha256((hx/'src/runtime.cpp').read_bytes()).hexdigest()!='000092268b35e00ea14bf16b469bf56f5e1f76b0bfa4615c9288a516baea315f':
    raise SystemExit('Unexpected HyperXR runtime source')
vk=bool(int(os.environ.get('USE_VK','0')))
imu=os.environ.get('USE_IMU')=='1'
subprocess.run([sys.executable,'-B',root/'hyperxr.py',hx/'src/runtime.cpp','build/runtime_go.cpp'],check=True)
def save(name,s): Path(name).write_text(s)
def inject(s,first,end,new):
    a=s.index(first); b=s.index(end,a); return s[:a]+new+s[b:]
p=Path('build/runtime_go.cpp')
ordered=os.environ.get('PACIFIC_ORDERED')=='1'
limit=16 if ordered else 1
s=p.read_text().replace('constexpr int MAX_LAYERS = 16;', f'constexpr int MAX_LAYERS = {limit};')
if ordered:
    s=s.replace('    const bool ordered = info->layerCount', '    bool ordered = info->layerCount')
    # The direct warp path uses a two-dimensional image view. Route array
    # submissions through the ordered pass after validation of both eyes.
    s=s.replace('            if (located && ordered) {', """            if (located &&
                (views[0].swapchain->arraySize>1 || views[1].swapchain->arraySize>1))ordered=true;
            if (located && ordered) {""")
    if os.environ.get('PACIFIC_DIRECT_GL')=='1':
        # Also route opaque GLES through the same shape and FOV check.
        marker='    bool ordered = info->layerCount > 1 ||'
        if s.count(marker)!=1:
            raise SystemExit('unexpected layer routing')
        s=s.replace(marker,'    bool ordered = (s->gfx && !s->gfx->vulkan && info->layerCount==1) || info->layerCount > 1 ||')
    if 'constexpr int MAX_LAYERS = 16;' not in s:
        raise SystemExit('unexpected upstream layer limit')
s=s.replace('p->trackingProperties.orientationTracking = XR_TRUE;', 'p->trackingProperties.orientationTracking = XR_FALSE;')
s=s.replace('XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;', 'XR_VIEW_STATE_POSITION_VALID_BIT;')
s=inject(s,'    // orientation is tracked; position comes','    return XR_SUCCESS;', '''    loc->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
''')
s=s.replace('all[4] = {XR_REFERENCE_SPACE_TYPE_VIEW, XR_REFERENCE_SPACE_TYPE_LOCAL, XR_REFERENCE_SPACE_TYPE_STAGE,','all[3] = {XR_REFERENCE_SPACE_TYPE_VIEW, XR_REFERENCE_SPACE_TYPE_LOCAL,')
s=s.replace('uint32_t n = floor ? 4 : 3;', 'uint32_t n = floor ? 3 : 2;')
s=s.replace('case XR_REFERENCE_SPACE_TYPE_LOCAL: case XR_REFERENCE_SPACE_TYPE_STAGE: break;', 'case XR_REFERENCE_SPACE_TYPE_LOCAL: break;')
s=s.replace(' && t != XR_REFERENCE_SPACE_TYPE_STAGE && t != XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR)', ' && t != XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR)')
if imu:
    s='bool pacificMotionTracked();\nbool pacificMotionSupported();\n'+s
    s=s.replace('p->trackingProperties.orientationTracking = XR_FALSE;',
                'p->trackingProperties.orientationTracking = pacificMotionSupported()?XR_TRUE:XR_FALSE;')
    s=s.replace('XR_VIEW_STATE_POSITION_VALID_BIT;',
                'XR_VIEW_STATE_POSITION_VALID_BIT;\n    if (base->type != XR_REFERENCE_SPACE_TYPE_VIEW && pacificMotionTracked()) state->viewStateFlags |= XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;')
    s=s.replace('loc->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;',
                """loc->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    if (((sp->type == XR_REFERENCE_SPACE_TYPE_VIEW) != (base->type == XR_REFERENCE_SPACE_TYPE_VIEW)) &&
        pacificMotionTracked()) loc->locationFlags |= XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;""")
    if s.count('pacificMotionTracked()')!=3 or s.count('pacificMotionSupported()')!=2:
        raise SystemExit('unexpected HyperXR orientation paths')
if os.environ.get('PACIFIC_WARP')=='1':
    s=inject(s,'    float aspect = ', '    return {-h, h, v, -v};','').replace(
        '    return {-h, h, v, -v};','    return {-v, v, v, -v};')
    s=s.replace('if (s->state != XR_SESSION_STATE_STOPPING) return XR_ERROR_SESSION_NOT_STOPPING;',
                'if (s->state != XR_SESSION_STATE_STOPPING) return XR_ERROR_SESSION_NOT_STOPPING;\n    warp::stop();')
    # An optional headroom test at a fixed, slightly faster submission
    # cadence. The warp worker always follows the requested display rate.
    hz=int(os.environ.get('PACIFIC_APP_HZ','36'))
    if not 36 <= hz <= 45:
        raise SystemExit('PACIFIC_APP_HZ must be 36..45')
    period=f'int64_t period = {round(1e9/hz)};'
    s=s.replace('int64_t period = periodNs(s->instance);',period)
    s='#include "pacific-grid.h"\n'+s
    waits="""    if (s->lastWaitNs) sleepUntil(s->lastWaitNs + period - 1000000);
    int64_t now = hxp::nowNs();
    s->lastWaitNs = now;
    // app render (~1 period) + composite and scan-out (~1 period)
    XrTime predicted = now + 2 * period;"""
    if s.count(waits)!=1:
        raise SystemExit('unexpected HyperXR wait path')
    s=s.replace(waits, """    // A faster stress producer must not inherit the 2:1 limit.
    const bool grid = period == 27777778 && pacific_grid::active(s->instance->cfg.refreshHz);
    if (grid) {
#if PACIFIC_GL_SCAN
        if (s->gfx && !s->gfx->vulkan) {
            period = pacific_grid::scan;
            if (!s->lastWaitNs) LOG("XR_GL_SCAN period_ns=%lld", (long long)period);
            pacific_grid::sleepTo(pacific_grid::glProducer(hxp::nowNs(), s->lastWaitNs));
        } else
#endif
        {
            period = pacific_grid::app;
            pacific_grid::sleepTo(pacific_grid::producer(hxp::nowNs(), s->lastWaitNs));
        }
    } else if (s->lastWaitNs) sleepUntil(s->lastWaitNs + period);
    int64_t now = hxp::nowNs();
    s->lastWaitNs = !grid && s->lastWaitNs && now-s->lastWaitNs<period*2 ? s->lastWaitNs + period : now;
    XrTime predicted = now + period + (grid ? pacific_grid::scan : periodNs(s->instance));""")
    if s.count('warp::stop();')!=1 or 'return {-v, v, v, -v};' not in s or s.count(period)!=1:
        raise SystemExit('unexpected HyperXR warp paths')
def once(source,old,new):
    if source.count(old)!=1:
        raise SystemExit('unexpected session state path: '+old)
    return source.replace(old,new)

s='#include "session-sync.h"\n'+s
# Advertise rectangle limits per view separately from the largest
# swapchain. Both recommended views must fit side-by-side for packed
# stereo. Chromium sizes its swapchain from the per-view maxima.
if ordered:
    # Combined image limit, independent of stereo viewport scaling.
    s=once(s,'p->graphicsProperties.maxSwapchainImageWidth = go_vk::maxExtent();',
        'p->graphicsProperties.maxSwapchainImageWidth = PacificLayerWidth;')
s=once(s,'views[i].maxImageRectWidth = go_vk::maxExtent();',
    'views[i].maxImageRectWidth = go_vk::maxExtent() / 2;')
s='#include "enum-errors.h"\n'+s
for field,count in (('vct',3),('info->viewConfigurationType',1),('bi->primaryViewConfigurationType',1)):
    old=field+' != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO) return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;'
    if s.count(old)!=count:
        raise SystemExit('unexpected view type checks for '+field)
    version='asInstance(h)->apiVersion' if field=='vct' else 's->instance->apiVersion'
    s=s.replace(old,field+' != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO) return pacific::viewType('+field+', '+version+');')
s=once(s,"""    switch (ci->referenceSpaceType) {
        case XR_REFERENCE_SPACE_TYPE_VIEW: case XR_REFERENCE_SPACE_TYPE_LOCAL: break;
        case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR: if (floor) break; return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;
        default: return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;
    }""", """    XrResult typeResult = pacific::spaceType(ci->referenceSpaceType, floor);
    if (XR_FAILED(typeResult)) return typeResult;""")
s=once(s,"""    if (t != XR_REFERENCE_SPACE_TYPE_VIEW && t != XR_REFERENCE_SPACE_TYPE_LOCAL && t != XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR)
        return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;""", """    bool floor = s->instance->extLocalFloor || XR_VERSION_MINOR(s->instance->apiVersion) >= 1;
    XrResult typeResult = pacific::spaceType(t, floor);
    if (XR_FAILED(typeResult)) return typeResult;""")
s=once(s,'uint64_t frameCount;', 'uint64_t frameCount;\n    PacificSessionSync sync;')
s=once(s,"""    s->frameCount = 0;
    setState(s, XR_SESSION_STATE_SYNCHRONIZED);""", """    s->frameCount = 0;
    s->sync.begin();""")
s=once(s,"""    // After the first synchronized frame the session becomes visible and focused.
    if (s->state == XR_SESSION_STATE_SYNCHRONIZED && s->frameCount > 0 && !s->exitRequested) {
        setState(s, XR_SESSION_STATE_VISIBLE);
        setState(s, XR_SESSION_STATE_FOCUSED);
    }""", "")
# Requested exit is allowed before any successful frame. Preserve the
# ordered path through SYNCHRONIZED even during startup.
s=once(s,'    s->exitRequested = true;', """    s->exitRequested = true;
    if (s->state == XR_SESSION_STATE_READY) setState(s, XR_SESSION_STATE_SYNCHRONIZED);""")
key_test = os.environ.get('PACIFIC_KEY_TEST')=='1'
if key_test:
    # Bind only the real right-select signal supplied by RuntimeSurface.
    # Do not run the upstream phone controller pose or haptic emulation.
    s=once(s, '    if (h < 0) return SRC_NONE;\n    if (strcmp(rest, "/output/haptic")',
        '    if (h != 1 || !simple || strcmp(rest, "/input/select/click")) return SRC_NONE;\n    if (strcmp(rest, "/output/haptic")')
    s=once(s, 'st->interactionProfile = handOf(p, nullptr) >= 0',
        'st->interactionProfile = handOf(p, nullptr) == 1')
curved_enabled = os.environ.get('PACIFIC_CURVED') == '1'
if curved_enabled:
    if not ordered:
        raise SystemExit('Curved layers require PACIFIC_ORDERED=1')
    import curved
    s=curved.runtime(s)
fixed_rate=os.environ.get('PACIFIC_FIXED_DISPLAY_RATE')=='1'
def add_rate(source, anchor):
    return once(source, anchor, anchor+'\n    {XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME, XR_FB_display_refresh_rate_SPEC_VERSION},')
if fixed_rate:
    s=add_rate(s,'const ExtDesc kExtensions[] = {')
save(p,s)
s=(root/'adapter.cpp').read_text().replace('#include "../subrect.h"','#include "bounds.h"')
s=s.replace('Pacific XR (HyperXR)','Pacific XR 14 (untracked display test)')
s=s.replace('Oculus Go (pacific)','Oculus Go (untracked seated display)')
if imu:
    s=s.replace('untracked display test','BMI055 diagnostic')
    s=s.replace('untracked seated display','seated IMU diagnostic')
s=inject(s,'    XrTime previous = s->lastPredicted;', 'XRAPI_ATTR XrResult XRAPI_CALL goEndFrame', '''    return WaitFrame(h, info, state);
}

''')
if ordered:
    s=s.replace('if (sub.imageArrayIndex) return XR_ERROR_VALIDATION_FAILURE;',
                'if (sub.imageArrayIndex>=sc->arraySize) return XR_ERROR_VALIDATION_FAILURE;')
    s=s.replace('        if (!l) return XR_ERROR_LAYER_INVALID;', '''        if (!l) return XR_ERROR_LAYER_INVALID;
        constexpr XrCompositionLayerFlags known = XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT |
            XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT | XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        if (l->layerFlags & ~known) return XR_ERROR_VALIDATION_FAILURE;''')
else:
    s=inject(s,'        } else if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD)', '        } else return XR_ERROR_LAYER_INVALID;', '')
    s=s.replace('            auto *p = reinterpret_cast<const XrCompositionLayerProjection *>(l);','''            if (l->layerFlags) return XR_ERROR_FEATURE_UNSUPPORTED;
            auto *p = reinterpret_cast<const XrCompositionLayerProjection *>(l);''')
if not vk:
    s=inject(s,'    {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME,','    {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,','')
if os.environ.get('PACIFIC_WARP_SPLIT')=='1':
    header='XRAPI_ATTR XrResult XRAPI_CALL goGetInstanceProcAddr('
    lookup='    if (r == XR_ERROR_FUNCTION_UNSUPPORTED) return lookupVK(h, name, fn);'
    if s.count(header)!=1 or s.count(lookup)!=1:
        raise SystemExit('unexpected function dispatch')
    s=s.replace(header,"""static XRAPI_ATTR XrResult XRAPI_CALL goYieldWarpPACIFIC(XrSession h) {
    Session *s=asSession(h);
    if(!s)return XR_ERROR_HANDLE_INVALID;
    if(!s->running)return XR_ERROR_SESSION_NOT_RUNNING;
    if(!s->frameBegun || !s->gfx || !s->gfx->vulkan)return XR_ERROR_CALL_ORDER_INVALID;
    return warp::yieldQueue(s->gfx);
}

"""+header)
    s=s.replace(lookup,"""    if (r == XR_ERROR_FUNCTION_UNSUPPORTED && h && name && fn && !strcmp(name,"xrYieldWarpPACIFIC")) {
        *fn=reinterpret_cast<PFN_xrVoidFunction>(goYieldWarpPACIFIC);
        return XR_SUCCESS;
    }
"""+lookup)
s=once(s,'    if (s && !s->exitRequested && !pacificSyncSurface()) {', """    const bool surface = s && !s->exitRequested && pacificSyncSurface();
    if (s) s->sync.poll(s, surface, setState);
    if (s && !s->exitRequested && !surface) {""")
s=once(s,'    if (XR_SUCCEEDED(r) && pacificSubmitFailed()) return XR_ERROR_RUNTIME_FAILURE;',
       """    if (XR_SUCCEEDED(r) && pacificSubmitFailed()) return XR_ERROR_RUNTIME_FAILURE;
    if (XR_SUCCEEDED(r)) asSession(h)->sync.complete();""")
if key_test:
    s='bool pacificEnableKeyTest();\n'+s
    s=once(s, '        s->profile = s->handProfile = XR_NULL_PATH;', """        s->profile = s->handProfile = XR_NULL_PATH;
        XrPath simple = XR_NULL_PATH;
        if (XR_SUCCEEDED(stringToPath(s->instance,"/interaction_profiles/khr/simple_controller",&simple))) {
            for (int i=0;i<s->instance->bindingCount;++i) {
                const auto &b=s->instance->bindings[i];
                auto *path=pathString(s->instance,b.path);
                if (b.profile==simple && path && !strcmp(path,"/user/hand/right/input/select/click") &&
                    isLive(b.action,MAGIC_ACTION) && actionAttachedTo(s,static_cast<Action *>(b.action))) {
                    if (pacificEnableKeyTest()) s->profile=simple;
                    break;
                }
            }
        }""")
if fixed_rate:
    s=add_rate(s,'constexpr ExtDesc enabled[] = {')
    gipa='XRAPI_ATTR XrResult XRAPI_CALL goGetInstanceProcAddr('
    s=once(s,gipa,'#include "display-rate.h"\n'+gipa)
    fallback='    if (r == XR_ERROR_FUNCTION_UNSUPPORTED) return lookupVK(h, name, fn);'
    s=once(s,fallback,'    if (r == XR_ERROR_FUNCTION_UNSUPPORTED && h && name && fn && rateEntry(h,name,fn)) return XR_SUCCESS;\n'+fallback)
save('adapter.cpp',curved.adapter(s) if curved_enabled else s)
s=(scene/'subrect.h').read_text()
save('bounds.h',s[:s.index('// The Go compositor')].replace('#include <VrApi_Helpers.h>','')+'}\n')
s=(root/'layers.h').read_text().replace('#include <VrApi_Types.h>', f'constexpr int ovrMaxLayerCount={limit};')
if ordered:
    s+='''
#define PACIFIC_ORDERED 1
constexpr int PacificCube=3;
constexpr unsigned PacificLayerWidth=4096;

'''
if os.environ.get('PACIFIC_DIRECT_GL')=='1':
    s+='#define PACIFIC_DIRECT_GL 1\n'
if key_test:
    s+='#define PACIFIC_KEY_TEST 1\n'
save('layers.h',s)
# A client may target Vulkan 1.0 on the Pacific 1.1 driver. The compositor
# only needs 1.0 core commands and Android surface/swapchain extensions.
s=(root/'vk_entries.h').read_text()
s=inject(s,'    p->minApiVersionSupported =','    asInstance(h)->gfxRequirementsQueried', '''    p->minApiVersionSupported = XR_MAKE_VERSION(1, 0, 0);
    p->maxApiVersionSupported = XR_MAKE_VERSION(1, 1, 0);
''')
s=inject(s,'    if (go_vk::path == go_vk::Path::Shared', '    VkInstanceCreateInfo ci', '''    // Never mix a private HAL with platform WSI objects.
    if (create != (PFN_vkCreateInstance)go_vk::get(nullptr,"vkCreateInstance"))
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
''')
s=inject(s,'    if (go_vk::instance && go_vk::instance != inst)', '    auto enumerate =', '''    // Legacy Vulkan clients own and may replace their VkInstance between
    // sessions. The old handle need no longer be alive. Never retarget a
    // live compositor or a runtime-created Vulkan2 instance here.
    if (go_vk::instance && go_vk::instance != inst) {
        auto *owner=asInstance(h);
        if (owner->session || !extEnabled(owner,XR_KHR_VULKAN_ENABLE_EXTENSION_NAME) ||
            extEnabled(owner,XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME))
            return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    }
''')
s=s.replace('    go_vk::instance = inst;', '    if (props.apiVersion<VK_API_VERSION_1_1) return XR_ERROR_GRAPHICS_DEVICE_INVALID;\n    go_vk::instance = inst;')
save('vk_entries.h',s)
if vk:
    import struct
    tool=Path(os.environ["SHADER_TOOLS"])
    with open('build/present.h','w') as f:
        for stage in ['vert','frag']:
            spv=Path('build/present.'+stage+'.spv')
            subprocess.run([tool/'glslc','--target-env=vulkan1.0','-O','present.'+stage,'-o',spv],check=True)
            subprocess.run([tool/'spirv-val','--target-env','vulkan1.0',spv],check=True)
            words=[hex(x[0]) for x in struct.iter_unpack('<I',spv.read_bytes())]
            print('constexpr uint32_t '+stage+'[]={'+','.join(words)+'};',file=f)
# Optional, result-only tracing for private guest startup tests. Only
# include the bounded public call list. Never log names, paths or handles.
if os.environ.get('PACIFIC_STARTUP_TRACE')=='1':
    import re
    for filename,names in (
        ('build/runtime_go.cpp', ('CreateSession','CreateReferenceSpace','CreateSwapchain',
            'EnumerateSwapchainFormats','EnumerateSwapchainImages','EnumerateReferenceSpaces',
            'CreateActionSpace','SuggestInteractionProfileBindings','AttachSessionActionSets',
            'GetCurrentInteractionProfile','BeginSession','BeginFrame','WaitFrame','EndFrame',
            'SyncActions','LocateViews','GetViewConfigurationProperties','StringToPath')),
        ('adapter.cpp', ('goEndFrame','goPollEvent','goAttachSessionActionSets',
            'goEnumerateViewConfigurationViews'))):
        src=Path(filename).read_text()
        for name in names:
            prefix='XRAPI_ATTR XrResult XRAPI_CALL '+name+'('
            if src.count(prefix)!=1:
                raise SystemExit('unexpected function count for '+name)
            start=src.index('{',src.index(prefix))+1
            end=src.index('\n}',start)
            inner=src[start:end]
            extra=''
            if name=='CreateSwapchain':
                extra='''    if(ci) LOG("XR_START swap width=%u height=%u layers=%u samples=%u format=%lld flags=%llu usage=%llu",
        ci->width,ci->height,ci->arraySize,ci->sampleCount,(long long)ci->format,
        (unsigned long long)ci->createFlags,(unsigned long long)ci->usageFlags);
'''
            if name=='CreateReferenceSpace':
                extra='    if(ci) LOG("XR_START reference=%d",(int)ci->referenceSpaceType);\n'
            src=src[:start]+'''
'''+extra+'''    const auto code = [&]() -> XrResult {'''+inner+'''
    }();
    static unsigned seen;
    if (__atomic_fetch_add(&seen,1u,__ATOMIC_RELAXED)<5 || XR_FAILED(code))
        LOG("XR_START '''+name+''' result=%d",(int)code);
    return code;'''+src[end:]
        save(filename,src)
if os.environ.get('PACIFIC_LAYER_TRACE')=='1':
    s=once(p.read_text(), '    PacificSessionSync sync;', '''    PacificSessionSync sync;
    PacificLayerTrace layerTrace;''')
    save(p,'#include "layer-trace.h"\n'+s)
    s=once(Path('adapter.cpp').read_text(),
        '    if (XR_SUCCEEDED(r)) asSession(h)->sync.complete();',
        '''    if (XR_SUCCEEDED(r)) {
        asSession(h)->sync.complete();
        asSession(h)->layerTrace.submitted(info);
    }''')
    save('adapter.cpp',s)
