package org.gorevival.cinema;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.Comparator;
import java.util.concurrent.Callable;

/** Serial background job. Only completed files under our private cache are playable. */
final class DtsJob implements Callable<File> {
    static final long MIB = 1L << 20, LIMIT = 8192 * MIB, RESERVE = 256 * MIB;
    static final class StorageException extends IOException {}
    private final File helper, folder, source;
    private Process process;
    private volatile boolean cancelled;
    boolean reused;

    DtsJob(File helper, File cache, File source) {
        this.helper = helper;
        this.folder = new File(cache, "cinema-dts-v1");
        this.source = source;
    }

    synchronized void cancel() {
        cancelled = true;
        if (process != null) process.destroy();
    }

    private synchronized Process start(File output, long limit) throws IOException, InterruptedException {
        if (cancelled) throw new InterruptedException();
        // Absolute paths passed as individual arguments. Never invoke a shell.
        process = new ProcessBuilder(helper.getAbsolutePath(), "-nostdin", "-nostats",
            "-loglevel", "error", "-protocol_whitelist", "file", "-f", "matroska",
            "-i", source.getAbsolutePath(), "-map", "0:v:0", "-map", "0:a:0",
            "-c:v", "copy", "-c:a", "aac", "-b:a", "256k", "-ac", "2",
            "-fs", Long.toString(limit), "-y", output.getAbsolutePath())
            .redirectErrorStream(true).start();
        return process;
    }

    private String cacheName() throws Exception {
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        String key = source.getCanonicalPath() + "/" + source.length() + "/" + source.lastModified();
        hash.update(key.getBytes(StandardCharsets.UTF_8));
        // Also sample both ends in case a replacement preserved its timestamp.
        try (RandomAccessFile f = new RandomAccessFile(source, "r")) {
            byte[] sample = new byte[(int)Math.min(32768, f.length())];
            f.readFully(sample);
            hash.update(sample);
            f.seek(f.length() - sample.length);
            f.readFully(sample);
            hash.update(sample);
        }
        StringBuilder name = new StringBuilder();
        for (byte b : hash.digest()) name.append(Integer.toHexString(256 + (b & 255)).substring(1));
        return name + ".mp4";
    }

    private long reserve() throws IOException {
        // Keep an upper bound on total disk use, independent of the number of clips.
        File[] files = folder.listFiles();
        if (files == null) throw new IOException("Cannot list DTS cache");
        long used = 0, need = source.length() + 16 * MIB;
        if (need > LIMIT) throw new StorageException();
        for (File f : files) {
            if (f.getName().startsWith("pending-")) f.delete();
            used += f.length();
        }
        Arrays.sort(files, Comparator.comparingLong(File::lastModified));
        for (File f : files) {
            if (LIMIT - used >= need && folder.getUsableSpace() >= need + RESERVE) break;
            long size = f.length();
            if (f.getName().matches("[0-9a-f]{64}\\.mp4") && f.delete()) used -= size;
        }
        long limit = Math.min(LIMIT - used, folder.getUsableSpace() - RESERVE);
        if (limit < need) throw new StorageException();
        return limit;
    }

    @Override public File call() throws Exception {
        if (!source.isFile() || !source.getCanonicalFile().equals(
                new File(source.getParentFile().getCanonicalFile(), source.getName())))
            throw new IOException("Invalid movie path");
        if (!folder.isDirectory() && !folder.mkdirs()) throw new IOException("Cannot create DTS cache");
        String name = cacheName();
        File ready = new File(folder, name);
        if (ready.isFile() && ready.length() > 0) {
            ready.setLastModified(System.currentTimeMillis());
            reused = true;
            return ready;
        }
        long limit = reserve();
        File tmp = File.createTempFile("pending-", ".mp4", folder);
        try {
            Process child = start(tmp, limit);
            // Drain bounded chunks even on damaged media. cancel() kills the child,
            // which closes the writing end and wakes a blocking read.
            byte[] tail = new byte[1024];
            int last = 0;
            try (InputStream log = child.getInputStream()) {
                int n;
                while ((n = log.read(tail)) != -1) last = n;
            }
            int status = child.waitFor();
            if (cancelled) throw new InterruptedException();
            if (tmp.length() >= limit) throw new StorageException();
            if (status != 0 || tmp.length() == 0)
                throw new IOException("DTS helper failed " + status + " " +
                    new String(tail, 0, last, StandardCharsets.UTF_8));
            if (!cacheName().equals(name)) throw new IOException("Movie changed during preparation");
            synchronized (this) {
                if (cancelled) throw new InterruptedException();
                if (!tmp.renameTo(ready)) throw new IOException("Cannot publish DTS cache");
            }
            return ready;
        } finally {
            synchronized (this) {
                if (process != null) process.destroy();
                process = null;
            }
            tmp.delete();
        }
    }
}
