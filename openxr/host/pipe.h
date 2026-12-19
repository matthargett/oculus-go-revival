// The XR thread samples one external texture. The service owns all
// framebuffer generation in another process.
struct FramePipe {
    JNIEnv *env;
    jobject java;
    jfloatArray transform, eyeData;
    jmethodID latch, closeJava;
    GLuint texture, shader;
    GLint matrix;
    int width, height;
    unsigned latched;

    bool failed() {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionDescribe();
        env->ExceptionClear();
        return true;
    }

    bool open(JNIEnv *jni, int w, int h) {
        env = jni;
        width = w;
        height = h;
        const char* vertexSource = R"(#version 300 es
uniform mat4 matrix;
out vec2 uv;
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    uv = (matrix * vec4(pos, 0.0, 1.0)).xy;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
})";
        const char* pixelSource = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision highp float;
uniform highp samplerExternalOES src;
in vec2 uv;
out vec4 color;
void main() { color = texture(src, uv); })";
        shader = glCreateProgram();
        if (!attach(shader, GL_VERTEX_SHADER, vertexSource) ||
            !attach(shader, GL_FRAGMENT_SHADER, pixelSource)) return false;
        glLinkProgram(shader);
        GLint linked = 0;
        glGetProgramiv(shader, GL_LINK_STATUS, &linked);
        if (!linked) return false;
        matrix = glGetUniformLocation(shader, "matrix");
        glActiveTexture(GL_TEXTURE0);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        jclass cls = env->FindClass("org/chromium/components/webxr/FramePipe");
        if (failed() || !cls) return false;
        jmethodID init = env->GetMethodID(cls, "<init>", "(IIILjava/lang/String;Ljava/lang/String;)V");
        if (failed() || !init) return false;
        latch = env->GetMethodID(cls, "latch", "([F[F)Z");
        if (failed() || !latch) return false;
        closeJava = env->GetMethodID(cls, "close", "()V");
        if (failed() || !closeJava) return false;
        // All JNI calls occur within the same render() native call.
        transform = env->NewFloatArray(16);
        if (failed() || !transform) return false;
        eyeData = env->NewFloatArray(22);
        if (failed() || !eyeData) return false;
        auto vs = env->NewStringUTF(vertex);
        if (failed() || !vs) return false;
        auto fs = env->NewStringUTF(fragment);
        if (failed() || !fs) return false;
        java = env->NewObject(cls, init, jint(texture), jint(w), jint(h), vs, fs);
        if (failed() || !java) return false;
        LOG("SurfaceTexture producer %dx%d", width, height);
        return glGetError() == GL_NO_ERROR;
    }

    // Verify asymmetric markers in the acquired image before it is released.
    // These few samples deliberately synchronize the GPU for a correctness
    // test. They are not part of normal presentation or a performance run.
    bool markers() {
        GLubyte rgba[2][4]{};
        for (int eye = 0; eye < 2; ++eye)
            glReadPixels(width * (1 + 2*eye) / 4, height * 69 / 100,
                         1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba[eye]);
        LOG("Stereo sample %u left=%u,%u,%u right=%u,%u,%u", latched,
            rgba[0][0],rgba[0][1],rgba[0][2],rgba[1][0],rgba[1][1],rgba[1][2]);
        return rgba[0][0] > 215 && rgba[0][1] < 85 && rgba[0][2] < 60 &&
               rgba[1][0] < 60 && rgba[1][1] > 215 && rgba[1][2] < 130;
    }

    bool copy(GLuint fbo, const XrView* views) {
        for (int eye = 0; eye < 2; ++eye) {
            const auto& view = views[eye];
            const auto& a = view.fov;
            const auto& q = view.pose.orientation;
            const auto& p = view.pose.position;
            const float data[] = {tanf(a.angleLeft), tanf(a.angleDown),
                                  tanf(a.angleRight), tanf(a.angleUp),
                                  q.x, q.y, q.z, q.w, p.x, p.y, p.z};
            env->SetFloatArrayRegion(eyeData, 11 * eye, 11, data);
            if (failed()) return false;
        }
        glActiveTexture(GL_TEXTURE0);
        jfloatArray request = eyeData;
        do {
            bool received = env->CallBooleanMethod(java, latch, transform, request);
            if (failed() || !received) return false;
            float m[16];
            env->GetFloatArrayRegion(transform, 0, 16, m);
            if (failed()) return false;
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glViewport(0, 0, width, height);
            glUseProgram(shader);
            glUniformMatrix4fv(matrix, 1, GL_FALSE, m);
            glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
            glDrawArrays(GL_TRIANGLES, 0, 3);
#ifdef PACIFIC_WEBGL
            // The virtual display chooses the buffer timestamp. Decode
            // the JS sequence from both eyes to reject blank or stale
            // frames without sending a second pose to the page.
            GLubyte label[2][4]{};
            bool fresh = true;
            for (int i = 0; i < 2; ++i) {
                glReadPixels(i*width/2 + width/32, height/16, 1, 1,
                             GL_RGBA, GL_UNSIGNED_BYTE, label[i]);
                for (int j = 0; j < 3; ++j) {
                    int v = (((latched + 1) >> (4*j)) & 15) * 17;
                    int diff = int(label[i][j]) - v;
                    if (diff < -5 || diff > 5) fresh = false;
                }
            }
            if (!fresh) {
                if (request && !latched)
                    LOG("Waiting for WebGL sequence 1, got %u,%u,%u",
                        label[0][0],label[0][1],label[0][2]);
                request = nullptr;
                continue;
            }
#endif
            if (!latched) LOG("OES UV scale=%.2f,%.2f offset=%.2f,%.2f", m[0],m[5],m[12],m[13]);
            break;
        } while (true);
        ++latched;
        return (latched != 1 && latched != 300 && latched != 600) || markers();
    }

    void close() {
        if (java) {
            env->CallVoidMethod(java, closeJava);
            failed();
        }
        if (texture) glDeleteTextures(1, &texture);
        if (shader) glDeleteProgram(shader);
        LOG("SurfaceTexture frames latched=%u", latched);
        *this = {};
    }
};
static FramePipe pipeTest{};
