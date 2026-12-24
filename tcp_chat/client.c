// TCP chat client (IPv4)
// Compile: gcc -Wall client.c -o client
// Run:     ./client [server_ip] [port]   (default 127.0.0.1 8080)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define PORT 8080
#define BUF_SIZE 1024

// Send and receive until either side types "exit" or disconnects
void chat(int sock, const char *peer)
{
    char buf[BUF_SIZE];
    struct pollfd fds[2] = {
        { .fd = STDIN_FILENO, .events = POLLIN },   // keyboard
        { .fd = sock,         .events = POLLIN }    // network
    };

    while (1) {
        // Sleep until the keyboard or the socket has data
        if (poll(fds, 2, -1) < 0) { perror("poll"); return; }

        if (fds[1].revents) {                       // message from peer
            ssize_t n = recv(sock, buf, sizeof(buf) - 1, 0);
            if (n < 0) { perror("recv"); return; }
            if (n == 0) { printf("%s disconnected.\n", peer); return; }
            buf[n] = '\0';
            printf("%s: %s", peer, buf);
            fflush(stdout);
        }

        if (fds[0].revents) {                       // we typed something
            ssize_t n = read(STDIN_FILENO, buf, sizeof(buf) - 1);
            if (n <= 0) return;                     // Ctrl+D
            buf[n] = '\0';
            if (strcmp(buf, "exit\n") == 0) return;
            if (send(sock, buf, n, MSG_NOSIGNAL) < 0) { perror("send"); return; }
        }
    }
}

int main(int argc, char *argv[])
{
    const char *ip = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : PORT;

    // 1. socket: AF_INET = IPv4, SOCK_STREAM = TCP
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) { perror("socket"); return 1; }

    // 2. connect: reach the server (the OS picks our own port)
    struct sockaddr_in server = {0};
    server.sin_family = AF_INET;
    server.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &server.sin_addr) != 1) {
        fprintf(stderr, "Invalid IPv4 address: %s\n", ip); return 1;
    }
    if (connect(sock, (struct sockaddr *)&server, sizeof(server)) < 0) {
        perror("connect"); return 1;
    }
    printf("Connected to %s:%d\n", ip, port);
    printf("Type a message and press Enter (\"exit\" to quit).\n");

    // 3. send / recv
    chat(sock, "Server");

    // 4. close
    close(sock);
    printf("Chat ended.\n");
    return 0;
}
