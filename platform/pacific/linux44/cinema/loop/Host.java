// SPDX-License-Identifier: GPL-2.0-only
import java.util.Random;
import java.io.DataInputStream;
import java.util.Arrays;
class Host {
    static final int OFFSET=85477, SAMPLES=2*48000*12;
    static void check(boolean p,String why){if(!p)throw new IllegalStateException(why);}
    static short[] load() throws Exception {
        short[] a=new short[SAMPLES];
        DataInputStream in=new DataInputStream(System.in);
        int n=0;
        while(true){
            int lo=in.read();if(lo<0)break;
            int hi=in.read();check(hi>=0,"odd byte count");
            a[OFFSET*2+n++]=(short)(lo+hi*256);
        }
        check(n>570000 && n<583000,"PCM length "+n);return a;
    }
    public static void main(String[] args) throws Exception {
        short[] a=load(),test=new short[SAMPLES];
        long[] times=new long[SAMPLES/2];
        int num=Reference.frames.length;
        check(Match.analyze(a,a.length/2,times,true)==num,"clean");
        for(int k=0;k<num;k++) {
            int off=Match.locate(Reference.patterns[k],a,a.length/2);
            check(off==OFFSET+Reference.frames[k],"alignment "+k);
        }
        Random noise=new Random(59999);
        for(int i=0;i<a.length;i++)test[i]=(short)Math.round(.05*a[i]+noise.nextDouble()-.5);
        check(Match.analyze(test,a.length/2,times,false)==num,"attenuated 26 dB with dither");
        for(int i=0;i<a.length;i++)test[i]=a[i^1];
        check(Match.analyze(test,a.length/2,times,false)==0,"swapped");
        for(int i=0;i<a.length;i++)test[i]=a[i&~1];
        check(Match.analyze(test,a.length/2,times,false)==0,"left duplicated");
        for(int i=0;i<a.length;i++)test[i]=a[i|1];
        check(Match.analyze(test,a.length/2,times,false)==0,"right duplicated");
        Arrays.fill(test,(short)0);
        check(Match.analyze(test,a.length/2,times,false)==0,"silence");
        Arrays.fill(a,(OFFSET+Reference.frames[5])*2,(OFFSET+Reference.frames[5]+Reference.N)*2,(short)0);
        check(Match.analyze(a,a.length/2,times,false)==num-1,"dropped patch");
        System.out.println("PASS full reference, attenuation, silence, duplicated channels, swapped channels and missing patch");
    }
}
