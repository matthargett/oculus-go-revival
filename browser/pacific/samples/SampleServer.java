// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.zip.*;

/** Bounded static HTTP server. No filesystem paths or network proxies from requests. */
final class SampleServer {
    static final String COMMIT = "6d548461574f733e2d0578deb32b6f0387735dab";
    static final String DIGEST = "c615cc92b333e7e9c6411c99d1a25ec8395b872723ddeb8b06a5a169658a3429";
    static final String BENCHMARK_DIGEST = "d9da6aac945e7a9a88e029421c4f5a77dc0b5a7f8f17ba0312b5de72f00a5a53";
    static final String TREE = "webxr-samples-" + COMMIT + "/";
    static final int PORT = 37919;
    static final String HOST = "127.0.0.1:" + PORT;
    static final String CSP = "default-src 'none'; connect-src 'self' blob: data:; "
            + "script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; "
            + "worker-src 'self' blob:; img-src 'self' blob: data:; "
            + "media-src 'self' blob: data:; font-src 'self' data:; "
            + "frame-ancestors 'none'; base-uri 'none'; form-action 'none'";
    interface Events {
        default OutputStream mediaSink(OutputStream out,boolean sloths,long limitMs) {return out;}
        default long length(String name) throws IOException {throw new FileNotFoundException();}
        InputStream asset(String name) throws IOException;
        void log(String value);
        void ready(String base);
    }
    final String prefix = "/" + UUID.randomUUID() + "/";
    final String base = "http://" + HOST + prefix;
    static final String EVEREST_URL = "https://oculus-mp4.s3.amazonaws.com/immersive+video+8K+for+Oculus+Browser/everestvr_4.3k_30s_360_h264_crf23_binaural_CREDIT_JON_GRIFFITH_injected.mp4";
    static final String EVEREST_SHA256 = "54d97438dec4b966dc7c81b3099bafd1f06f32f41b7f47deff0ce9900e8697ae";
    static final String SLOTHS_URL = "https://d25a56pc18k0co.cloudfront.net/sloths_binaural_3840_180_3D-injected.mp4";
    static final String BUNNY = "media/video/bbb-sunflower-540p2-1min.webm";
    final Events events;
    File everest;
    boolean benchmarkOnly;
    boolean substitute;
    boolean originalMedia,referenceMedia,packetMedia,compactMedia;
    int mediaThreads=3;
    String fullDigest;
    long slothsLimitMs;
    private final Semaphore decodeSlot=new Semaphore(1);
    private native int stream(OutputStream out, boolean sloths, long cutoffMs, int threads, boolean reference, boolean packetFilter, boolean compact) throws IOException;
    volatile boolean stopped;
    SampleServer(Events events) { this.events = events; }

    static void verify(File source, String digestExpected) throws Exception {
        MessageDigest sha = MessageDigest.getInstance("SHA-256");
        byte[] buf = new byte[65536];
        try (InputStream in = new FileInputStream(source)) {
            for (int n; (n=in.read(buf)) != -1;) sha.update(buf,0,n);
        }
        StringBuilder digest = new StringBuilder();
        for (byte b: sha.digest()) digest.append(String.format(Locale.ROOT, "%02x", b & 255));
        if (!digestExpected.equals(digest.toString())) throw new IOException("Asset digest mismatch");
    }

    void run(File source) throws Exception {
        if (benchmarkOnly && (originalMedia || substitute || everest != null))
            throw new IOException("Media unavailable in benchmark archive");
        verify(source, benchmarkOnly ? BENCHMARK_DIGEST : DIGEST);
        if (benchmarkOnly) events.log("archive:benchmark");
        if (everest!=null) {
            verify(everest, EVEREST_SHA256);
            events.log("everest:4.3k");
        }
        if (originalMedia) {
            File sloths=new File("/data/local/tmp/apks/sloths.mp4");
            if(sloths.isFile()){
                if(sloths.length()==33554432L){
                    verify(sloths,"451f4e5b0fe156d00a945b289e319c76763ae5fd094b001b3611c5090df1dbb3");
                    slothsLimitMs=13000;
                }else if(sloths.length()==67108864L){
                    verify(sloths,"9f6764354ac68743c78aa8f65491a3b906ae9ecf24618a852ef0515b2054e988");
                    slothsLimitMs=17000;
                }else if(sloths.length()==2617185648L && fullDigest!=null && fullDigest.matches("[0-9a-f]{64}")){
                    verify(sloths,fullDigest);
                    slothsLimitMs=356320;
                }else throw new IOException("Unverified Sloths clip");
            }
            events.log("original-media:enabled slothsMs="+slothsLimitMs);
        }
        if (substitute) events.log("eqrt-video:SUBSTITUTE:Bunny-960x1080-top-bottom");
        try (ZipFile zip = new ZipFile(source); ServerSocket listener = new ServerSocket()) {
            listener.setReuseAddress(true);
            listener.bind(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), PORT),16);
            listener.setSoTimeout(500);
            ThreadPoolExecutor pool = new ThreadPoolExecutor(6,6,0L,TimeUnit.SECONDS,
                    new ArrayBlockingQueue<Runnable>(12));
            try {
                events.ready(base);
                long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(300);
                for (int n=0; n<24000 && !stopped && System.nanoTime()<deadline;) {
                    Socket client;
                    try { client = listener.accept(); }
                    catch (SocketTimeoutException ignored) { continue; }
                    n++;
                    try {
                        pool.execute(() -> {
                            try (Socket socket=client) {
                                socket.setSoTimeout(1000);
                                handle(socket.getInputStream(), socket.getOutputStream(), zip, socket);
                            } catch (IOException ignored) { /* Browser speculative connect or navigation. */ }
                        });
                    } catch (RejectedExecutionException busy) { client.close(); }
                }
            } finally {
                pool.shutdownNow();
            }
        }
    }

    static String type(String path) {
        if (path.endsWith(".js")) return "text/javascript";
        if (path.endsWith(".html")) return "text/html";
        if (path.endsWith(".css")) return "text/css";
        if (path.endsWith(".json")) return "application/json";
        if (path.endsWith(".png")) return "image/png";
        if (path.endsWith(".svg")) return "image/svg+xml";
        if (path.endsWith(".ico")) return "image/x-icon";
        if (path.endsWith(".jpg")) return "image/jpeg";
        if (path.endsWith(".mp4")) return "video/mp4";
        if (path.endsWith(".webm")) return "video/webm";
        if (path.endsWith(".ogg")) return "audio/ogg";
        if (path.endsWith(".gltf")) return "model/gltf+json";
        if (path.endsWith(".glb")) return "model/gltf-binary";
        if (path.endsWith(".frag") || path.endsWith(".glsl")) return "text/plain";
        if (path.endsWith(".bin")) return "application/octet-stream";
        return null;
    }

    String localize(String text) {
        if (everest!=null) text=text.replace(EVEREST_URL,base+"everest.mp4");
        if (substitute && text.contains(SLOTHS_URL)) {
            // Change the video format hints to match the bundled stereo-video sample.
            text=text.replace(SLOTHS_URL,base+BUNNY)
                    .replace("data-video-width=3840 data-video-height=1920 data-video-layout=\"stereo-left-right\"",
                            "data-video-width=960 data-video-height=1080 data-video-layout=\"stereo-top-bottom\"")
                    .replace("stereo-left-right 180 3840x1920 30fps","SUBSTITUTE Big Buck Bunny stereo top/bottom 960x1080")
                    .replace("<summary>","<summary>[SUBSTITUTE Big Buck Bunny] ");
        }
        return text.replace("https://cdn.jsdelivr.net/npm/@webxr-input-profiles/motion-controllers@1.0/dist/motion-controllers.module.js",base+"deps/motion.js")
                .replace("https://cdn.jsdelivr.net/npm/@webxr-input-profiles/assets@1.0/dist/profiles",base+"deps/profiles")
                .replace("https://cdn.jsdelivr.net/npm/resonance-audio/build/resonance-audio.min.js",base+"deps/resonance.js")
                .replace("https://immersive-web.github.io/webxr-layers-polyfill/build/webxr-layers-polyfill.js",base+"deps/layers.js");
    }

    private static byte[] small(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        for (int n; (n=in.read(buf)) != -1;) {
            if (out.size()+n>4*1024*1024) throw new IOException("Oversize text or dependency");
            out.write(buf,0,n);
        }
        return out.toByteArray();
    }

    static boolean safe(String path) {
        return path.length()<=240 && path.matches("[a-zA-Z0-9_-][a-zA-Z0-9_./-]*") &&
                !path.contains("..") && !path.contains("/.") && !path.contains("//");
    }

    void handle(InputStream from, OutputStream out, ZipFile zip) throws IOException {
        handle(from,out,zip,null);
    }

    private void decoded(Socket socket, OutputStream out, boolean sloths) throws IOException {
        if(!decodeSlot.tryAcquire()){
            out.write("HTTP/1.1 503 Busy\r\nConnection: close\r\nContent-Length: 0\r\n\r\n".getBytes(StandardCharsets.US_ASCII));
            return;
        }
        final long limitMs=sloths?slothsLimitMs:30050;
        final long start=System.nanoTime();
        final Timer timer=new Timer("DecodeDeadline",true);
        try {
            timer.schedule(new TimerTask(){
                public void run(){
                    if(stopped || System.nanoTime()-start>(limitMs+30000)*1000000L){
                        try{socket.close();}catch(IOException ignored){}
                        cancel();
                    }
                }
            },1000,1000);
            String headers="HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\n"
                +"Content-Type: application/octet-stream\r\nCross-Origin-Resource-Policy: same-origin\r\n"
                +"X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n\r\n";
            out.write(headers.getBytes(StandardCharsets.US_ASCII));
            try(OutputStream sink=events.mediaSink(out,sloths,limitMs)){
                int frames=stream(sink,sloths,limitMs,mediaThreads,referenceMedia,packetMedia,compactMedia);
                if(frames>0)sink.flush();
                events.log("original-media:frames="+frames+" sloths="+sloths);
            }
        }finally{
            timer.cancel();
            decodeSlot.release();
            events.log("original-media:ended ms="+(System.nanoTime()-start)/1000000);
        }
    }

    private void handle(InputStream from, OutputStream out, ZipFile zip, Socket socket) throws IOException {
        BufferedInputStream in = new BufferedInputStream(from);
        StringBuilder text = new StringBuilder();
        long deadline = System.nanoTime()+TimeUnit.SECONDS.toNanos(2);
        for (;;) {
            if (text.length()>=8192 || System.nanoTime()>deadline) return;
            int b=in.read();
            if (b<0 || b>127) return;
            text.append((char)b);
            if (text.length()>=4 && text.indexOf("\r\n\r\n",text.length()-4)>=0) break;
        }
        String[] lines=text.toString().split("\r\n");
        String route="GET "+prefix;
        if (lines.length<2 || !lines[0].startsWith(route) || !lines[0].endsWith(" HTTP/1.1")) {
            reject(out); return;
        }
        boolean ours=false,sameOrigin=false,badSite=false;
        String range=null;
        for (String line: lines) {
            if (line.regionMatches(true,0,"Sec-Fetch-Site:",0,15)) {
                if(sameOrigin||!line.substring(15).trim().equals("same-origin"))badSite=true;
                sameOrigin=true;
            }
            if (line.regionMatches(true,0,"Host:",0,5)) {
                if (ours || !HOST.equals(line.substring(5).trim())) { reject(out); return; }
                ours=true;
            }
            if (line.regionMatches(true,0,"Range:",0,6)) range=line.substring(6).trim();
        }
        if (!ours) { reject(out); return; }
        String item=lines[0].substring(route.length(),lines[0].length()-9).split("[?]",2)[0];
        if (item.startsWith("decoded/")) {
            boolean sloths=item.equals("decoded/sloths.frames");
            if(!originalMedia || socket==null || !sameOrigin || badSite || range!=null || everest==null ||
               (sloths?slothsLimitMs==0:!item.equals("decoded/everest.frames"))) {reject(out);return;}
            decoded(socket,out,sloths);
            return;
        }
        if (item.matches("record/[a-zA-Z0-9_.,:-]{1,640}")) {
            events.log("probe:"+item.substring(7));
            header(out,"text/plain",0,0,0,false);
            return;
        }
        if (item.endsWith("/") || item.isEmpty()) item+="index.html";
        String mime=type(item);
        if (mime==null || !safe(item)) { reject(out);return; }
        ZipEntry entry=zip.getEntry(TREE+item);
        InputStream source;
        long size=-1;
        if (entry!=null) {
            source=zip.getInputStream(entry);
            size=entry.getSize();
        } else if (item.equals("everest.mp4") && everest!=null) {
            source=new FileInputStream(everest);
            size=everest.length();
        } else if (item.equals("probe.html") || item.startsWith("deps/")) {
            try {
                if (item.equals("deps/everest-vp9.webm") || item.equals("deps/small-avc.mp4")
                        || item.equals("deps/small-vp9.mp4")) size=events.length(item);
                source=events.asset(item);
            }
            catch (FileNotFoundException e) { events.log("missing:"+item);reject(out);return; }
        } else {events.log("missing:"+item);reject(out);return;}
        try (InputStream data=source) {
            if (size<0 || item.endsWith(".html") || item.endsWith(".js")) {
                byte[] bytes=small(data);
                if (entry!=null) bytes=localize(new String(bytes,StandardCharsets.UTF_8)).getBytes(StandardCharsets.UTF_8);
                header(out,mime,bytes.length,0,bytes.length,false);
                out.write(bytes);
                if (item.endsWith(".html")) events.log("served:"+item);
                return;
            }
            long start=0,end=size;
            boolean requested=range!=null && range.matches("bytes=[0-9]{1,9}-[0-9]{0,9}");
            if (requested) {
                String[] parts=range.substring(6).split("-",2);
                start=Long.parseLong(parts[0]);
                if (!parts[1].isEmpty()) end=Math.min(size,Long.parseLong(parts[1])+1);
                if (start>=end) { reject(out);return; }
            }
            byte[] buf=new byte[32768];
            // Deflated assets require sequential decompression for a seek.
            if (data instanceof FileInputStream) {
                ((FileInputStream)data).getChannel().position(start);
            } else for (long n=start; n>0;) {
                int count=data.read(buf,0,(int)Math.min(n,buf.length));
                if (count<0) throw new EOFException();
                n-=count;
            }
            header(out,mime,size,start,end,requested);
            for (long n=end-start; n>0;) {
                int count=data.read(buf,0,(int)Math.min(n,buf.length));
                if (count<0) throw new EOFException();
                out.write(buf,0,count); n-=count;
            }
        }
    }
    static void reject(OutputStream out) throws IOException {
        out.write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".getBytes(StandardCharsets.US_ASCII));
    }
    static void header(OutputStream out,String mime,long size,long start,long end,boolean partial) throws IOException {
        String status=partial?"206 Partial Content":"200 OK";
        String headers="HTTP/1.1 "+status+"\r\nConnection: close\r\nCache-Control: no-store\r\n"
                +"Content-Type: "+mime+"\r\nContent-Length: "+(end-start)+"\r\n"
                +(partial?"Content-Range: bytes "+start+"-"+(end-1)+"/"+size+"\r\n":"")
                +"Accept-Ranges: bytes\r\nContent-Security-Policy: "+CSP+"\r\n"
                +"Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n\r\n";
        out.write(headers.getBytes(StandardCharsets.US_ASCII));
    }
}
