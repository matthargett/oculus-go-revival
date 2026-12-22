// SPDX-License-Identifier: GPL-2.0-only
/* One non-tunneled PCM-to-PCM ASM session. Memory endpoints only.
 * This uses neither the physical device matrix nor a microphone. */
#include <linux/completion.h>
#include <linux/mm.h>
#include <sound/q6asm-v2.h>

#if !defined(CONFIG_SND_SOC_QDSP6V2) || defined(CONFIG_CPU_BIG_ENDIAN)
#error Need the reviewed little-endian QDSP6V2 implementation
#endif

enum { RAM_PCM_BYTES = 960 * 2 * sizeof(s16) };

static DECLARE_COMPLETION(pacific_ram_write);
static DECLARE_COMPLETION(pacific_ram_read);
static atomic_t pacific_ram_fault = ATOMIC_INIT(0);
static atomic_t pacific_ram_sent = ATOMIC_INIT(0);
static atomic_t pacific_ram_received = ATOMIC_INIT(0);
static u32 pacific_ram_offset, pacific_ram_length, pacific_ram_status;

static void pacific_ram_callback(u32 op, u32 token, u32 *payload, void *priv)
{
    u32 slot = (token >> 16) & 255;

    if (op == ASM_DATA_EVENT_WRITE_DONE_V2) {
        if (slot || !payload || atomic_xchg(&pacific_ram_sent, 1))
            atomic_set(&pacific_ram_fault, 1);
        complete(&pacific_ram_write);
    } else if (op == ASM_DATA_EVENT_READ_DONE_V2) {
        /* Pinned q6asm_callback validates the full eleven-word READ_DONE
         * event before calling us. Only this event has that length check. */
        if (slot || !payload || atomic_xchg(&pacific_ram_received, 1)) {
            atomic_set(&pacific_ram_fault, 1);
        } else {
            pacific_ram_offset = payload[READDONE_IDX_OFFSET];
            pacific_ram_length = payload[READDONE_IDX_SIZE];
            pacific_ram_status = payload[READDONE_IDX_STATUS];
        }
        complete(&pacific_ram_read);
    }
}

static int pacific_ram_transfer(struct audio_client *ac)
{
    struct audio_port_data *in = &ac->port[IN], *out = &ac->port[OUT];
    u32 index = 0, size = 0;
    u8 *source, *dest;
    int rc;

    BUILD_BUG_ON(RAM_PCM_BYTES >= PAGE_SIZE);
    if (atomic_read(&ac->reset) || !in->buf || !out->buf ||
        in->max_buf_cnt != 1 || out->max_buf_cnt != 1 ||
        in->cpu_buf || in->dsp_buf || out->cpu_buf || out->dsp_buf ||
        in->buf->size != PAGE_SIZE || out->buf->size != PAGE_SIZE ||
        !list_is_singular(&in->mem_map_handle) ||
        !list_is_singular(&out->mem_map_handle) ||
        in->buf->phys == out->buf->phys)
        return -EIO;
    source = q6asm_is_cpu_buf_avail(IN, ac, &size, &index);
    dest = out->buf->data;
    if (!source || !dest || source == dest || index || size != PAGE_SIZE)
        return -EINVAL;

    /* The nonzero canary belongs to the host readback buffer only.
     * Exactly one zero-filled buffer can be sent to the DSP. */
    memset(dest, 0xa5, PAGE_SIZE);
    memset(source, 0, PAGE_SIZE);
    wmb();
    if (memchr_inv(source, 0, PAGE_SIZE) || memchr_inv(dest, 0xa5, PAGE_SIZE))
        return -EIO;
    rc = q6asm_read_v2(ac, RAM_PCM_BYTES);
    pr_info("pacific-ram-pcm: queue receive rc=%d\n", rc);
    if (rc)
        return rc;
    rc = q6asm_write(ac, RAM_PCM_BYTES, 0, 0, NO_TIMESTAMP);
    pr_info("pacific-ram-pcm: submit 3840 zero bytes rc=%d\n", rc);
    if (rc)
        return rc;
    rc = q6asm_cmd(ac, CMD_EOS);
    pr_info("pacific-ram-pcm: submit EOS rc=%d\n", rc);
    if (rc)
        return rc;

    if (!wait_for_completion_timeout(&pacific_ram_write, msecs_to_jiffies(1000)) ||
        !wait_for_completion_timeout(&pacific_ram_read, msecs_to_jiffies(1000)))
        return -ETIMEDOUT;
    if (atomic_read(&ac->reset) || atomic_read(&pacific_ram_fault) ||
        READ_ONCE(in->buf->used) != 1 || READ_ONCE(out->buf->used) != 0 ||
        pacific_ram_status || !pacific_ram_length || (pacific_ram_length & 3) ||
        pacific_ram_length > RAM_PCM_BYTES ||
        pacific_ram_offset > RAM_PCM_BYTES - pacific_ram_length)
        return -EPROTO;
    if (q6asm_is_cpu_buf_avail(OUT, ac, &size, &index) != dest ||
        index || size != pacific_ram_length)
        return -EIO;
    rmb();
    if (memchr_inv(dest + pacific_ram_offset, 0, size))
        return -EBADMSG;
    pr_info("pacific-ram-pcm: verified %u zero bytes at offset %u\n",
            size, pacific_ram_offset);
    return 0;
}

static void pacific_ram_pcm(void)
{
    struct audio_client *ac;
    int rc = -ENOMEM, close_rc;
    bool mapped_in = false, mapped_out = false;

    ac = q6asm_audio_client_alloc(pacific_ram_callback, NULL);
    if (!ac)
        goto end;
    rc = q6asm_open_read_write_v2(ac, FORMAT_LINEAR_PCM, FORMAT_LINEAR_PCM,
                                  false, 16, true, ASM_STREAM_POSTPROCOPO_ID_NONE);
    pr_info("pacific-ram-pcm: open memory PCM v2 rc=%d\n", rc);
    if (rc)
        goto release;
    rc = q6asm_media_format_block_multi_ch_pcm_v2(ac, 48000, 2, true, NULL, 16);
    pr_info("pacific-ram-pcm: input 48000 stereo s16le rc=%d\n", rc);
    if (rc)
        goto close;
    rc = q6asm_enc_cfg_blk_pcm_v2(ac, 48000, 2, 16, true, false, NULL);
    pr_info("pacific-ram-pcm: output 48000 stereo s16le rc=%d\n", rc);
    if (rc)
        goto close;
    rc = q6asm_audio_client_buf_alloc_contiguous(IN, ac, PAGE_SIZE, 1);
    if (rc)
        goto close;
    mapped_in = true;
    rc = q6asm_audio_client_buf_alloc_contiguous(OUT, ac, PAGE_SIZE, 1);
    if (rc)
        goto close;
    mapped_out = true;
    rc = q6asm_run(ac, 0, 0, 0);
    pr_info("pacific-ram-pcm: run rc=%d\n", rc);
    if (!rc)
        rc = pacific_ram_transfer(ac);

close:
    close_rc = q6asm_cmd(ac, CMD_CLOSE);
    pr_info("pacific-ram-pcm: close rc=%d\n", close_rc);
    if (close_rc) {
        /* A failed close may leave DSP ownership. Do not recycle either
         * page or the client before this temporary kernel shuts down. */
        rc = close_rc;
        goto end;
    }
    if (mapped_out && q6asm_audio_client_buf_free_contiguous(OUT, ac))
        rc = -EIO;
    if (mapped_in && q6asm_audio_client_buf_free_contiguous(IN, ac))
        rc = -EIO;
release:
    if (!rc && (atomic_read(&ac->reset) || atomic_read(&pacific_ram_fault)))
        rc = -EIO;
    q6asm_audio_client_free(ac);
end:
    pr_info("pacific-ram-pcm: write=%d read=%d status=%u bytes=%u result=%d\n",
            atomic_read(&pacific_ram_sent), atomic_read(&pacific_ram_received),
            pacific_ram_status, pacific_ram_length, rc);
}
