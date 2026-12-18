// SPDX-License-Identifier: GPL-2.0-only
import java.util.Locale;
final class Match {
    private static final int PERIOD=7;
    private static double score(short[] a,int ch,short[] data,int frame,int src) {
        long xy=0,aa=0,bb=0;
        for(int j=0;j<Reference.N;j++) {
            int x=a[2*j+ch],y=data[2*(frame+j)+src];
            xy+=x*y;aa+=x*x;bb+=y*y;
        }
        return aa==0 || bb==0 ? 0 : xy/Math.sqrt((double)aa*bb);
    }
    // Prefix is a decimated sign signature of the left reference. Only a filter.
    // Accept stereo only when independent same-frame waveform scores beat swapped.
    static int locate(short[] ref,short[] data,int frames) {
        int key=0;
        for(int j=0;j<32;j++) key=key<<1 | (ref[2*j*PERIOD]>=0 ? 1:0);
        double best=.90; int found=-1;
        for(int stride=0;stride<PERIOD;stride++) {
            int word=0;
            for(int j=stride;j<=frames-Reference.N+31*PERIOD;j+=PERIOD) {
                word=word<<1|(data[j*2]>=0?1:0);
                if(j<31*PERIOD || Integer.bitCount(word^key)>3) continue;
                int off=j-31*PERIOD;
                double l=score(ref,0,data,off,0);
                if(l<=best)continue;
                double r=score(ref,1,data,off,1);
                if(r<=best)continue;
                double margin=Math.min(l-score(ref,0,data,off,1),r-score(ref,1,data,off,0));
                if(margin>=.06) {found=off;best=Math.min(l,r);}
            }
        }
        // A different AAC decoder can perturb a few near-zero prefix samples.
        // Refine the best candidate by waveform alone at the neighboring frames.
        if(found>=0) {
            int center=found;
            for(int off=Math.max(center-3,0);off<=Math.min(center+3,frames-Reference.N);off++) {
                double l=score(ref,0,data,off,0),r=score(ref,1,data,off,1);
                if(Math.min(l,r)<=best)continue;
                if(Math.min(l-score(ref,0,data,off,1),r-score(ref,1,data,off,0))>=.06) {
                    found=off;best=Math.min(l,r);
                }
            }
        }
        return found;
    }
    static int analyze(short[] data,int frames,long[] times,boolean verbose) {
        int hits=0,prev=-1,delta=0,slips=0,maxSlip=0;
        for(int k=0;k<Reference.frames.length;k++) {
            short[] p=Reference.patterns[k];
            int ref=Reference.frames[k],off=locate(p,data,frames);
            if(off<0) {
                if(verbose)System.out.println("movie marker="+k+" ref="+ref+" missing");
                continue;
            }
            if(prev>=0 && off-ref!=delta) {
                slips++;
                maxSlip=Math.max(maxSlip,Math.abs(off-ref-delta));
            }
            if(off<=prev)throw new IllegalStateException("nonmonotonic marker");
            if(verbose)System.out.printf(Locale.US,"movie marker=%d ref=%d frame=%d offset=%d readNs=%d left=%.5f right=%.5f crossed=%.5f/%.5f%n",
                k,ref,off,off-ref,times[off],score(p,0,data,off,0),score(p,1,data,off,1),
                score(p,0,data,off,1),score(p,1,data,off,0));
            hits++;prev=off;delta=off-ref;
        }
        if(verbose)System.out.println("movie matches="+hits+" total="+Reference.frames.length+
            " slips="+slips+" maxSlipFrames="+maxSlip);
        return hits;
    }
}
