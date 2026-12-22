// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;

// Test only. Generate the actual server response before and after a change.
public final class FixSource {
    public static void main(String[] args) throws Exception {
        SampleServer server = new SampleServer(null);
        server.substitute = true;
        Path dir = Paths.get(args[0]);
        Files.write(dir.resolve("base"), server.base.getBytes(StandardCharsets.UTF_8));
        // The WebGPU benchmark imports the controller module and profile
        // path directly. Check the exact served response with both rewrites.
        Path gpu = dir.resolve("input-selection-benchmark.html");
        String benchmark = new String(Files.readAllBytes(gpu), StandardCharsets.UTF_8);
        Files.write(gpu, server.localize(benchmark).getBytes(StandardCharsets.UTF_8));
        for (String name : new String[]{"cyld-layer.html", "proj-multiview.html", "eqrt-video.html", "menu-system.js"}) {
            for (String prefix : new String[]{"", "after-"}) {
                Path file = dir.resolve(prefix + name);
                String data = new String(Files.readAllBytes(file), StandardCharsets.UTF_8);
                Files.write(file, server.localize(data).getBytes(StandardCharsets.UTF_8));
            }
        }
    }
}
