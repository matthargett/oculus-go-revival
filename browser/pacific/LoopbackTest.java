// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.webprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Objects;

public final class LoopbackTest {
    private static final String HOST="127.0.0.1:46254";
    private static void test(String expected, String request, String headers) throws IOException {
        byte[] bytes=(request+" HTTP/1.1\r\n"+headers+"\r\n\r\n").getBytes(StandardCharsets.US_ASCII);
        String got=Loopback.read(new ByteArrayInputStream(bytes),HOST,"/page/",System.nanoTime()+1_000_000_000L);
        if (!Objects.equals(expected,got)) throw new AssertionError("Bad parse "+request);
    }
    public static void main(String[] args) throws Exception {
        test("","GET /page/","Host: "+HOST);
        test("record/complete","GET /page/record/complete","HOST: "+HOST);
        test(null,"GET /","Host: "+HOST);
        test(null,"GET /page/","Host: evil.example");
        test(null,"GET /page/","Host: "+HOST+"\r\nHost: "+HOST);
        test(null,"POST /page/","Host: "+HOST);
        test(null,"GET /page/","X: "+"*".repeat(8192)+"\r\nHost: "+HOST);
        ByteArrayOutputStream out=new ByteArrayOutputStream();
        Loopback.reply(out,new byte[]{7,8,9},true);
        String reply=out.toString("US-ASCII");
        if (!reply.contains("Content-Length: 3\r\n") || !reply.contains("frame-ancestors 'none'") ||
                !reply.contains("Cache-Control: no-store")) throw new AssertionError();
        out.reset();
        Loopback.reply(out,null,false);
        if (!out.toString("US-ASCII").startsWith("HTTP/1.1 404 ")) throw new AssertionError();
        System.out.println("Loopback parser and response checks passed");
    }
}
