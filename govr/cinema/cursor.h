#pragma once

// Tiny static texture on its own head-locked layer. Pointing only updates
// the layer transform, not the menu bitmap or decoded video.
struct PadCursor {
    ovrTextureSwapChain *chain = nullptr;

    void create() {
        constexpr int n = 80;
        chain = vrapi_CreateTextureSwapChain3(VRAPI_TEXTURE_TYPE_2D, GL_RGBA8, n, n, 1, 1);
        if (!chain) { LOGE("Cinema cursor unavailable"); return; }
        std::vector<uint8_t> pixels(n * n * 4);
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                float r = hypotf(x + .5f - n/2, y + .5f - n/2) / n;
                auto p = &pixels[(y*n + x)*4];
                if (r < .13f) { p[0] = 255; p[1] = 222; p[2] = 64; p[3] = 255; }
                else if (fabsf(r - .32f) < .04f) { p[1] = 255; p[2] = 232; p[3] = 255; }
                else if (r < .42f) { p[0] = 3; p[1] = 6; p[2] = 11; p[3] = 230; }
            }
        }
        glBindTexture(GL_TEXTURE_2D, vrapi_GetTextureSwapChainHandle(chain, 0));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, n, n, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    ovrLayerCylinder2 layer(float x, float y) const {
        ScreenParams sp;
        sp.radius = 1.5f;
        sp.arcDeg = 3.2f;
        sp.pitchDeg = -6.f + std::clamp(y, -.125f, .125f) * 180 / VRAPI_PI;
        ovrTracking2 head{};
        head.HeadPose.Pose.Orientation.w = 1;
        for (auto &eye : head.Eye) eye.ViewMatrix = ovrMatrix4f_CreateIdentity();
        auto reticle = BuildScreenLayer(chain, 1, 1, sp, -std::clamp(x, -.38f, .38f), head);
        reticle.Header.Flags |= VRAPI_FRAME_LAYER_FLAG_FIXED_TO_VIEW;
        return reticle;
    }
};
