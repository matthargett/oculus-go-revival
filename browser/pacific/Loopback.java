// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.webprobe;

import java.io.*;
import java.nio.charset.StandardCharsets;

final class Loopback {
    static String read(InputStream stream, String host, String prefix, long deadline) throws IOException {
        BufferedInputStream input = new BufferedInputStream(stream);
        StringBuilder h = new StringBuilder();
        while (h.length()<8192 && System.nanoTime()<deadline) {
            int c=input.read();
            if (c<0 || c>127) return null;
            h.append((char)c);
            if (h.length()<4 || h.indexOf("\r\n\r\n",h.length()-4)<0) continue;
            String[] lines = h.toString().split("\r\n");
            boolean ours=false;
            for (String line: lines) {
                if (line.regionMatches(true,0,"Host:",0,5)) {
                    if (ours || !host.equals(line.substring(5).trim())) return null;
                    ours=true;
                }
            }
            String path="GET "+prefix;
            if (ours && lines[0].startsWith(path) && lines[0].endsWith(" HTTP/1.1"))
                return lines[0].substring(path.length(),lines[0].length()-9);
            return null;
        }
        return null;
    }
    static void reply(OutputStream out, byte[] page, boolean valid) throws IOException {
        String headers = "HTTP/1.1 " + (valid?"200 OK":"404 Not Found")+"\r\n"
            + "Connection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
            + "Content-Security-Policy: default-src 'none'; connect-src 'self'; "
            + "script-src 'unsafe-inline'; style-src 'unsafe-inline'; frame-ancestors 'none'\r\n"
            + "Content-Type: text/html; charset=UTF-8\r\n"
            + "Content-Length: " + (page==null ? 0 : page.length) + "\r\n\r\n";
        out.write(headers.getBytes(StandardCharsets.US_ASCII));
        if (page!=null) out.write(page);
    }
}
