package org.chromium.components.webxr;

import android.app.Service;
import android.content.Intent;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLExt;
import android.opengl.EGLSurface;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Message;
import android.os.Messenger;
import android.os.Process;
import android.util.Log;
import android.view.Surface;

import static android.opengl.EGL14.*;
import static android.opengl.GLES30.*;

// A private process with its own EGL namespace. A Surface and per-frame
// view parameters cross Binder. Neither process knows the other's GL names.
public final class GpuProducer extends Service {
    static final boolean WEBGL = false;
    static final int OPEN = 1, FRAME = 2;
    private static final String TAG = "PacificTest";
    private final Messenger messages = new Messenger(new Handler(this::consume));
    private Surface target;
    private EGLDisplay display = EGL_NO_DISPLAY;
    private EGLSurface window = EGL_NO_SURFACE;
    private EGLContext context = EGL_NO_CONTEXT;
    private int width, height, program, bounds, rotation, origin, index, frames;

    @Override public IBinder onBind(Intent intent) {
        return messages.getBinder();
    }

    private boolean consume(Message message) {
        Bundle b = message.getData();
        try {
            if (message.what == OPEN) {
                release();
                open(b);
            } else if (message.what == FRAME && target != null) {
                draw(b.getFloatArray("views"), b.getLong("stamp"));
            }
        } catch (RuntimeException failure) {
            Log.e(TAG, "Producer failed", failure);
            release(); // consumer's bounded wait will abort this session
        }
        return true;
    }

    private static int shader(int kind, String source) {
        int result = glCreateShader(kind);
        glShaderSource(result, source);
        glCompileShader(result);
        int[] ok = new int[1];
        glGetShaderiv(result, GL_COMPILE_STATUS, ok, 0);
        if (ok[0] == 0) throw new IllegalStateException(glGetShaderInfoLog(result));
        return result;
    }

    private void open(Bundle b) {
        target = b.getParcelable("surface");
        width = b.getInt("width");
        height = b.getInt("height");
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        int[] attrs = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                       EGL_RENDERABLE_TYPE, EGLExt.EGL_OPENGL_ES3_BIT_KHR,
                       EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                       EGL_ALPHA_SIZE, 8, EGL_NONE};
        int[] n = new int[1];
        EGLConfig[] configs = new EGLConfig[1];
        if (!eglInitialize(display, n, 0, n, 0) ||
                !eglChooseConfig(display, attrs, 0, configs, 0, 1, n, 0) || n[0] == 0)
            throw new IllegalStateException("No window EGL config");
        context = eglCreateContext(display, configs[0], EGL_NO_CONTEXT,
                new int[] {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, 0);
        window = eglCreateWindowSurface(display, configs[0], target, new int[] {EGL_NONE}, 0);
        if (context == EGL_NO_CONTEXT || window == EGL_NO_SURFACE ||
                !eglMakeCurrent(display, window, window, context))
            throw new IllegalStateException("Producer EGL " + eglGetError());
        program = glCreateProgram();
        int vs = shader(GL_VERTEX_SHADER, b.getString("vertex"));
        int fs = shader(GL_FRAGMENT_SHADER, b.getString("fragment"));
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glDeleteShader(vs);
        glDeleteShader(fs);
        glLinkProgram(program);
        glGetProgramiv(program, GL_LINK_STATUS, n, 0);
        if (n[0] == 0) throw new IllegalStateException(glGetProgramInfoLog(program));
        glUseProgram(program);
        bounds = glGetUniformLocation(program, "bounds");
        rotation = glGetUniformLocation(program, "rotation");
        origin = glGetUniformLocation(program, "origin");
        index = glGetUniformLocation(program, "eye");
        frames = 0;
        Log.i(TAG, "Producer pid=" + Process.myPid() + " size=" + width + "x" + height);
    }

    private void draw(float[] data, long stamp) {
        glClear(GL_COLOR_BUFFER_BIT);
        for (int eye = 0; eye < 2; ++eye) {
            int i = 11 * eye;
            glViewport(eye * width / 2, 0, width / 2, height);
            glUniform4fv(bounds, 1, data, i);
            glUniform4fv(rotation, 1, data, i + 4);
            glUniform3fv(origin, 1, data, i + 8);
            glUniform1i(index, eye);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        if (glGetError() != GL_NO_ERROR ||
                !EGLExt.eglPresentationTimeANDROID(display, window, stamp) ||
                !eglSwapBuffers(display, window))
            throw new IllegalStateException("Producer swap failed");
        ++frames;
    }

    private void release() {
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (window != EGL_NO_SURFACE) eglDestroySurface(display, window);
            if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
            eglTerminate(display);
            display = EGL_NO_DISPLAY;
            window = EGL_NO_SURFACE;
            context = EGL_NO_CONTEXT;
        }
        if (target != null) {
            target.release();
            target = null;
            Log.i(TAG, "Producer swaps=" + frames);
        }
    }

    @Override public void onDestroy() {
        release();
        super.onDestroy();
    }
}
