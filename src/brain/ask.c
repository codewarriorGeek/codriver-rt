/*
 * ask: send a typed request to brain, exactly as voiced sends a spoken one
 * (a JSON event on the codriver/brain channel).
 *
 *   ask "how long can I still drive?"
 *   ask --burn N      latency-harness load: the running brain generates N answers
 *                     back to back (nothing is spoken)
 *   ask --probe N     make the running brain run its security probe N times
 *                     (results in brain's log; see probe() in brain.cpp)
 */
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "../ipc/codriver_ipc.h"

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s \"request\"\n", argv[0]);
        return 2;
    }
    char text[900];
    size_t k = 0;
    for (int i = 1; i < argc; i++) {
        if (i > 1 && k < sizeof text - 1)
            text[k++] = ' ';
        for (const char *p = argv[i]; *p && k < sizeof text - 1; p++)
            if (*p != '"' && *p != '\\' && (unsigned char)*p >= 0x20)
                text[k++] = *p;
    }
    text[k] = '\0';
    brain_msg_t m;
    m.type = BRAIN_MSG_EVENT;
    int n;
    if (argc == 3 && !strcmp(argv[1], "--probe"))
        n = snprintf(m.json, sizeof m.json, "{\"ev\":\"probe\",\"n\":\"%d\"}", atoi(argv[2]));
    else if (argc == 3 && !strcmp(argv[1], "--burn"))
        n = snprintf(m.json, sizeof m.json, "{\"ev\":\"burn\",\"n\":\"%d\"}", atoi(argv[2]));
    else
        n = snprintf(m.json, sizeof m.json, "{\"ev\":\"command\",\"via\":\"typed\",\"text\":\"%s\"}", text);
    m.len = (uint16_t)n;
    int coid = name_open(BRAIN_NAME, 0);
    if (coid < 0 || MsgSend(coid, &m, offsetof(brain_msg_t, json) + m.len, NULL, 0) == -1) {
        fprintf(stderr, "ask: %s: %s\n", BRAIN_NAME, strerror(errno));
        return 1;
    }
    name_close(coid);
    return 0;
}
