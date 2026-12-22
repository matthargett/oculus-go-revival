// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;
import java.lang.reflect.*;
import java.nio.*;
import java.io.*;
public class StreamTest extends OutputStream {
   long video=-1,audio=-1; int frames=0,packets=0,peak=0; boolean sloths,compact;
   StreamTest(boolean s){sloths=s;}
   public void write(int c){throw new AssertionError();}
   public void write(byte[] bytes,int offset,int n){
       ByteBuffer b=ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
       int type=b.getInt(),size=b.getInt(); long pts=b.getLong();
       if(size+16!=n || pts<0)throw new AssertionError("bad packet");
       if(type==2){
          int w=compact?(sloths?1280:1080):(sloths?1536:1440),h=sloths?w/2:w;
          if(size!=w*h*3/2 || pts<=video)throw new AssertionError("size/pts "+size+" "+pts+" "+video);
          if(frames==0){
             int[] sum={0,0}; int[] hash={1,1};
             for(int y=0;y<h;y++)for(int x=0;x<w;x++){
                int index=sloths?(x>=w/2?1:0):(y>=h/2?1:0);
                int value=bytes[16+w*y+x]&255;
                sum[index]+=value;
                hash[index]=hash[index]*31+value;
             }
             System.out.printf("firstVideo=%d firstAudio=%d luma=%.2f/%.2f hash=%x/%x%n",pts,audio,
                     2.0*sum[0]/(w*h),2.0*sum[1]/(w*h),hash[0],hash[1]);
             if(hash[0]==hash[1]||Math.min(sum[0],sum[1])==0)throw new AssertionError("eye regions");
          }
          video=pts;frames++;
       }else if(type==1){
          if(size%4!=0||pts<=audio)throw new AssertionError("bad PCM");
          for(int i=0;i<size/2;i++)peak=Math.max(peak,Math.abs((int)b.getShort()));
          audio=pts;packets++;
       }else throw new AssertionError("error "+new String(bytes,16,size));
   }
   public static void main(String[] a)throws Exception{
       System.load(a[0]);
       Method m=SampleServer.class.getDeclaredMethod("stream",OutputStream.class,boolean.class,long.class,int.class,boolean.class,boolean.class,boolean.class);
       m.setAccessible(true);
       for(int mode=0;mode<4;++mode)for(boolean s:new boolean[]{false,true}){
            boolean reference=mode!=0;
            StreamTest out=new StreamTest(s);
            out.compact=mode==3;
            int rc=(int)m.invoke(new SampleServer(null),out,s,1200L,reference?4:3,reference,mode>=2,out.compact);
            System.out.printf("sloths=%s rc=%d video=%d audio=%d vp=%d ap=%d peak=%d%n",s,rc,out.frames,out.packets,out.video,out.audio,out.peak);
            if(rc!=out.frames||out.frames!=(reference&&!s?18:29)||out.packets!=57||out.peak<1)throw new AssertionError("too few frames");
       }
   }
}
