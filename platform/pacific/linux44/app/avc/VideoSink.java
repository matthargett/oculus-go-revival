// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.originalmedia;

import android.graphics.SurfaceTexture;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.view.Surface;
import java.nio.ByteBuffer;
import java.io.IOException;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;
import static android.opengl.EGL14.*;
import static android.opengl.GLES11Ext.GL_TEXTURE_EXTERNAL_OES;
import static android.opengl.GLES30.*;

/** Latch decoder output and sample only a 32 x 16 grid. */
final class VideoSink implements AutoCloseable {
    private EGLDisplay display=EGL_NO_DISPLAY;
    private EGLContext context=EGL_NO_CONTEXT;
    private EGLSurface pbuffer=EGL_NO_SURFACE;
    private SurfaceTexture consumer;
    private final Semaphore pending=new Semaphore(0);
    private final ByteBuffer rgb=ByteBuffer.allocateDirect(32*16*4);
    private int matrix;
    Surface surface;
    long timestamp;

    private static void check(boolean condition,String label) {
        if (!condition) throw new IllegalStateException(label+" gl="+glGetError()+" egl="+eglGetError());
    }
    private static int shader(int type,String src) {
        int s=glCreateShader(type);
        glShaderSource(s,src);
        glCompileShader(s);
        int[] status=new int[1];
        glGetShaderiv(s,GL_COMPILE_STATUS,status,0);
        check(status[0]!=0,"compile "+glGetShaderInfoLog(s));
        return s;
    }
    void open(int width,int height) {
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        check(display!=EGL_NO_DISPLAY && eglInitialize(display,new int[2],0,new int[2],0),"initialize");
        EGLConfig[] cfg=new EGLConfig[1];
        int[] count=new int[1];
        int[] request={EGL_RENDERABLE_TYPE,0x40,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,
            EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
        check(eglChooseConfig(display,request,0,cfg,0,1,count,0) && count[0]==1,"config");
        context=eglCreateContext(display,cfg[0],EGL_NO_CONTEXT,
                                 new int[]{EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE},0);
        pbuffer=eglCreatePbufferSurface(display,cfg[0],new int[]{EGL_WIDTH,32,EGL_HEIGHT,16,EGL_NONE},0);
        check(context!=EGL_NO_CONTEXT && pbuffer!=EGL_NO_SURFACE &&
              eglMakeCurrent(display,pbuffer,pbuffer,context),"make current");
        int p=glCreateProgram();
        glAttachShader(p,shader(GL_VERTEX_SHADER,"#version 300 es\n"+
            "out vec2 uv; uniform mat4 tx; void main(){"+
            "vec2 q=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"+
            "gl_Position=vec4(q*2.0-1.0,0.0,1.0); uv=(tx*vec4(q,0.0,1.0)).xy;}"));
        glAttachShader(p,shader(GL_FRAGMENT_SHADER,"#version 300 es\n"+
            "#extension GL_OES_EGL_image_external_essl3 : require\n"+
            "precision mediump float; uniform samplerExternalOES frameTex; in vec2 uv;"+
            "out vec4 color;void main(){color=texture(frameTex,uv);}"));
        glLinkProgram(p);
        glGetProgramiv(p,GL_LINK_STATUS,count,0);
        check(count[0]!=0,"link "+glGetProgramInfoLog(p));
        glUseProgram(p);
        matrix=glGetUniformLocation(p,"tx");
        glUniform1i(glGetUniformLocation(p,"frameTex"),0);
        int[] tex=new int[1];
        glGenTextures(1,tex,0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES,tex[0]);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glViewport(0,0,32,16);
        check(glGetError()==GL_NO_ERROR,"setup");
        consumer=new SurfaceTexture(tex[0]);
        consumer.setDefaultBufferSize(width,height);
        consumer.setOnFrameAvailableListener(texture->pending.release());
        surface=new Surface(consumer);
    }
    String latch(String layout) throws Exception {
        if (!pending.tryAcquire(1000,TimeUnit.MILLISECONDS)) throw new IOException("frame callback timeout");
        consumer.updateTexImage();
        timestamp=consumer.getTimestamp();
        final float[] tx=new float[16];
        consumer.getTransformMatrix(tx);
        glUniformMatrix4fv(matrix,1,false,tx,0);
        glDrawArrays(GL_TRIANGLES,0,3);
        rgb.clear();
        glReadPixels(0,0,32,16,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
        check(glGetError()==GL_NO_ERROR,"readback");
        int[] hash={0x811c9dc5,0x811c9dc5};
        int min=255,max=0;
        for (int y=0; y<16; y++) for (int x=0; x<32; x++) {
            int side=layout.equals("SBS")?x/16:layout.equals("TB")?y/8:0;
            for(int c=0;c<3;c++) {
                int v=rgb.get(4*(32*y+x)+c)&255;
                hash[side]=(hash[side]^v)*16777619;
                min=Math.min(min,v);
                max=Math.max(max,v);
            }
        }
        return " surface_ns="+timestamp+" min="+min+" max="+max+" rgb0="+
                Integer.toHexString(hash[0])+(layout.equals("mono")?"":" rgb1="+Integer.toHexString(hash[1]));
    }
    public void close(){
        if(surface!=null)surface.release();
        if(consumer!=null)consumer.release();
        if(display!=EGL_NO_DISPLAY){
            eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(pbuffer!=EGL_NO_SURFACE)eglDestroySurface(display,pbuffer);
            if(context!=EGL_NO_CONTEXT)eglDestroyContext(display,context);
            eglReleaseThread();
            eglTerminate(display);
        }
    }
}
