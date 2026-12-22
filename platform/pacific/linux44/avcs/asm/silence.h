// SPDX-License-Identifier: GPL-2.0-only
/* One low-latency ASM client. No ASoC card, ADM, AFE, physical route or
 * user-selectable payload. The AVCS one-shot guard must surround this code. */
#include <linux/completion.h>
#include <linux/mm.h>
#include <sound/q6asm-v2.h>
#include <sound/q6audio-v2.h>

#if !defined(CONFIG_SND_SOC_QDSP6V2) || defined(CONFIG_CPU_BIG_ENDIAN)
#error Need the reviewed little-endian QDSP6V2 implementation
#endif

enum {
    PACIFIC_ASM_SLOTS = 4,
    PACIFIC_ASM_SLOT_BYTES = 1024,
    PACIFIC_ASM_FRAMES = 240,
    PACIFIC_ASM_BYTES = PACIFIC_ASM_FRAMES * 2 * sizeof(s16),
};

/* No stack addresses escape into APR. The driver's callback does not give
 * us a payload length. Count returned buffer ownership without dereferencing
 * an unchecked status word or claiming that a sink rendered a frame. */
static DECLARE_COMPLETION(pacific_asm_done);
static atomic_t pacific_asm_expect = ATOMIC_INIT(-1);
static atomic_t pacific_asm_error = ATOMIC_INIT(0);

static void pacific_asm_callback(u32 op, u32 token, u32 *payload, void *priv)
{
    if (op == ASM_DATA_EVENT_WRITE_DONE_V2) {
        /* Pinned q6asm.c asm_token_struct stores buf_index in bits 16..23. */
        int expected = atomic_xchg(&pacific_asm_expect, -1);

        if (expected < 0 || expected != ((token >> 16) & 255) || !payload)
            atomic_set(&pacific_asm_error, 1);
        complete(&pacific_asm_done);
    }
}

static int pacific_asm_period(struct audio_client *ac, u32 slot)
{
    struct audio_port_data *port = &ac->port[IN];
    u32 size = 0, index = 0;
    void *data;
    int rc;

    if (atomic_read(&ac->reset) || atomic_read(&pacific_asm_error) ||
        !port->buf || port->max_buf_cnt != PACIFIC_ASM_SLOTS ||
        list_empty(&port->mem_map_handle) || port->dsp_buf != slot ||
        port->cpu_buf != slot || port->buf[slot].size != PACIFIC_ASM_SLOT_BYTES)
        return -EIO;

    data = q6asm_is_cpu_buf_avail(IN, ac, &size, &index);
    if (!data || data != port->buf[slot].data ||
        size != PACIFIC_ASM_SLOT_BYTES || index != slot)
        return -EINVAL;

    memset(data, 0, PACIFIC_ASM_SLOT_BYTES);
    wmb();
    if (memchr_inv(data, 0, PACIFIC_ASM_SLOT_BYTES))
        return -EIO;

    reinit_completion(&pacific_asm_done);
    atomic_set(&pacific_asm_expect, slot);
    rc = q6asm_write(ac, PACIFIC_ASM_BYTES, 0, 0, NO_TIMESTAMP);
    if (rc)
        return rc;
    if (!wait_for_completion_timeout(&pacific_asm_done, msecs_to_jiffies(750)))
        return -ETIMEDOUT;
    if (atomic_read(&pacific_asm_error) || atomic_read(&ac->reset) ||
        READ_ONCE(port->buf[slot].used) != 1)
        return -EIO;
    return 0;
}

static void pacific_asm_silence(void)
{
    struct audio_client *ac;
    u32 completed = 0;
    int rc = -ENOMEM, close_rc;
    bool mapped = false;

    BUILD_BUG_ON(PACIFIC_ASM_SLOT_BYTES * PACIFIC_ASM_SLOTS != PAGE_SIZE);
    BUILD_BUG_ON(PACIFIC_ASM_BYTES > PACIFIC_ASM_SLOT_BYTES);
    ac = q6asm_audio_client_alloc(pacific_asm_callback, NULL);
    if (!ac)
        goto end;
    ac->perf_mode = LOW_LATENCY_PCM_MODE;
    rc = q6asm_open_write_v3(ac, FORMAT_LINEAR_PCM, 16);
    pr_info("pacific-asm: open low-latency PCM v3 rc=%d\n", rc);
    if (rc)
        goto release;
    rc = q6asm_media_format_block_multi_ch_pcm_v3(ac, 48000, 2, true, NULL, 16, 16);
    pr_info("pacific-asm: format 48000 stereo s16le rc=%d\n", rc);
    if (rc)
        goto close;
    rc = q6asm_audio_client_buf_alloc_contiguous(IN, ac,
                    PACIFIC_ASM_SLOT_BYTES, PACIFIC_ASM_SLOTS);
    pr_info("pacific-asm: map 4096 rc=%d\n", rc);
    if (rc)
        goto close;
    mapped = true;
    rc = q6asm_run(ac, 0, 0, 0);
    pr_info("pacific-asm: run rc=%d\n", rc);
    if (rc)
        goto close;
    for (; completed < PACIFIC_ASM_SLOTS; ++completed) {
        rc = pacific_asm_period(ac, completed);
        pr_info("pacific-asm: silence slot=%u bytes=%u write_done_rc=%d\n",
                completed, PACIFIC_ASM_BYTES, rc);
        if (rc)
            break;
    }
close:
    close_rc = q6asm_cmd(ac, CMD_CLOSE);
    pr_info("pacific-asm: close rc=%d\n", close_rc);
    if (close_rc) {
        /* Never recycle a mapping when DSP ownership is uncertain.
         * Retain the client until this isolated kernel is torn down. */
        rc = close_rc;
        goto end;
    }
    if (mapped) {
        int unmap_rc = q6asm_audio_client_buf_free_contiguous(IN, ac);

        if (!rc)
            rc = unmap_rc;
    }
release:
    if (!rc && (atomic_read(&ac->reset) || atomic_read(&pacific_asm_error)))
        rc = -EIO;
    q6asm_audio_client_free(ac);
end:
    pr_info("pacific-asm: returned=%u frames=%u result=%d\n",
            completed, completed * PACIFIC_ASM_FRAMES, rc);
}
