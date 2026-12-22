#pragma once
#include "room.h"
#include "menu.h"

using Mat = ovrMatrix4f;
static Mat operator*(const Mat &a, const Mat &b) { return ovrMatrix4f_Multiply(&a, &b); }
static Mat rotation(float pitch, float yaw) { return ovrMatrix4f_CreateRotation(pitch, yaw, 0); }

struct Renderer {
    // Width/height are also used by the Canvas art and by the plane projection.
    static constexpr int side = 1024, images = 16;
    GLuint textures[images]{}, program = 0, mesh = 0, depth = 0, fb[2][3]{};
    ovrTextureSwapChain *chain[2]{};
    GLint matrix, kind, progress;
    int vertexCount = 0;
    float lift[4]{};

    bool init(ovrJava &java, jclass activity) {
        const char *vs = R"(#version 300 es
            layout(location=0) in vec3 position;
            layout(location=1) in vec4 shade;
            uniform mat4 mvp;
            uniform highp int kind;
            out lowp vec4 color;
            out mediump vec2 uv;
            void main() {
                color = shade;
                uv = vec2(float(gl_VertexID & 1),float((gl_VertexID >> 1) & 1));
                vec2 corners = (uv - .5) * vec2(1,-1);
                gl_Position = mvp * vec4(kind == 0 ? position : vec3(corners,0),1);
            })";
        const char *fs = R"(#version 300 es
            precision mediump float;
            uniform sampler2D art;
            uniform highp int kind;
            uniform float progress;
            in lowp vec4 color;
            in mediump vec2 uv;
            out vec4 pixel;
            void main() {
                if (kind == 0) pixel = color;
                else if (kind == 1) pixel = texture(art,uv);
                else {
                    vec2 d = uv - .5;
                    float r = length(d);
                    float a = atan(d.x,-d.y)/6.2831853;
                    float arc = fract(a)<progress ? 1. : .25;
                    float ring = 1.-smoothstep(.04,.09,abs(r-.37));
                    float core = 1.-smoothstep(.12,.19,r);
                    pixel = mix(vec4(.02,.04,.07,.63),vec4(1),core);
                    pixel = mix(pixel,vec4(.45,1,.94,1),ring*arc);
                    pixel *= 1.-smoothstep(.39,.49,r);
                    if (kind == 3) {
                        float line = 1.-smoothstep(.026,.05,abs(r-.32));
                        pixel = mix(vec4(.01,.025,.045,.94),vec4(0.,1.,.91,1.),line);
                        pixel = mix(pixel,vec4(1.,.87,.25,1.),1.-smoothstep(.105,.14,r));
                        pixel *= 1.-smoothstep(.39,.43,r);
                    }
                }
            })";
        program = glCreateProgram();
        for (auto type : {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER}) {
            GLuint shader = glCreateShader(type);
            glShaderSource(shader, 1, type == GL_VERTEX_SHADER ? &vs : &fs, nullptr);
            glCompileShader(shader);
            glAttachShader(program, shader);
            glDeleteShader(shader);
        }
        glLinkProgram(program);
        GLint good;
        glGetProgramiv(program, GL_LINK_STATUS, &good);
        if (!good) {
            char reason[2048]{};
            glGetProgramInfoLog(program, sizeof(reason), nullptr, reason);
            LOGE("Launcher shader: %s", reason);
            return false;
        }
        matrix = glGetUniformLocation(program, "mvp");
        kind = glGetUniformLocation(program, "kind");
        progress = glGetUniformLocation(program, "progress");
        Room room;
        vertexCount = room.vertices.size();
        glGenBuffers(1, &mesh);
        glBindBuffer(GL_ARRAY_BUFFER, mesh);
        glBufferData(GL_ARRAY_BUFFER, vertexCount * sizeof(Room::Vertex), room.vertices.data(),
                     GL_STATIC_DRAW);
        auto paint = java.Env->GetMethodID(activity, "paint", "(IIILjava/nio/ByteBuffer;)V");
        glGenTextures(images, textures);
        for (int i = 0; i < images; ++i) {
            int w = i < 8 ? 448 : i == 8 ? 400 : 1152;
            int h = i < 8 ? 640 : 128;
            std::vector<unsigned char> pixels(w * h * 4);
            jobject buffer = java.Env->NewDirectByteBuffer(pixels.data(), pixels.size());
            java.Env->CallVoidMethod(java.ActivityObject, paint, i, w, h, buffer);
            java.Env->DeleteLocalRef(buffer);
            if (java.Env->ExceptionCheck()) {
                java.Env->ExceptionDescribe();
                java.Env->ExceptionClear();
                return false;
            }
            glBindTexture(GL_TEXTURE_2D, textures[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, side, side);
        for (int e = 0; e < 2; ++e) {
            chain[e] = vrapi_CreateTextureSwapChain3(VRAPI_TEXTURE_TYPE_2D, GL_RGBA8, side, side, 1, 3);
            if (!chain[e] || vrapi_GetTextureSwapChainLength(chain[e]) != 3)
                return false;
            glGenFramebuffers(3, fb[e]);
            for (int i = 0; i < 3; ++i) {
                GLuint handle = vrapi_GetTextureSwapChainHandle(chain[e], i);
                glBindTexture(GL_TEXTURE_2D, handle);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glBindFramebuffer(GL_FRAMEBUFFER, fb[e][i]);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, handle, 0);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                    return false;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        LOGI("Launcher room %d triangles", vertexCount / 3);
        return glGetError() == GL_NO_ERROR;
    }

    void destroy() {
        for (int e = 0; e < 2; ++e) {
            glDeleteFramebuffers(3, fb[e]);
            if (chain[e])
                vrapi_DestroyTextureSwapChain(chain[e]);
        }
        glDeleteRenderbuffers(1, &depth);
        glDeleteTextures(images, textures);
        glDeleteBuffers(1, &mesh);
        glDeleteProgram(program);
    }
    void transform(const Mat &mvp) {
        auto tr = ovrMatrix4f_Transpose(&mvp);
        glUniformMatrix4fv(matrix, 1, GL_FALSE, &tr.M[0][0]);
    }
    void plane(const Mat &view, int texture, float angle, float y, float w, float h) {
        transform(view * rotation(0, -angle) * ovrMatrix4f_CreateTranslation(0, y, -Menu::radius) *
                  ovrMatrix4f_CreateScale(w, h, 1));
        if (texture >= 0)
            glBindTexture(GL_TEXTURE_2D, textures[texture]);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    void render(ovrLayerProjection2 &layer, const ovrTracking2 &pose, int index, const Mat &world,
                const Mat &tilt, const Menu &menu, int hint, float dwell, bool sony) {
        layer.HeadPose = pose.HeadPose;
        for (int i = 0; i < menu.count; ++i)
            lift[i] += .2f * ((menu.selected == i ? 1.f : 0.f) - lift[i]);

        glUseProgram(program);
        glViewport(0, 0, side, side);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBindBuffer(GL_ARRAY_BUFFER, mesh);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Room::Vertex), nullptr);
        glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Room::Vertex),
                              (void *)sizeof(Room::Point));

        for (int e = 0; e < 2; ++e) {
            auto &eye = pose.Eye[e];
            layer.Textures[e].ColorSwapChain = chain[e];
            layer.Textures[e].SwapChainIndex = index;
            layer.Textures[e].TexCoordsFromTanAngles =
                ovrMatrix4f_TanAngleMatrixFromProjection(&eye.ProjectionMatrix);
            glBindFramebuffer(GL_FRAMEBUFFER, fb[e][index]);
            glClearColor(.04f, .06f, .12f, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glEnableVertexAttribArray(0);
            glEnableVertexAttribArray(1);
            Mat view = eye.ProjectionMatrix * eye.ViewMatrix * world;
            transform(view);
            glUniform1i(kind, 0);
            glDrawArrays(GL_TRIANGLES, 0, vertexCount);

            glDisableVertexAttribArray(0);
            glDisableVertexAttribArray(1);
            glDisable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glUniform1i(kind, 1);
            view = view * tilt;
            plane(view, 8, 0, .535f, .575f, .184f);
            for (int i = 0; i < menu.count; ++i) {
                float s = 1 + .04f * lift[i];
                plane(view, menu.entries[i] + (i == menu.selected ? 4 : 0), menu.angle(i),
                      menu.y + .017f * lift[i], menu.width * s, menu.height * s);
            }
            plane(view, hint, 0, menu.count ? -.686f : 0, 1.99f, .221f);
            if (menu.pointing && fabsf(menu.yaw) < .96f && fabsf(menu.elevation) < 1.2f) {
                glUniform1i(kind, sony ? 3 : 2);
                glUniform1f(progress, dwell);
                float size = sony ? .11f : .054f;
                plane(view, -1, menu.yaw, menu.elevation, size, size);
            }
            glDisable(GL_BLEND);
            GLenum discard = GL_DEPTH_ATTACHMENT;
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &discard);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glFlush();
    }
};
