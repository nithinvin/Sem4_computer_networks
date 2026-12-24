// TCP chat server (IPv4)
// Compile: gcc -Wall server.c -o server
// Run:     ./server [port]          (default port 8080)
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
    int port = argc > 1 ? atoi(argv[1]) : PORT;

    // 1. socket: AF_INET = IPv4, SOCK_STREAM = TCP
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return 1; }

    // Allow restarting immediately on the same port
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // 2. bind: attach the socket to a port on all network interfaces
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); return 1;
    }

    // 3. listen: start queueing incoming connections
    if (listen(server_fd, 1) < 0) { perror("listen"); return 1; }
    printf("Server listening on port %d...\n", port);

    // 4. accept: wait for a client; returns a NEW socket for that client
    struct sockaddr_in client;
    socklen_t len = sizeof(client);
    int client_fd = accept(server_fd, (struct sockaddr *)&client, &len);
    if (client_fd < 0) { perror("accept"); return 1; }
    printf("Client connected from %s:%d\n",
           inet_ntoa(client.sin_addr), ntohs(client.sin_port));
    printf("Type a message and press Enter (\"exit\" to quit).\n");

    // 5. send / recv
    const char *hello = "Hello from the server!\n";
    send(client_fd, hello, strlen(hello), MSG_NOSIGNAL);
    chat(client_fd, "Client");

    // 6. close
    close(client_fd);
    close(server_fd);
    printf("Chat ended.\n");
    return 0;
}
