// SPDX-License-Identifier: GPL-2.0-only
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Surface;
import java.io.File;
import java.util.concurrent.TimeUnit;

public final class PrismMotion {
    static final int W=Pixels.W,H=Pixels.H;
    static final String NAME="Pacific-Prism-SF";
    private static Object call(Object o,String name,Class<?>[] argTypes,Object...args) throws Exception {
        return o.getClass().getMethod(name,argTypes).invoke(o,args);
    }
    private static Object call(Object o,String name) throws Exception {
        return call(o,name,new Class<?>[0]);
    }
    private static final String DIR="/data/local/tmp/motion/";

    private static File waitForInput(String id) throws Exception {
        File ppm=new File(DIR+id+".ppm");
        long deadline=SystemClock.elapsedRealtime()+40000;
        System.out.println("PRISM_SF waiting="+id);
        System.out.flush();
        while(!ppm.isFile()) {
            if(SystemClock.elapsedRealtime()>=deadline) throw new IllegalStateException("Timeout "+id);
            SystemClock.sleep(20);
        }
        if(!ppm.getPath().equals(ppm.getCanonicalPath()))
            throw new IllegalStateException("Indirect PPM");
        return ppm;
    }

    private static void capture(String id) throws Exception {
        File raw=new File(DIR+id+".raw");
        if(!raw.createNewFile()) throw new IllegalStateException("Capture already exists");
        Process proc=new ProcessBuilder("/system/bin/screencap",raw.getPath())
            .redirectOutput(new File("/dev/null")).redirectError(new File("/dev/null")).start();
        try {
            proc.getOutputStream().close();
            if(!proc.waitFor(6,TimeUnit.SECONDS)) throw new IllegalStateException("Capture timed out");
            System.out.println("PRISM_SF capture="+id+" rc="+proc.exitValue()+" bytes="+raw.length());
            if(proc.exitValue()!=0 || raw.length()!=16L+4L*W*H)
                throw new IllegalStateException("Capture failed or unexpected buffer");
        } finally {
            if(proc.isAlive()) proc.destroyForcibly();
        }
        if(!new File(DIR+id+".ok").createNewFile())
            throw new IllegalStateException("Acknowledgment already exists");
        System.out.println("PRISM_SF acknowledged="+id);
        System.out.flush();
    }

    public static void main(String[] args) throws Exception {
        if(args.length!=1 || android.os.Process.myUid()!=2000 ||
           !(args[0].equals("vulkan") || args[0].equals("gles") || args[0].equals("dawn-gles")))
            throw new IllegalArgumentException("Run as shell with vulkan, gles or dawn-gles");
        if(Looper.myLooper()==null) Looper.prepareMainLooper();
        String mode=args[0];
        for(int i=0;i<3;i++) {
            String path=DIR+mode+"-"+i;
            if(new File(path+".raw").exists() || new File(path+".ok").exists())
                throw new IllegalStateException("Stale capture or acknowledgment");
        }
        int[] pixels=new int[W*H];
        Bitmap bitmap=Bitmap.createBitmap(W,H,Bitmap.Config.ARGB_8888);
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
            for(int i=0;i<3;i++) {
                String id=mode+"-"+i;
                Pixels.read(waitForInput(id).getPath(),pixels);
                bitmap.setPixels(pixels,0,W,0,0,W,H);
                Canvas canvas=surface.lockCanvas(null);
                try {
                    if(canvas.getWidth()!=W || canvas.getHeight()!=H)
                        throw new IllegalStateException("Canvas "+canvas.getWidth()+"x"+canvas.getHeight());
                    canvas.drawBitmap(bitmap,null,new Rect(0,0,W,H),null);
                } finally { surface.unlockCanvasAndPost(canvas); }
                if(i==0) {
                    call(txn,"setLayerStack",new Class<?>[]{sc,int.class},layer,0);
                    call(txn,"setLayer",new Class<?>[]{sc,int.class},layer,1000000);
                    call(txn,"setPosition",new Class<?>[]{sc,float.class,float.class},layer,0f,0f);
                    call(txn,"show",new Class<?>[]{sc},layer);
                    call(txn,"apply");
                }
                System.out.println("PRISM_SF posted="+id+" BLAST 1440x2560 rotation=90 hold_ms=300");
                System.out.flush();
                SystemClock.sleep(300);
                capture(id);
            }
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
        System.out.println("PRISM_SF PASS captured=3 released="+mode);
    }
}
