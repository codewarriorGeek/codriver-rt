/*
 * ask: send a typed request to brain, exactly as voiced sends a spoken one.
 *
 *   ask "how long can I still drive?"      (brain on 127.0.0.1:47400)
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s \"request\"\n", argv[0]);
        return 2;
    }
    char text[900], msg[1024];
    size_t k = 0;
    for (int i = 1; i < argc; i++) {
        if (i > 1 && k < sizeof text - 1)
            text[k++] = ' ';
        for (const char *p = argv[i]; *p && k < sizeof text - 1; p++)
            if (*p != '"' && *p != '\\' && (unsigned char)*p >= 0x20)
                text[k++] = *p;
    }
    text[k] = '\0';
    int n = snprintf(msg, sizeof msg, "{\"ev\":\"command\",\"via\":\"typed\",\"text\":\"%s\"}", text);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(47400);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd < 0 || sendto(fd, msg, (size_t)n, 0, (struct sockaddr *)&a, sizeof a) != n) {
        perror("ask");
        return 1;
    }
    close(fd);
    return 0;
}
