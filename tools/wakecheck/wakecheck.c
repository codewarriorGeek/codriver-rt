/* Runs the voiced wake matcher (src/voiced/wake.c) on transcript lines from
 * stdin and prints, per line, "wake<TAB>request" or "-". Used to score the
 * wake-word clip tests from parakeet-cli output.
 *
 *   cc -O2 -o wakecheck tools/wakecheck/wakecheck.c src/voiced/wake.c
 */
#include <stdio.h>
#include <string.h>

#include "../../src/voiced/wake.h"

int main(void)
{
    char line[4096], req[4096];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (wake_match(line, req, sizeof req))
            printf("wake\t%s\n", req);
        else
            printf("-\n");
    }
    return 0;
}
