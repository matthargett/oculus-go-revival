// Parser of the pad-mode line.
#include "padsim.h"

#include <string.h>

static bool allowed(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c && strchr(":,.= -", c));
}

static const char *parse_options(char *text, struct pad_request *pad) {
    char *save = NULL;
    for (char *option = strtok_r(text, ",", &save); option; option = strtok_r(NULL, ",", &save)) {
        if (!strcmp(option, "sys")) pad->options |= OPT_SYS;
        else if (!strcmp(option, "click")) pad->options |= OPT_CLICK;
        else if (!strcmp(option, "realname")) pad->options |= OPT_REALNAME;
        else if (!strncmp(option, "hz=", 3)) {
            unsigned hz = 0;
            const char *digit = option + 3;
            if (!*digit) return "hz";
            for (; *digit; digit++) {
                if (*digit < '0' || *digit > '9' || hz > 1000) return "hz";
                hz = hz * 10 + (unsigned)(*digit - '0');
            }
            if (hz < 1 || hz > 1000) return "hz";
            pad->hz = hz;
        } else return "option";
    }
    return NULL;
}

static const char *parse_pad(char *token, struct pad_request *pad) {
    char *timeline = strchr(token, ':'), *options = NULL;
    if (timeline) {
        *timeline++ = 0;
        options = strchr(timeline, ':');
        if (options) *options++ = 0;
    }
    pad->device = find_device(token);
    if (!pad->device) return "device";
    pad->timeline = TL_FULL;
    pad->options = 0;
    pad->hz = 250;
    if (timeline && *timeline) {
        unsigned i = 0;
        while (i < TL_COUNT && strcmp(timeline, timeline_names[i])) i++;
        if (i == TL_COUNT) return "timeline";
        pad->timeline = (enum timeline)i;
    }
    return options ? parse_options(options, pad) : NULL;
}

const char *parse_mode(const char *line, size_t size, struct pad_mode *mode) {
    char text[128];
    mode->count = 0;
    if (size && line[size - 1] == '\n') size--;
    if (!size) return "empty";
    if (size > 127) return "too-long";
    for (size_t i = 0; i < size; i++)
        if (!allowed(line[i])) return "character";
    memcpy(text, line, size);
    text[size] = 0;
    if (!strcmp(text, "off")) return NULL;

    // Tokens are split here and options inside parse_pad; each walk
    // keeps its own place.
    char *tokens[SLOTS];
    unsigned count = 0;
    char *save = NULL;
    for (char *token = strtok_r(text, " ", &save); token; token = strtok_r(NULL, " ", &save)) {
        if (count == SLOTS) return "too-many";
        tokens[count++] = token;
    }
    if (!count) return "empty";
    for (unsigned i = 0; i < count; i++) {
        const char *reason = parse_pad(tokens[i], &mode->pads[i]);
        if (reason) return reason;
    }
    mode->count = count;
    return NULL;
}
