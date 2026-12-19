// SPDX-License-Identifier: GPL-2.0-only
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

public final class PacificPayload {
    public static int run(int count) {
        ByteBuffer bytes = ByteBuffer.allocateDirect(count * 4).order(ByteOrder.nativeOrder());
        for (int i=0; i<count; ++i) bytes.putInt(i);
        bytes.flip();
        int sum=0;
        while (bytes.hasRemaining()) sum += bytes.getInt();
        return sum;
    }
}
