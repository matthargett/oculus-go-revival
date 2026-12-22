// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.xr14.home;

import android.app.Activity;
import android.content.Intent;
import android.graphics.*;
import android.opengl.GLSurfaceView;
import android.opengl.GLUtils;
import android.os.Bundle;
import android.util.Log;
import android.view.*;
import java.io.*;
import java.nio.*;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;
import static android.opengl.GLES20.*;

public final class Home extends Activity implements GLSurfaceView.Renderer {
    private static final String TAG="PrismHome";
    private static final String[] PKG={"org.gorevival.xr14.vulkan","org.gorevival.xr14.gles",
                                     "org.gorevival.xr14.dawn","org.gorevival.cinema14"};
    private static final String[] LABEL={"Vulkan","OpenGL ES","Dawn","Cinema","On tracking loss"};
    private static final int[] HUE={0xff86f3df,0xffffb88c,0xffbdb5ff,0xff92cdff};
    private final Menu menu=new Menu();
    private GLSurfaceView view;
    private volatile int selected, available;
    private volatile String message="";
    private int held;
    private boolean opened;
    private final Runnable longPress=()->{
        if (held!=0 && hasWindowFocus()) {opened=true; launch();}
    };

    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        if(b!=null) menu.restore(b.getBoolean(Menu.EXTRA,false));
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        view=new GLSurfaceView(this);
        view.setEGLContextClientVersion(3);
        view.setRenderer(this);
        view.setRenderMode(GLSurfaceView.RENDERMODE_WHEN_DIRTY);
        setContentView(view);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if(focused) getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY|View.SYSTEM_UI_FLAG_FULLSCREEN|
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN|
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        else cancelHold();
    }
    private void cancelHold() {
        if(view!=null) view.removeCallbacks(longPress);
        held=0;
    }
    @Override protected void onSaveInstanceState(Bundle state){
        state.putBoolean(Menu.EXTRA,menu.fade());
        super.onSaveInstanceState(state);
    }
    @Override protected void onPause() {
        cancelHold();
        view.onPause();
        super.onPause();
    }
    @Override protected void onResume() {
        super.onResume();
        int mask=0;
        for(int i=0;i<4;i++) if(intent(i)!=null) mask|=1<<i;
        available=mask;
        selected=Menu.initial(selected,mask);
        message="";
        view.onResume();
        view.requestRender();
    }
    private Intent intent(int i){return getPackageManager().getLaunchIntentForPackage(PKG[i]);}
    private void launch(){
        if(menu.activate(selected)){
            Log.i(TAG,"Fade on loss="+menu.fade());
            message="";
            view.requestRender();
            return;
        }
        Intent target=intent(selected);
        if(target!=null){
            try{
                if(Menu.isPrism(selected)) target.putExtra(Menu.EXTRA,menu.fade());
                Log.i(TAG,"Opening "+PKG[selected]+" fade="+(Menu.isPrism(selected)&&menu.fade()));
                startActivity(target);
                return;
            } catch(RuntimeException e){Log.w(TAG,"Cannot open activity",e);}
        }
        message=LABEL[selected]+" unavailable";
        view.requestRender();
    }
    private void move(int delta){
        selected=Menu.select(selected,available,delta);
        message="";
        view.requestRender();
    }
    @Override public boolean dispatchKeyEvent(KeyEvent e){
        int k=e.getKeyCode();
        boolean down=e.getAction()==KeyEvent.ACTION_DOWN;
        if(k==KeyEvent.KEYCODE_VOLUME_DOWN || k==KeyEvent.KEYCODE_VOLUME_UP){
            if(down && e.getRepeatCount()==0){
                cancelHold();held=k;opened=false;
                view.postDelayed(longPress,600);
            } else if(!down && k==held){
                cancelHold();
                if(!opened && !e.isCanceled()) move(k==KeyEvent.KEYCODE_VOLUME_DOWN?Menu.NEXT:Menu.PREV);
            }
            return true;
        }
        switch(k){
            case KeyEvent.KEYCODE_DPAD_LEFT: case KeyEvent.KEYCODE_DPAD_RIGHT:
            case KeyEvent.KEYCODE_DPAD_UP: case KeyEvent.KEYCODE_DPAD_DOWN:
                if(down && e.getRepeatCount()==0) move(
                        k==KeyEvent.KEYCODE_DPAD_LEFT || k==KeyEvent.KEYCODE_DPAD_RIGHT ? Menu.COLUMN:
                        k==KeyEvent.KEYCODE_DPAD_UP ? Menu.UP:Menu.DOWN);
                return true;
            case KeyEvent.KEYCODE_ENTER: case KeyEvent.KEYCODE_DPAD_CENTER: case KeyEvent.KEYCODE_BUTTON_A:
                if(down && e.getRepeatCount()==0) launch();
                return true;
            default:return super.dispatchKeyEvent(e);
        }
    }

    private static void text(Canvas c,Paint p,String s,float x,float y,int size,int color,boolean bold){
        p.setStyle(Paint.Style.FILL);
        p.setTypeface(bold?Typeface.DEFAULT_BOLD:Typeface.DEFAULT);
        p.setTextSize(size);p.setColor(color);
        c.drawText(s,x,y,p);
    }
    private static void icon(Canvas c,Paint p,int i,float x,float y){
        c.save();c.translate(x,y);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(4);p.setStrokeCap(Paint.Cap.ROUND);p.setStrokeJoin(Paint.Join.ROUND);
        if(i==0){
            Path a=new Path();
            a.moveTo(0,-26);a.lineTo(24,-13);a.lineTo(24,13);a.lineTo(0,26);
            a.lineTo(-24,13);a.lineTo(-24,-13);a.close();
            a.moveTo(-24,-13);a.lineTo(0,0);a.lineTo(24,-13);a.moveTo(0,0);a.lineTo(0,26);
            c.drawPath(a,p);
        }else if(i==1){
            c.drawCircle(0,0,23,p);c.rotate(-35);
            c.drawOval(new RectF(-33,-8,33,8),p);
        }else if(i==2){
            c.drawArc(new RectF(-16,-16,16,16),180,180,false,p);
            for(int j=0;j<7;j++){
                float a=(float)Math.PI*j/6,xr=(float)Math.cos(a),yr=-(float)Math.sin(a);
                c.drawLine(23*xr,23*yr,30*xr,30*yr,p);
            }
            c.drawLine(-27,7,27,7,p);c.drawLine(-16,17,16,17,p);
        }else{
            c.drawRoundRect(new RectF(-29,-20,29,20),6,6,p);
            Path a=new Path();a.moveTo(-6,-10);a.lineTo(9,0);a.lineTo(-6,10);a.close();
            p.setStyle(Paint.Style.FILL);c.drawPath(a,p);
        }
        c.restore();
    }
    // Last image in the single GL texture. Only the GL thread owns this.
    private int textureTile=-1,textureApps;
    private boolean textureFade;
    private String textureMessage="";
    private Bitmap panel(int active,int present,String status,boolean fade,int left,int top,int width,int height){
        Bitmap b=Bitmap.createBitmap(width,height,Bitmap.Config.ARGB_8888);
        Canvas c=new Canvas(b);
        c.translate(-left,-top);
        Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setShader(new RadialGradient(570,660,770,0xff223d58,0xff070c19,Shader.TileMode.CLAMP));
        c.drawRect(0,0,1280,1440,p);p.setShader(null);
        // Canvas clips pixels but still processes off-screen text and paths.
        // Keep the same panel coordinates and skip the untouched sections.
        if(top+height>844){
            p.setStrokeWidth(2);p.setColor(0x242f889c);
            for(int i=-15;i<=15;i++) c.drawLine(640+i*51,846,640+i*220,1440,p);
            for(int i=0;i<13;i++) c.drawLine(0,846+i*i*5,1280,846+i*i*5,p);
        }
        if(top<432){
            text(c,p,"Prism",224,429,75,0xfff5f9ff,true);
            p.setColor(0xff193e47);c.drawRoundRect(new RectF(784,365,1055,431),32,32,p);
            p.setColor(0xff86f3df);c.drawCircle(819,398,8,p);
            text(c,p,"Travel · 3DoF",842,409,30,0xffa4f4e2,true);
        }
        for(int i=0;i<4;i++){
            int x=225+(i%2)*424,y=470+(i/2)*168;
            // Pad the rounded 405 x 148 frame for the antialiased stroke.
            if(x-2>=left+width || x+407<=left || y-2>=top+height || y+150<=top)continue;
            boolean ok=(present&(1<<i))!=0,on=ok && active==i;
            int ink=on?0xff0b2530:ok?0xffeef8fd:0xff8394a9;
            RectF tile=new RectF(x,y,x+405,y+148);
            p.setColor(on?HUE[i]:0xff17263c);c.drawRoundRect(tile,29,29,p);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(2);
            p.setColor(on?0xb0ffffff:0x344d759a);c.drawRoundRect(tile,29,29,p);
            p.setColor(ok && !on?HUE[i]:ink);icon(c,p,i,x+63,y+74);
            text(c,p,LABEL[i],x+117,y+69,40,ink,true);
            text(c,p,!ok?"Not installed":on?"Open  ›":i==3?"Media player":"Prism demo",
                 x+118,y+109,27,on?0xff1b4956:0xffa2b4cc,false);
        }
        if(top+height<=804)return b;
        boolean editing=active==Menu.LOSS;
        int ink=editing?0xff0b2530:0xffeef8fd;
        p.setColor(editing?0xff86f3df:0xff17263c);
        c.drawRoundRect(new RectF(225,806,1054,910),26,26,p);
        text(c,p,LABEL[Menu.LOSS],262,870,34,ink,true);
        p.setTextAlign(Paint.Align.RIGHT);
        text(c,p,fade?"Fade to black  ⇄":"Hold view  ⇄",1014,870,34,
             editing?ink:0xff86f3df,true);
        p.setTextAlign(Paint.Align.CENTER);
        String action=editing?"change":"open";
        text(c,p,status.isEmpty()?"Volume ± to move   ·   Hold to "+action:status,640,976,34,
             status.isEmpty()?0xffe1ebf6:0xffffb88c,false);
        text(c,p,"D-pad to select   ·   Cross to "+action,640,1031,28,0xffa4b6c8,false);
        return b;
    }

    // Top-down Bitmap and Pacific tangent conventions. At a 90 degree FOV
    // the eye image spans tangent [-1,1]. A ~2.0 m panel at 63.5 mm IPD
    // needs 640*0.03175/2 source pixels of inward shift in each eye.
    private static final String VS="#version 300 es\n"+
        "layout(location=0)in vec2 pos;layout(location=1)in vec2 red;"+
        "layout(location=2)in vec2 green;layout(location=3)in vec2 blue;"+
        "uniform int turn;uniform float shift;out vec2 r,g,b;"+
        "void main(){vec2 p=turn!=0?vec2(1.-pos.y,1.-pos.x):vec2(pos.x,1.-pos.y);"+
        "gl_Position=vec4(2.*p-1.,0.,1.);vec2 o=vec2(.5+shift,.5);"+
        "r=o+.5*red;g=o+.5*green;b=o+.5*blue;}";
    private static final String FS="#version 300 es\nprecision highp float;\n"+
        "in vec2 r,g,b;uniform highp sampler2D tex;out vec4 color;"+
        "vec3 readAt(vec2 t){vec2 d=abs(t-.5);"+
        "return texture(tex,t).rgb*step(max(d.x,d.y),.5);}"+
        "void main(){color=vec4(readAt(r).r,readAt(g).g,readAt(b).b,1.);}";
    private int program,w,h;
    private static int shader(int type,String source){
        int s=glCreateShader(type);
        glShaderSource(s,source);glCompileShader(s);
        int[] ok={0};glGetShaderiv(s,GL_COMPILE_STATUS,ok,0);
        if(ok[0]!=GL_TRUE) throw new IllegalStateException(glGetShaderInfoLog(s));
        return s;
    }
    @Override public void onSurfaceCreated(GL10 unused,EGLConfig cfg){
        program=glCreateProgram();
        for(int type:new int[]{GL_VERTEX_SHADER,GL_FRAGMENT_SHADER}){
            int s=shader(type,type==GL_VERTEX_SHADER?VS:FS);
            glAttachShader(program,s);glDeleteShader(s);
        }
        glLinkProgram(program);
        int[] ok={0};glGetProgramiv(program,GL_LINK_STATUS,ok,0);
        if(ok[0]!=GL_TRUE) throw new IllegalStateException(glGetProgramInfoLog(program));
        glUseProgram(program);
        byte[] blob=new byte[2*1089*32];
        try(DataInputStream in=new DataInputStream(getAssets().open("grid"))){
            in.readFully(blob);
        }catch(IOException e){throw new IllegalStateException(e);}
        ByteBuffer vertices=ByteBuffer.allocateDirect(blob.length);
        vertices.put(blob).rewind();
        ShortBuffer indices=ByteBuffer.allocateDirect(6144*2).order(ByteOrder.nativeOrder()).asShortBuffer();
        for(int y=0;y<32;y++) for(int x=0;x<32;x++){
            int i=y*33+x;
            indices.put((short)i).put((short)(i+1)).put((short)(i+33));
            indices.put((short)(i+33)).put((short)(i+1)).put((short)(i+34));
        }
        indices.rewind();
        int[] buffers=new int[2];glGenBuffers(2,buffers,0);
        glBindBuffer(GL_ARRAY_BUFFER,buffers[0]);
        glBufferData(GL_ARRAY_BUFFER,blob.length,vertices,GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,6144*2,indices,GL_STATIC_DRAW);
        for(int i=0;i<4;i++) glEnableVertexAttribArray(i);
        textureTile=-1; // A recreated context has no previous pixels.
        int[] tex={0};glGenTextures(1,tex,0);glBindTexture(GL_TEXTURE_2D,tex[0]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glUniform1i(glGetUniformLocation(program,"tex"),0);
    }
    @Override public void onSurfaceChanged(GL10 unused,int width,int height){
        w=width;h=height;
        glUniform1i(glGetUniformLocation(program,"turn"),w<h?1:0);
        Log.i(TAG,"Stereo surface "+w+"x"+h);
    }
    @Override public void onDrawFrame(GL10 unused){
        int tile=selected;
        int apps=available;
        String status=message;
        boolean fade=menu.fade();
        // Redraw both changed tiles. Entering or leaving the tracking
        // setting also changes two lines of help below it. Keep that region
        // separate so a jump from row one does not repaint row two.
        boolean crop=textureTile>=0 && textureTile!=tile &&
                     textureApps==apps && textureFade==fade &&
                     status.isEmpty() && textureMessage.isEmpty();
        boolean setting=crop && (textureTile==Menu.LOSS || tile==Menu.LOSS);
        int appTile=tile==Menu.LOSS?textureTile:tile;
        int left=setting?216+424*(appTile%2):crop?216:0;
        int top=setting?462+168*(appTile/2):crop?462+168*(Math.min(textureTile,tile)/2):0;
        int width=setting?424:crop?848:1280;
        int height=setting?164:crop?(textureTile/2==tile/2?164:332):1440;
        // The bottom strip includes both centered action labels and spans
        // the full texture width so a font change cannot leave stale glyphs.
        Bitmap strip=setting?panel(tile,apps,status,fade,0,798,1280,264):null;
        Bitmap image=panel(tile,apps,status,fade,left,top,width,height);
        if(crop) GLUtils.texSubImage2D(GL_TEXTURE_2D,0,left,top,image);
        else GLUtils.texImage2D(GL_TEXTURE_2D,0,image,0);
        if(strip!=null){
            GLUtils.texSubImage2D(GL_TEXTURE_2D,0,0,798,strip);
            strip.recycle();
        }
        image.recycle();
        textureTile=tile;
        textureApps=apps;
        textureMessage=status;
        textureFade=fade;
        for(int e=0;e<2;e++){
            if(w<h) glViewport(0,e==0?h/2:0,w,h/2);
            else glViewport(e*w/2,0,w/2,h);
            glUniform1f(glGetUniformLocation(program,"shift"),(e==0?-1:1)*.03175f/4);
            for(int i=0;i<4;i++) glVertexAttribPointer(i,2,GL_FLOAT,false,32,1089*32*e+8*i);
            glDrawElements(GL_TRIANGLES,6144,GL_UNSIGNED_SHORT,0);
        }
        int error=glGetError();
        if(error!=GL_NO_ERROR) textureTile=-1;
        Log.i(TAG,"Rendered "+LABEL[tile]+" available="+apps+" GL="+error+" crop="+crop);
    }
}
