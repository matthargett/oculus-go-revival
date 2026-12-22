// SPDX-License-Identifier: GPL-2.0-only
// Bounded numeric trace for the RAM compositor. Never copy an arbitrary
// ftrace row, task name, pointer, command flags or fence name to shell.
static int kgsl_compact_row(const char *line, char *out, size_t size) {
    int n;
    if (strstr(line, "LOST ") && strstr(line, "EVENTS")) {
        n = snprintf(out, size, "trace=lost\n");
        return n > 0 && (size_t)n < size ? n : -1;
    }
    const char *br = strstr(line, "] ");
    const char *end = br ? strstr(br, ": ") : NULL;
    if (!end)
        return -2;
    const char *stamp = end;
    while (stamp > br && ((stamp[-1] >= '0' && stamp[-1] <= '9') || stamp[-1] == '.'))
        --stamp;
    int width = (int)(end - stamp);
    if (width < 3 || width > 24)
        return -1;
    const char *ev = end+2;
    unsigned context, priority, ts, depth, ring;
    unsigned long long ticks, second, begin, retire;
    unsigned us;

    if (!strncmp(ev, "adreno_cmdbatch_", sizeof("adreno_cmdbatch_")-1)) {
        char kind[16];
        if (sscanf(ev, "adreno_cmdbatch_%15[a-z]: ctx=%u ctx_prio=%u ts=%u",
                   kind, &context, &priority, &ts) != 4)
            return -1;
        if (!strcmp(kind, "queued")) {
            const char *q = strstr(ev, " queued=");
            const char *start = br;
            while (start > line && *start != '[')
                --start;
            while (start > line && start[-1] == ' ')
                --start;
            const char *tid = start;
            while (tid > line && tid[-1] >= '0' && tid[-1] <= '9')
                --tid;
            if (!q || sscanf(q," queued=%u",&depth)!=1 || tid == start || start-tid>8)
                return -1;
            n = snprintf(out, size, "KQ %.*s %u %u %u %.*s %u\n", width, stamp, context,
                         ts, priority, (int)(start-tid), tid, depth);
        } else if (!strcmp(kind, "submitted")) {
            const char *q = strstr(ev, " inflight=");
            const char *t = strstr(ev, " ticks=");
            if (!q || !t || sscanf(q," inflight=%u",&depth)!=1 ||
                sscanf(t," ticks=%llu time=%llu.%u rb_id=%u",&ticks,&second,&us,&ring)!=4 ||
                us > 999999 || second > 1000000000ULL)
                return -1;
            // Downstream kernel emits raw decimal microseconds after the dot,
            // with no zero padding. Do not convert this field as a float.
            n = snprintf(out,size,"KS %.*s %u %u %u %llu %llu %u %u\n", width,stamp,context,
                         ts,priority,ticks,second*1000000ULL+us,ring,depth);
        } else if (!strcmp(kind, "retired")) {
            const char *t = strstr(ev, " start=");
            if (!t || sscanf(t, " start=%llu retire=%llu rb_id=%u",&begin,&retire,&ring)!=3)
                return -1;
            n = snprintf(out,size,"KR %.*s %u %u %u %llu %llu %u %d\n", width,stamp,context,
                         ts,priority,begin,retire,ring,strstr(ev," recovery=none ")==NULL);
        } else {
            return -2;
        }
    } else if (!strncmp(ev,"cpu_frequency: ",sizeof("cpu_frequency: ")-1)) {
        unsigned khz, core;
        if (sscanf(ev,"cpu_frequency: state=%u cpu_id=%u",&khz,&core)!=2)
            return -1;
        n = snprintf(out,size,"%.*s: cpu_frequency: state=%u cpu_id=%u\n",width,stamp,khz,core);
    } else if (!strncmp(ev,"bcl_",4) || !strncmp(ev,"thermal_",8) ||
               !strncmp(ev,"sched_cpu_hotplug:",18) || !strncmp(ev,"cpu_frequency_limits:",21)) {
        // Power event identifiers and integer fields only.
        size_t k = strspn(ev,"abcdefghijklmnopqrstuvwxyz0123456789_");
        if (!k || k > 64 || ev[k]!=':')
            return -2;
        n = snprintf(out,size,"%.*s: %.*s:",width,stamp,(int)k,ev);
        if (n <= 0 || (size_t)n >= size)
            return -1;
        for (const char *a = ev + k; (a = strchr(a,'=')) != NULL;) {
            const char *key = a;
            while (key > ev+k && ((key[-1]>='a' && key[-1]<='z') || key[-1]=='_'))
                --key;
            ++a;
            int digits = (int)strspn(a,"0123456789-");
            if (!digits || digits > 20 || key == a-1 || a-key>40)
                continue;
            int m = snprintf(out+n,size-(size_t)n," %.*s",(int)(a-key)+digits,key);
            if (m<=0 || (size_t)m>=size-(size_t)n)
                return -1;
            n += m;
        }
        if ((size_t)n+1>=size)
            return -1;
        out[n++]='\n';
    } else {
        return -2;
    }
    return n > 0 && (size_t)n < size ? n : -1;
}
