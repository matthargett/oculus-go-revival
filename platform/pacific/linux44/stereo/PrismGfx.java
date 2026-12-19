// SPDX-License-Identifier: GPL-2.0-only
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Surface;
import android.system.Os;
import java.io.File;
import java.util.concurrent.TimeUnit;

public final class PrismGfx {
    static final int W=Pixels.W,H=Pixels.H;
    static final String NAME="Pacific-Prism-SF";
    private static Object call(Object o,String name,Class<?>[] argTypes,Object...args) throws Exception {
        return o.getClass().getMethod(name,argTypes).invoke(o,args);
    }
    private static Object call(Object o,String name) throws Exception {
        return call(o,name,new Class<?>[0]);
    }
    private static void capture(String mode) throws Exception {
        File raw=new File("/data/stereo/results/"+mode+".raw");
        if(!raw.createNewFile()) throw new IllegalStateException("Capture already exists");
        Process proc=new ProcessBuilder("/system/bin/screencap")
                .redirectOutput(raw).redirectError(new File("/dev/null")).start();
        try {
            proc.getOutputStream().close();
            if(!proc.waitFor(5,TimeUnit.SECONDS)) throw new IllegalStateException("Capture timed out");
            Os.chmod(raw.getPath(),0644);
            System.out.println("PRISM_SF capture="+mode+" rc="+proc.exitValue()+" bytes="+raw.length());
            if(proc.exitValue()!=0 || raw.length()!=16L+4L*W*H)
                throw new IllegalStateException("Capture failed or unexpected buffer");
        } finally {
            if(proc.isAlive()) proc.destroyForcibly();
        }
    }
    public static void main(String[] args) throws Exception {
        if(args.length!=0 || android.os.Process.myUid()!=1003)
            throw new IllegalArgumentException("Boot diagnostic requires uid graphics and no arguments");
        if(Looper.myLooper()==null) Looper.prepareMainLooper();
        show("vulkan","9e63edd9fa330bc10ea1ba85d79f5471baaad3642f516eeb9e964b72e7f01dfa");
        show("gles","e346c058557582b9f81d4aa904f8b143823651700543ad92f4c6a55b05c51af6");
        show("dawn-gles","6f9064fdc6d5e1e364cb8ea67e0c6d02546d360ca5d626a05f21982475b4010a");
        System.out.println("PRISM_SF captured=3");
    }
    private static void show(String mode,String sha) throws Exception {
        System.out.println("PRISM_SF begin="+mode);
        int[] pixels=Pixels.read("/data/stereo/"+mode+".ppm",sha);
        Bitmap bitmap=Bitmap.createBitmap(pixels,W,H,Bitmap.Config.ARGB_8888);
        Class<?> sc=Class.forName("android.view.SurfaceControl");
        Object builder=Class.forName("android.view.SurfaceControl$Builder").getConstructor().newInstance();
        Object txn=Class.forName("android.view.SurfaceControl$Transaction").getConstructor().newInstance();
        Object layer=null,queue=null;
        Surface surface=null;
        try {
            call(builder,"setName",new Class<?>[]{String.class},NAME);
            call(builder,"setBufferSize",new Class<?>[]{int.class,int.class},W,H);
            call(builder,"setFormat",new Class<?>[]{int.class},PixelFormat.RGBA_8888);
            call(builder,"setOpaque",new Class<?>[]{boolean.class},true);
            call(builder,"setHidden",new Class<?>[]{boolean.class},true);
            try { call(builder,"setBLASTLayer"); } catch(NoSuchMethodException ignored) {}
            layer=call(builder,"build");
            if(!((Boolean)call(layer,"isValid"))) throw new IllegalStateException("Invalid SurfaceControl");
            Class<?> bq=Class.forName("android.graphics.BLASTBufferQueue");
            queue=bq.getConstructor(String.class,sc,int.class,int.class,int.class)
                .newInstance(NAME,layer,W,H,PixelFormat.RGBA_8888);
            surface=(Surface)call(queue,"createSurface");
            if(surface==null || !surface.isValid()) throw new IllegalStateException("Invalid Surface");
            Canvas canvas=surface.lockCanvas(null);
            try {
                if(canvas.getWidth()!=W || canvas.getHeight()!=H)
                    throw new IllegalStateException("Canvas "+canvas.getWidth()+"x"+canvas.getHeight());
                canvas.drawBitmap(bitmap,null,new Rect(0,0,W,H),null);
            } finally { surface.unlockCanvasAndPost(canvas); }
            call(txn,"setLayerStack",new Class<?>[]{sc,int.class},layer,0);
            call(txn,"setLayer",new Class<?>[]{sc,int.class},layer,1000000);
            call(txn,"setPosition",new Class<?>[]{sc,float.class,float.class},layer,0f,0f);
            call(txn,"show",new Class<?>[]{sc},layer);
            call(txn,"apply");
            System.out.println("PRISM_SF posted="+mode+" BLAST 1440x2560 rotation=90 hold_ms=550");
            System.out.flush();
            SystemClock.sleep(550);
            capture(mode);
        } finally {
            try {
                if(layer!=null) {
                    call(txn,"hide",new Class<?>[]{sc},layer);
                    call(txn,"apply");
                }
            } finally {
                try {
                    if(surface!=null) surface.release();
                    if(queue!=null) call(queue,"destroy");
                } finally {
                    if(layer!=null) call(layer,"release");
                    call(txn,"close");
                    bitmap.recycle();
                }
            }
        }
        System.out.println("PRISM_SF released="+mode);
    }
}
