/* SPDX-License-Identifier: GPL-2.0-only */
/* Host-only harness. Compile the actual __handle_buffer_fences from the
 * kernel tree. Replace fd and lock operations with checked test doubles. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
enum { MIPI_VIDEO_PANEL, MIPI_CMD_PANEL, WRITEBACK_PANEL };
enum { MDSS_MDP_RETIRE_FENCE, MDSS_MDP_RELEASE_FENCE };
struct sync_fence { int fd, kind, refs; u32 target; };
struct msm_sync_pt_data {
    int sync_mutex, timeline_value, commit_cnt;
    u32 threshold, acq_fen_cnt;
    struct sync_fence *acq_fen[3];
};
struct panel_info { struct { u32 denom; } pacific_bl; };
struct msm_fb_data_type {
    int index;
    struct { int type; } panel;
    struct panel_info *panel_info;
    struct msm_sync_pt_data mdp_sync_pt_data;
};
struct mdp_layer_commit_v1 { int release_fence, retire_fence; u32 input_layer_cnt; };
struct mdp_input_layer { struct { int fence; } buffer; };

#define pr_err(...) ((void)0)
#define pr_warn(...) ((void)0)
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR_OR_NULL(p) ((intptr_t)(p) <= 0)
static int atomic_read(int *n) { return *n; }
static int waits, created, fail, null_at, installed, closed;
static struct sync_fence objects[2], acquire;
static int mdss_fb_wait_for_fence(struct msm_sync_pt_data *d)
{
    assert(!d->sync_mutex); ++waits; return 0;
}
static void mutex_lock(int *v) { assert(!*v); *v=1; }
static void mutex_unlock(int *v) { assert(*v); *v=0; }
static struct sync_fence *sync_fence_fdget(int fd)
{
    if (fd!=7) return NULL;
    ++acquire.refs;
    return &acquire;
}
static void sync_fence_put(struct sync_fence *f)
{
    assert(f && f->refs>0); --f->refs;
}
static void put_unused_fd(int fd)
{
    assert(fd==31); ++closed;
}
static struct sync_fence *__create_fence(struct msm_fb_data_type *mfd,
        struct msm_sync_pt_data *d, u32 kind, int *fd, int target)
{
    assert(d==&mfd->mdp_sync_pt_data && d->sync_mutex && created<2);
    struct sync_fence *p=&objects[created++];
    if (created==fail) return (struct sync_fence *)(intptr_t)-EMFILE;
    if (created==null_at) return NULL;
    *fd=30+created;
    *p=(struct sync_fence){*fd,(int)kind,1,(u32)target};
    return p;
}
static void sync_fence_install(struct sync_fence *f, int fd)
{
    assert(created==2 && f->fd==fd && f->refs==1);
    ++installed;
}

#include "handler.inc"

static unsigned trials;
static void run(int index, int panel, int marker, u32 threshold,
                u32 value, int pending, int error)
{
    struct panel_info info={{marker>0 ? 10000u : 0u}};
    struct msm_fb_data_type m = { .index=index, .panel={panel},
        .panel_info=marker<0 ? NULL : &info,
        .mdp_sync_pt_data={.timeline_value=(int)value,
                           .commit_cnt=pending,.threshold=threshold} };
    struct mdp_layer_commit_v1 commit={-1,-1,3};
    struct mdp_input_layer layers[3]={{{7}},{{-1}},{{error==5 ? 8 : 7}}};
    bool early = false;
#if defined(CONFIG_PACIFIC_BOARD) && !defined(BASELINE)
    early=index==0 && panel==MIPI_VIDEO_PANEL && marker>0 && threshold==2;
#endif
    fail=error<=2 ? error : 0;
    null_at=(error==3 || error==4) ? error-2 : 0;
    waits=created=installed=closed=0;
    memset(objects,0,sizeof(objects));
    acquire.refs=0;
    int rc=__handle_buffer_fences(&m,&commit,layers);
    ++trials;
    assert(waits==1 && !m.mdp_sync_pt_data.sync_mutex);
    if (error) {
        assert(rc==(error==5 ? -EINVAL : fail ? -EMFILE : -ENOMEM));
        assert(commit.release_fence==-1 && commit.retire_fence==-1);
        assert(!installed && !acquire.refs && !m.mdp_sync_pt_data.acq_fen_cnt);
        assert(!objects[0].refs && !objects[1].refs);
        assert(closed==(error==2 || error==4));
        return;
    }
    assert(!rc && created==2 && installed==2 && !closed && acquire.refs==2);
    assert(m.mdp_sync_pt_data.acq_fen_cnt==2);
    struct sync_fence *release=&objects[commit.release_fence-31];
    struct sync_fence *retire=&objects[commit.retire_fence-31];
    assert(release->kind==MDSS_MDP_RELEASE_FENCE && retire->kind==MDSS_MDP_RETIRE_FENCE);
    assert(release->target==value+threshold+(u32)pending);
    assert(retire->target==release->target-(early?1u:0u));
    /* Legacy sync_fence_merge keeps the point created last. */
    assert(objects[1].target==release->target);
    if (early) {
        assert(retire->fd<release->fd);
        assert(retire->target==value+(u32)pending+1);
    } else {
        assert(release->fd<retire->fd);
    }
}

int main(void)
{
    u32 timeline[]={0,12,INT_MAX-1u,INT_MAX,UINT_MAX-1u,UINT_MAX};
    for(int fb=0;fb<=1;fb++) for(int panel=0;panel<=2;panel++)
    for(int marker=-1;marker<=1;marker++) for(u32 threshold=1;threshold<=2;threshold++)
    for(unsigned v=0;v<sizeof(timeline)/sizeof(*timeline);v++) for(int pending=0;pending<4;pending++)
        run(fb,panel,marker,threshold,timeline[v],pending,0);
    for(int fb=0;fb<=1;fb++) {
        run(fb,MIPI_VIDEO_PANEL,1,2,12,0,1);
        run(fb,MIPI_VIDEO_PANEL,1,2,12,0,2);
        run(fb,MIPI_VIDEO_PANEL,1,2,12,0,5);
    }
#if defined(CONFIG_PACIFIC_BOARD) && !defined(BASELINE)
    run(0,MIPI_VIDEO_PANEL,1,2,12,0,3);
    run(0,MIPI_VIDEO_PANEL,1,2,12,0,4);
#endif
    printf("PASS %u atomic fence cases\n",trials);
    return 0;
}
