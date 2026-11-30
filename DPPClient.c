#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0600
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#pragma comment(lib, "Ws2_32.lib")

#define MAX_LINE 1024

/* Read one CRLF-terminated protocol line. Returns 1, 0 (EOF), or -1. */
static int read_line(SOCKET s, char *out, size_t cap) {
    size_t n = 0;
    for (;;) {
        char ch;
        int r = recv(s, &ch, 1, 0);
        if (r <= 0) return r == 0 && n == 0 ? 0 : -1;
        if (ch == '\n') {
            if (n && out[n - 1] == '\r') --n;
            out[n] = '\0';
            return 1;
        }
        if (n + 1 >= cap) return -1;
        out[n++] = ch;
    }
}

static int send_all(SOCKET s, const char *buf, size_t len) {
    while (len) {
        int count = (int)(len > 16384 ? 16384 : len);
        int n = send(s, buf, count, 0);
        if (n == SOCKET_ERROR || n == 0) return -1;
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

static SOCKET connect_to(const char *host, const char *port) {
    struct addrinfo hints, *addresses = NULL, *p;
    SOCKET sock = INVALID_SOCKET;
    int err;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    err = getaddrinfo(host, port, &hints, &addresses);
    if (err != 0) {
        fprintf(stderr, "Address lookup failed: %d\n", err);
        return INVALID_SOCKET;
    }
    for (p = addresses; p; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock == INVALID_SOCKET) continue;
        if (connect(sock, p->ai_addr, (int)p->ai_addrlen) == 0) break;
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
    freeaddrinfo(addresses);
    return sock;
}

/* The server terminates all 210 multiline responses (including WATCH) with '.'. */
static int print_response(SOCKET sock) {
    char line[MAX_LINE];
    int r = read_line(sock, line, sizeof line);
    if (r != 1) return -1;
    puts(line);
    if (strncmp(line, "210 ", 4) == 0) {
        for (;;) {
            r = read_line(sock, line, sizeof line);
            if (r != 1) return -1;
            if (strcmp(line, ".") == 0) break;
            puts(line);
        }
    }
    return 0;
}

static int is_quit(const char *s) {
    const char *word = "QUIT";
    size_t i;
    for (i = 0; i < 4; ++i) {
        if (!s[i] || toupper((unsigned char)s[i]) != word[i]) return 0;
    }
    return s[4] == '\0';
}

int main(int argc, char **argv) {
    WSADATA wsa;
    SOCKET sock;
    char input[MAX_LINE];
    const char *port;
    int exit_code = EXIT_SUCCESS;

    if (argc < 2 || argc > 3) {
        fprintf(stderr, "Usage: %s <server-host> [port]\n", argv[0]);
        return EXIT_FAILURE;
    }
    port = argc == 3 ? argv[2] : "5050";
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup failed.\n");
        return EXIT_FAILURE;
    }
    sock = connect_to(argv[1], port);
    if (sock == INVALID_SOCKET) {
        fprintf(stderr, "Unable to connect to %s:%s (Winsock error %d).\n",
                argv[1], port, WSAGetLastError());
        WSACleanup();
        return EXIT_FAILURE;
    }
    printf("Connected to %s:%s\n", argv[1], port);
    if (print_response(sock) != 0) {
        fprintf(stderr, "Connection closed while reading greeting.\n");
        exit_code = EXIT_FAILURE;
        goto cleanup;
    }

    for (;;) {
        size_t n;
        int quitting;
        printf("DPP> ");
        fflush(stdout);
        if (!fgets(input, sizeof input, stdin)) break;
        n = strlen(input);
        if (n && input[n - 1] != '\n' && !feof(stdin)) {
            int ch;
            while ((ch = getchar()) != '\n' && ch != EOF) { }
            fprintf(stderr, "Command too long (maximum %d characters).\n", MAX_LINE - 3);
            continue;
        }
        while (n && (input[n - 1] == '\n' || input[n - 1] == '\r'))
            input[--n] = '\0';
        if (!n) continue;
        if (n > MAX_LINE - 3) {
            fprintf(stderr, "Command too long.\n");
            continue;
        }
        quitting = is_quit(input);
        input[n++] = '\r';
        input[n++] = '\n';
        if (send_all(sock, input, n) != 0) {
            fprintf(stderr, "Sending command failed (Winsock error %d).\n", WSAGetLastError());
            exit_code = EXIT_FAILURE;
            break;
        }
        if (print_response(sock) != 0) {
            fprintf(stderr, "Server disconnected or response was incomplete.\n");
            exit_code = EXIT_FAILURE;
            break;
        }
        if (quitting) break;
    }
cleanup:
    closesocket(sock);
    WSACleanup();
    return exit_code;
}
