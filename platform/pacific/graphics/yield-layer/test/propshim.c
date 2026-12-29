// SPDX-License-Identifier: Apache-2.0
// A stand-in for Android's property reading, for the rig only: the rig has no property service, so there the
// layer's __system_property_get finds nothing. Preloaded into a test run (LD_PRELOAD), this answers
// debug.go.yield.<key> from the file PROPSHIM_FILE names, which holds <key>=<value> tokens as the layer's control
// file does (test/yieldtest.cpp writes both). The file is read at every call, so a test changes a "property" while
// the program runs. Every call for such a name is written to stderr, so a test can count the layer's property
// reads. Any other name, and a key the file does not have, is not set. This is not Android's property service: it
// shows which names the layer asks for, when, and what it does with the answers.
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

__attribute__((visibility("default"))) int __system_property_get(const char *name, char *value) {
    static const char prefix[] = "debug.go.yield.";
    value[0] = 0;
    if (strncmp(name, prefix, sizeof prefix - 1)) return 0;
    const char *key = name + sizeof prefix - 1, *file = getenv("PROPSHIM_FILE");
    char text[600] = "";
    int fd = file ? open(file, O_RDONLY | O_CLOEXEC) : -1;
    if (fd >= 0) {
        ssize_t n = read(fd, text, sizeof text - 1);
        text[n > 0 ? n : 0] = 0;
        close(fd);
    }
    size_t len = strlen(key);
    char *save = NULL;
    for (char *tok = strtok_r(text, " \t\r\n", &save); tok; tok = strtok_r(NULL, " \t\r\n", &save))
        if (!strncmp(tok, key, len) && tok[len] == '=') snprintf(value, 92, "%s", tok + len + 1);   // PROP_VALUE_MAX
    char line[256];
    int k = snprintf(line, sizeof line, "[propshim %d] get %s -> \"%s\"\n", (int)getpid(), name, value);
    if (k > 0) (void)!write(2, line, (size_t)k < sizeof line ? (size_t)k : sizeof line - 1);
    return (int)strlen(value);
}
