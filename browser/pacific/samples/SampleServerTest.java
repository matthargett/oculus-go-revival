// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;

/** Host tests run against the downloaded archive or synthetic entries. */
public final class SampleServerTest implements SampleServer.Events {
    private final SampleServer server = new SampleServer(this);
    private final List<String> log = new ArrayList<>();
    private ZipFile zip;

    private boolean mediaFixture;
    public long length(String name) throws IOException {
        if (mediaFixture && name.equals("deps/everest-vp9.webm")) return 8388608L;
        throw new FileNotFoundException();
    }
    public InputStream asset(String name) throws IOException {
        if (mediaFixture && name.equals("deps/everest-vp9.webm")) {
            byte[] clip=new byte[8388608];
            clip[8388607]=123;
            return new ByteArrayInputStream(clip);
        }
        return new FileInputStream(name.equals("probe.html")?"../index.html":"build/"+name);
    }
    public void log(String line) {log.add(line);}
    public void ready(String base) {throw new AssertionError("host fixtures do not listen");}

    void check(boolean ok,String detail) {
        if (!ok) throw new AssertionError(detail);
    }

    String raw(String path, String host, String extra) throws IOException {
        String request="GET "+path+" HTTP/1.1\r\nHost: "+host+"\r\n"+extra+"\r\n";
        ByteArrayOutputStream response=new ByteArrayOutputStream();
        server.handle(new ByteArrayInputStream(request.getBytes(StandardCharsets.US_ASCII)), response, zip);
        return response.toString("ISO-8859-1");
    }

    String get(String path) throws IOException {
        return raw(server.prefix+path, SampleServer.HOST,"");
    }

    void common() throws Exception {
        check(!SampleServer.safe("/root.js"),"absolute path");
        check(!SampleServer.safe("../motion.js"),"relative path");
        check(!SampleServer.safe("deps/a/../x.js"),"parent path");
        check(!SampleServer.safe("deps//x.js"),"empty segment");
        check(!SampleServer.safe("deps/%2e%2e/x.js"),"percent path");
        check(!SampleServer.safe("deps/.hidden.js"),"hidden path");
        check(get("record/abc-12:def").startsWith("HTTP/1.1 200")&&log.contains("probe:abc-12:def"),"report");
        check(get("index.html?debug=1").startsWith("HTTP/1.1 200"),"query");
        check(get("index.html").contains("Content-Security-Policy: default-src 'none'"),"CSP");
        check(get("../index.html").startsWith("HTTP/1.1 404"),"traversal");
        check(raw("/index.html",SampleServer.HOST,"").startsWith("HTTP/1.1 404"),"wrong nonce");
        check(raw(server.prefix+"index.html","example.test","").startsWith("HTTP/1.1 404"),"wrong host");
        check(raw(server.prefix+"index.html",SampleServer.HOST,"Host: "+SampleServer.HOST+"\r\n")
                .startsWith("HTTP/1.1 404"),"duplicate host");
        String data=raw(server.prefix+"media/video/bbb-sunflower-540p2-1min.webm",SampleServer.HOST,"Range: bytes=2-5\r\n");
        check(data.startsWith("HTTP/1.1 206")&&data.contains("Content-Range: bytes 2-5/")&&
                data.contains("Content-Length: 4\r\n") && data.length()==data.indexOf("\r\n\r\n")+8,"range");
        check(get("missing.js").startsWith("HTTP/1.1 404"),"unknown file");
        String path="deps/everest-vp9.webm";
        check(get(path).startsWith("HTTP/1.1 404"),"missing control must not fall back");
        String decoded=server.prefix+"decoded/everest.frames";
        String site="Sec-Fetch-Site: same-origin\r\n";
        check(raw(decoded,SampleServer.HOST,site).startsWith("HTTP/1.1 404"),"native decode disabled");
        check(raw("/decoded/everest.frames",SampleServer.HOST,site).startsWith("HTTP/1.1 404"),"missing token");
        mediaFixture=true;
        String part=raw(server.prefix+path,SampleServer.HOST,"Range: bytes=8388607-\r\n");
        check(part.startsWith("HTTP/1.1 206") && part.contains("Content-Range: bytes 8388607-8388607/8388608")
                && part.endsWith("{"),"stream the last byte of an uncompressed large APK asset");
        mediaFixture=false;
    }

    void synthetic() throws Exception {
        File f=File.createTempFile("sample-fixture",".zip");
        try {
            try (ZipOutputStream out = new ZipOutputStream(new FileOutputStream(f))) {
                for (String p:new String[]{"index.html","media/video/bbb-sunflower-540p2-1min.webm"}) {
                    out.putNextEntry(new ZipEntry(SampleServer.TREE+p));
                    out.write("12345678".getBytes(StandardCharsets.US_ASCII));
                    out.closeEntry();
                }
            }
            try {SampleServer.verify(f,SampleServer.DIGEST);throw new AssertionError("invalid archive accepted");}
            catch (IOException expected) {/* hash mismatch */}
            try(ZipFile z=new ZipFile(f)) {zip=z;common();}
        } finally { Files.delete(f.toPath()); }
    }

    void actual(File source, File movie) throws Exception {
        SampleServer.verify(source,SampleServer.DIGEST);
        try(ZipFile z = new ZipFile(source)) {
            zip=z;
            common();
            List<String> pages=Files.readAllLines(Paths.get("pages.txt"));
            check(pages.size()==50 && new HashSet<>(pages).size()==50,"50 unique cases");
            int polyfills=0,layerPolyfills=0;
            for (String name:pages) {
                String data=get(name);
                check(data.startsWith("HTTP/1.1 200") && data.contains("Content-Type: text/html"), name);
                if (data.contains("new WebXRPolyfill(")) {
                    check(data.contains("QueryArgs.getBool('usePolyfill', true)"),name+" polyfill gate");
                    polyfills++;
                }
                if (data.contains("new WebXRLayersPolyfill(")) {
                    check(name.equals("layers-samples/media-layer-sample.html"),"unexpected layer polyfill");
                    layerPolyfills++;
                }
                check(!data.contains("https://cdn.jsdelivr.net/npm/") &&
                        !data.contains("https://immersive-web.github.io/webxr-layers-polyfill/"),name+" remote library");
            }
            check(polyfills==35 && layerPolyfills==1,"polyfill inventory");
            check(get("deps/layers.js").contains("if (global.XRMediaBinding && global.XRWebGLBinding)"),
                    "layer fallback detection changed");
            String gpu=get("webgpu/input-selection-benchmark.html");
            check(gpu.contains(server.base+"deps/motion.js") && gpu.contains("benchmark_button"),"benchmark");
            check(get("js/render/nodes/input-renderer.js").contains(server.base+"deps/profiles"),"localized input");
            check(get("deps/motion.js").contains("Content-Type: text/javascript"),"ES module");
            check(get("deps/profiles/oculus-go/profile.json").contains("oculus-go"),"Go profile");
            check(get("probe.html").contains("packedEyes"),"packed probe");
            String media="layers-samples/eqrt-video.html";
            check(get(media).contains(SampleServer.SLOTHS_URL),"original video");
            server.substitute=true;
            String changed=get(media);
            check(changed.contains(server.base+SampleServer.BUNNY)&&!changed.contains(SampleServer.SLOTHS_URL)
                    && changed.contains("data-video-width=960 data-video-height=1080")&&changed.contains("SUBSTITUTE"),"labelled substitution");
            if (movie!=null) {
                SampleServer.verify(movie,SampleServer.EVEREST_SHA256);
                server.everest=movie;
                for (String path:new String[]{"webgpu/media-layer-sample.html","layers-samples/media-layer-sample.html"}) {
                    String response=get(path);
                    check(response.contains(server.base+"everest.mp4") &&
                            !response.contains(SampleServer.EVEREST_URL),"default media route");
                }
                String part=raw(server.prefix+"everest.mp4",SampleServer.HOST,"Range: bytes=37971087-37971090\r\n");
                check(part.startsWith("HTTP/1.1 206") && part.endsWith("avc1"),"MP4 end-of-file range");
                System.out.println("Verified pinned Everest routes and AVC box at byte 37971087");
            }
            System.out.println("Verified all 50 pinned pages, polyfill gates and probe");
        }
    }

    public static void main(String[] args) throws Exception {
        SampleServerTest test = new SampleServerTest();
        test.synthetic();
        System.out.println("Route, hash, CSP and media range checks passed");
        if (args.length>0) test.actual(new File(args[0]),args.length>1?new File(args[1]):null);
    }
}
