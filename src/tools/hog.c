/*
 * hog: CPU load for the latency harness. Starts N threads that spin, at a
 * given priority, round-robin, for S seconds (0 = until killed).
 *
 *   hog [-n THREADS] [-p PRIO] [-s SECONDS]      (default 4 threads, prio 10)
 */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile unsigned long sink;

static void *spin(void *arg)
{
    (void)arg;
    for (;;)
        sink++;
    return NULL;
}

int main(int argc, char **argv)
{
    int n = 4, prio = 10, secs = 0;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "-n")) n = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-p")) prio = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-s")) secs = atoi(argv[i + 1]);
    }
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_RR);
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    pthread_attr_setschedparam(&at, &sp);
    for (int i = 0; i < n; i++) {
        pthread_t t;
        if (pthread_create(&t, &at, spin, NULL)) {
            perror("hog: pthread_create");
            return 1;
        }
    }
    printf("{\"ev\":\"hog\",\"threads\":%d,\"prio\":%d,\"policy\":\"rr\"}\n", n, prio);
    fflush(stdout);
    if (secs > 0) {
        sleep((unsigned)secs);
        return 0;
    }
    for (;;)
        pause();
}
