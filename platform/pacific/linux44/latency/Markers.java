// SPDX-License-Identifier: GPL-2.0-only
import java.util.Arrays;

// Two four-second windows. Each channel has 32 independent markers per window.
final class Markers {
    static final int RATE=48000, WINDOW=4*RATE, COUNT=32, N=2*COUNT, LENGTH=127;
    static int start(int id) { return id/COUNT * WINDOW + RATE/2 + (id%COUNT)*RATE/10; }

    static short[] make() {
        short[] data=new short[2*(2*WINDOW + RATE)];
        int state=0x72abf081;
        for(int id=0;id<N;id++) for(int ch=0;ch<2;ch++) {
            int base=start(id);
            for(int i=0;i<LENGTH;i++) {
                state^=state<<13;
                state^=state>>>17;
                state^=state<<5;
                data[2*(base+i)+ch]=(short)(state<0 ? -2048 : 2048);
            }
        }
        return data;
    }

    // The policy keeps PCM16 and 48 kHz throughout. Find the 24-bit sign
    // prefix, verify the entire marker by normalized correlation and reject
    // repeated matches. A silent, swapped or unrelated channel must fail.
    static int locate(short[] ref,int id,int ch,short[] input,int frames) {
        int base=start(id), prefix=0, value=0, found=-1;
        for(int i=0;i<24;i++) prefix=(prefix<<1)|(ref[2*(base+i)+ch]>0 ? 1 : 0);
        for(int i=0;i<=frames-LENGTH+23;i++) {
            value=((value<<1)|(input[2*i+ch]>0 ? 1 : 0))&0xffffff;
            if(i<23 || value!=prefix) continue;
            int offset=i-23;
            long dot=0,power=0;
            for(int j=0;j<LENGTH;j++) {
                int a=input[2*(offset+j)+ch];
                dot+=(ref[2*(base+j)+ch]>0 ? a : -a);
                power+=a*a;
            }
            if(power==0 || dot/Math.sqrt((double)power*LENGTH)<0.95) continue;
            if(found>=0) return -2;
            found=offset;
        }
        return found;
    }

    static long percentile(long[] values,int p) {
        long[] copy=values.clone();
        Arrays.sort(copy);
        return copy[(p*copy.length+99)/100-1];
    }
}
