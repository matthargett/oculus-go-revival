# SPDX-License-Identifier: GPL-2.0-only
"""Add timing to a temporary copy. Refuse drift in renderer and input code."""
import os,sys
from pathlib import Path
stage=Path(sys.argv[1])
app=stage/'Home.java'
s=app.read_text()

def replace(old,new):
    global s
    if old.endswith("\n"):
        old="\n"+old
        new="\n"+new
    if s.count(old)!=1:
        raise ValueError('unexpected Prism Home source near '+old.strip())
    s=s.replace(old,new)

replace('''    private static final int[] HUE={0xff86f3df,0xffffb88c,0xffbdb5ff,0xff92cdff};
''', '''    private static final int[] HUE={0xff86f3df,0xffffb88c,0xffbdb5ff,0xff92cdff};
    private static native long begin(Surface s);
    private static native void end(long id,int seq);
    private static native void closeProbe();
    private static final boolean timing;
    static {
        boolean enabled=false;
        try { System.loadLibrary("timing");enabled=true; }
        catch (UnsatisfiedLinkError error) {Log.w(TAG,"No JNI frame probe",error);}
        timing=enabled;
    }
    private static final class Input {
        final int id,key,device,source,tile;
        final long press,dispatch,uptime;
        Input(int id,KeyEvent e,long dispatch,int tile){
            this.id=id;this.key=e.getKeyCode();this.device=e.getDeviceId(); this.source=e.getSource();
            this.press=e.getEventTime();this.dispatch=dispatch;this.tile=tile;
            this.uptime=android.os.SystemClock.uptimeMillis();
        }
    }
    private int serial=0;
    private volatile Input latest;
    private Input consumed;
''')
replace('''        cancelHold();
''', '''        cancelHold();
        if(timing)view.queueEvent(()->closeProbe());
''')
replace('''    @Override public boolean dispatchKeyEvent(KeyEvent e){
''', '''    @Override public boolean dispatchKeyEvent(KeyEvent e){
        long dispatch=System.nanoTime();
''')
replace('''                if(down && e.getRepeatCount()==0) move(
''', '''                if(down && e.getRepeatCount()==0) {
                    selected=Menu.select(selected,available,
''')
replace('''                        k==KeyEvent.KEYCODE_DPAD_UP ? Menu.UP:Menu.DOWN);
''', '''                        k==KeyEvent.KEYCODE_DPAD_UP ? Menu.UP:Menu.DOWN);
                    message="";
                    Input i=new Input(++serial,e,dispatch,selected);
                    latest=i;
                    view.requestRender();
                    InputDevice dev=e.getDevice();
                    Log.i(TAG,"INPUT_KEY "+i.id+" "+i.key+" "+i.device+" "+i.source+" "+
                          (dev==null?-1:dev.getVendorId())+" "+(dev==null?-1:dev.getProductId())+" "+
                          i.tile+" "+i.press+" "+i.dispatch+" "+i.uptime);
                }
''')
replace('''    @Override public void onDrawFrame(GL10 unused){
''', '''    @Override public void onDrawFrame(GL10 unused){
        long draw=System.nanoTime();
        Input i=latest;
''')
replace('''        int tile=selected;
''', '''        int tile=selected;
        boolean changed=i!=null && i!=consumed && i.tile==tile;
        final long frame=timing?begin(view.getHolder().getSurface()):0;
''')
replace('''        Bitmap image=panel(tile,apps,status,fade,left,top,width,height);
''', '''        Bitmap image=panel(tile,apps,status,fade,left,top,width,height);
        long raster=System.nanoTime();
''')
replace('''        else GLUtils.texImage2D(GL_TEXTURE_2D,0,image,0);
''', '''        else GLUtils.texImage2D(GL_TEXTURE_2D,0,image,0);
        long upload=System.nanoTime();
''')
replace('''            for(int i=0;i<4;i++) glVertexAttribPointer(i,2,GL_FLOAT,false,32,1089*32*e+8*i);
''', '''            for(int j=0;j<4;j++) glVertexAttribPointer(j,2,GL_FLOAT,false,32,1089*32*e+8*j);
''')
replace('''            glDrawElements(GL_TRIANGLES,6144,GL_UNSIGNED_SHORT,0);
''', '''            glDrawElements(GL_TRIANGLES,6144,GL_UNSIGNED_SHORT,0);
        }
        if(changed){
            long drawn=System.nanoTime();
            consumed=i;
            Log.i(TAG,"INPUT_DRAW "+i.id+" "+frame+" "+tile+" "+draw+" "+raster+" "+upload+" "+drawn+
                  " "+w+" "+h);
            if(frame>0) view.postDelayed(()->view.queueEvent(()->end(frame,i.id)),145);
''')
if os.getenv('PRISM_FULL_REDRAW')=='1':
    replace('boolean crop=textureTile>=0','boolean crop=false && textureTile>=0')
app.write_text(s)
manifest=stage/'AndroidManifest.xml'
s=manifest.read_text()
replace('<application ','<application android:extractNativeLibs="true" ')
manifest.write_text(s)
