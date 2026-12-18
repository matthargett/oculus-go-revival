// SPDX-License-Identifier: GPL-2.0-only
import java.util.Random;
public final class TestSignal {
    static void require(boolean good) { if(!good) throw new AssertionError(); }
    public static void main(String[] args) {
        short[] ref=Signal.stimulus(),data=new short[2*(Signal.RATE+4096)];
        Random r=new Random(42);
        for(int i=0;i<ref.length;i++) data[i+8192]=(short)(ref[i]/4+r.nextInt(50)-25);
        for(int m:Signal.START) require(Signal.find(ref,m,data,data.length/2)==m+4096);
        require(Signal.find(ref,Signal.START[0],new short[data.length],data.length/2)==-1);
        for(int i=0;i<data.length;i++) data[i]=(short)r.nextInt();
        require(Signal.find(ref,Signal.START[0],data,data.length/2)==-1);
    }
}
