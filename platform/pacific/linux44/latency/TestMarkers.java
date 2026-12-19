// SPDX-License-Identifier: GPL-2.0-only
public final class TestMarkers {
    static void check(boolean valid) { if(!valid) throw new AssertionError(); }
    public static void main(String[] args) {
        short[] ref=Markers.make(), input=new short[ref.length+8192];
        for(int i=0;i<ref.length;i++) input[8192+i]=(short)(ref[i]/8);
        for(int id=0;id<Markers.N;id++) for(int ch=0;ch<2;ch++)
            check(Markers.locate(ref,id,ch,input,input.length/2)==Markers.start(id)+4096);
        int src=2*(Markers.start(0)+4096);
        for(int i=0;i<Markers.LENGTH;i++) input[src+2*i]=input[src+2*i+1];
        check(Markers.locate(ref,0,0,input,input.length/2)==-1);
        System.arraycopy(input,src,input,src+500,2*Markers.LENGTH);
        check(Markers.locate(ref,0,1,input,input.length/2)==-2);
        check(Markers.locate(ref,1,1,new short[ref.length],ref.length/2)==-1);
        long[] sample=new long[32];
        for(int i=0;i<32;i++) sample[i]=32-i;
        check(Markers.percentile(sample,50)==16 && Markers.percentile(sample,95)==31 &&
              Markers.percentile(sample,100)==32);
        System.out.println("PASS stereo markers and rejection controls");
    }
}
