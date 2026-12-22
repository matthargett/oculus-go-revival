// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace prism {
// On a failed acquire or wait, release only the eyes for which wait
// completed. OpenXR forbids releasing an acquired but unwaited image.
// The caller discards the frame and tears down the failed session.
class EyePair {
    const XrSwapchain* eyes;
    unsigned waited{};
public:
    uint32_t index[2]{};
    explicit EyePair(const XrSwapchain (&handles)[2]):eyes(handles){}
    EyePair(const EyePair&)=delete;
    EyePair& operator=(const EyePair&)=delete;
    bool next(){
        if(waited>=2)return false;
        auto eye=eyes[waited];
        auto rc=xrAcquireSwapchainImage(eye,nullptr,&index[waited]);
        if(XR_FAILED(rc)){ERR("DVK acquire failed %d",rc);return false;}
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout=XR_INFINITE_DURATION;
        rc=xrWaitSwapchainImage(eye,&wait);
        if(XR_FAILED(rc) || rc==XR_TIMEOUT_EXPIRED){ERR("DVK wait failed %d",rc);return false;}
        return index[waited++]<count;
    }
    bool release(){
        bool ok=true;
        for(unsigned i=0;i<waited;++i){
            auto rc=xrReleaseSwapchainImage(eyes[i],nullptr);
            if(XR_FAILED(rc)){ERR("DVK release failed %d",rc);ok=false;}
        }
        waited=0;
        return ok;
    }
    ~EyePair(){release();}
};
} // namespace prism
