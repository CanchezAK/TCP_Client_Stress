/*
 tcp_client.c
 Включите режим GG, раскомментировав:
   #define ENABLE_GG_MODE
*/
#define ENABLE_GG_MODE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <ctype.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <conio.h>
#include <io.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <unistd.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#endif

#define BUF_SIZE 4096

/* === Опция: включите, раскомментировав следующую строку === */
/* #define ENABLE_GG_MODE */

/* Флаг завершения по SIGINT */
static volatile sig_atomic_t stop_requested = 0;
static void handle_sigint(int sig) { (void)sig; stop_requested = 1; }

static void print_socket_error(const char *label) {
#ifdef _WIN32
    int err = WSAGetLastError();
    fprintf(stderr, "%s: WSA error %d\n", label, err);
#else
    perror(label);
#endif
}

#ifdef _WIN32
static long long now_ms(void) {
    FILETIME ft;
    ULARGE_INTEGER uli;
    GetSystemTimeAsFileTime(&ft);
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    return (long long)(uli.QuadPart / 10000ULL);
}
#else
static long long now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000LL + (long long)(tv.tv_usec / 1000);
}
#endif

int main(int argc, char *argv[]) {
    if (argc != 5) {
        fprintf(stderr, "Usage: %s <server_ip> <port> <terminator> <message>\n", argv[0]);
        return EXIT_FAILURE;
    }

    const char *server_ip = argv[1];
    const char *port = argv[2];
    const char *terminator = argv[3];
    const char *initial_msg = argv[4];

    /* Устанавливаем обработчик SIGINT */
#ifdef _WIN32
    signal(SIGINT, handle_sigint);
#else
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
#endif

#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        print_socket_error("WSAStartup");
        return EXIT_FAILURE;
    }
#endif

    struct addrinfo hints = {0}, *res;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int err = getaddrinfo(server_ip, port, &hints, &res);
    if (err) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(err));
#ifdef _WIN32
        WSACleanup();
#endif
        return EXIT_FAILURE;
    }

    int sock = -1;
    for (struct addrinfo *p = res; p; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock < 0) continue;
        if (connect(sock, p->ai_addr, (int)p->ai_addrlen) == 0) break;
    #ifdef _WIN32
        closesocket(sock);
    #else
        close(sock);
    #endif
        sock = -1;
    }
    freeaddrinfo(res);

    if (sock < 0) {
        print_socket_error("connect");
#ifdef _WIN32
        WSACleanup();
#endif
        return EXIT_FAILURE;
    }

#ifndef ENABLE_GG_MODE
    FILE *hexfile = fopen("output.hex", "w");
    if (!hexfile) {
        perror("fopen output.hex");
    #ifdef _WIN32
        closesocket(sock);
        WSACleanup();
    #else
        close(sock);
    #endif
        return EXIT_FAILURE;
    }
#else
    FILE *hexfile = NULL;
#endif

        if (send(sock, initial_msg, (int)strlen(initial_msg), 0) < 0) {
        print_socket_error("send");
#ifndef ENABLE_GG_MODE
        fclose(hexfile);
#endif
    #ifdef _WIN32
        closesocket(sock);
        WSACleanup();
    #else
        close(sock);
    #endif
        return EXIT_FAILURE;
    }

    printf("Client connected to %s:%s\n", server_ip, port);
    printf("Running until Ctrl+C (SIGINT)...\n");

    char sendbuf[BUF_SIZE];
    fd_set fds;
    int maxfd = sock;

    size_t total_bytes_received = 0;
    size_t total_packets_received = 0;

#ifdef ENABLE_GG_MODE
    /* аккумулятор для фрагментов */
    unsigned char *acc = NULL;
    size_t acc_len = 0, acc_cap = 0;

    size_t gg_count = 0;
    long long last_ms = 0;
    int have_last = 0;
#endif

    /* Главный цикл: выполняем до SIGINT */
    while (!stop_requested) {
        FD_ZERO(&fds);
        FD_SET(sock, &fds);

#ifdef _WIN32
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 100000; /* 100 ms */
        int ret = select(0, &fds, NULL, NULL, &tv);
#else
        FD_SET(STDIN_FILENO, &fds);
        maxfd = sock > STDIN_FILENO ? sock : STDIN_FILENO;
        int ret = select(maxfd + 1, &fds, NULL, NULL, NULL);
#endif
        if (ret < 0) {
            if (errno == EINTR) {
                /* прерывание сигналом — проверяем флаг и выходим если требуется */
                if (stop_requested) break;
                else continue;
            }
            print_socket_error("select");
            break;
        }

#ifdef _WIN32
        if (_kbhit()) {
            int r = _read(_fileno(stdin), sendbuf, BUF_SIZE);
            if (r < 0) {
                perror("read stdin");
                break;
            }
            if (r == 0) {
                /* EOF from stdin: закрываем только send-side, продолжаем принимать */
                printf("EOF from stdin, closing send-side\n");
                shutdown(sock, SD_SEND);
            } else {
                if (send(sock, sendbuf, r, 0) < 0) {
                    print_socket_error("send");
                    break;
                }
            }
        }
#else
        if (FD_ISSET(STDIN_FILENO, &fds)) {
            ssize_t r = read(STDIN_FILENO, sendbuf, BUF_SIZE);
            if (r < 0) {
                perror("read stdin");
                break;
            }
            if (r == 0) {
                /* EOF from stdin: закрываем только send-side, продолжаем принимать */
                printf("EOF from stdin, closing send-side\n");
                shutdown(sock, SHUT_WR);
            } else {
                if (send(sock, sendbuf, (int)r, 0) < 0) {
                    print_socket_error("send");
                    break;
                }
            }
        }
#endif

        if (FD_ISSET(sock, &fds)) {
            unsigned char recvbuf[BUF_SIZE + 1];
            int r = recv(sock, (char *)recvbuf, BUF_SIZE, 0);
            if (r < 0) {
                print_socket_error("recv");
                break;
            }
            if (r == 0) {
                printf("Server closed connection\n");
                break;
            }

            total_bytes_received += (size_t)r;
            total_packets_received++;

#ifndef ENABLE_GG_MODE
            /* Оригинальное поведение — вывод в stdout + запись hex */
            fwrite(recvbuf, 1, r, stdout);
            fflush(stdout);

            for (int i = 0; i < r; ++i) {
                fprintf(hexfile, "%02X", recvbuf[i]);
                if ((i + 1) % 16 == 0) fprintf(hexfile, "\n");
                else fprintf(hexfile, " ");
            }
            fprintf(hexfile, "\n");
            fflush(hexfile);

            /* Информируем, если встретился terminator (но не завершаем) */
            recvbuf[r] = '\0';
            if (strstr((char *)recvbuf, terminator) != NULL) {
                printf("\n[Info] Terminator '%s' observed (continuing).\n", terminator);
            }
#else
            /* Режим GG: не выводим/не сохраняем данные, только буферизация для поиска GG[digits]* */
            if (acc_len + (size_t)r > acc_cap) {
                size_t newcap = acc_cap ? acc_cap * 2 : 4096;
                while (newcap < acc_len + (size_t)r) newcap *= 2;
                unsigned char *tmp = realloc(acc, newcap);
                if (!tmp) {
                    perror("realloc");
                    break;
                }
                acc = tmp;
                acc_cap = newcap;
            }
            memcpy(acc + acc_len, recvbuf, r);
            acc_len += (size_t)r;

            /* Поиск всех вхождений GG (включая те, что пересекают границы recv) */
            size_t pos = 0;
            while (pos + 1 < acc_len) {
                if (acc[pos] == 'G' && acc[pos + 1] == 'G') {
                    /* продвигаем j через цифры (если есть) */
                    size_t j = pos + 2;
                    while (j < acc_len && isdigit((unsigned char)acc[j])) j++;

                    /* отправляем start128 */
                    const char *cmd = "start128";
                    if (send(sock, cmd, (int)strlen(cmd), 0) < 0) {
                        print_socket_error("send start128");
                        goto cleanup;
                    }

                    /* время в миллисекундах */
                    long long now = now_ms();
                    if (!have_last) {
                        printf("GG packet #1 received. (first)\n");
                        have_last = 1;
                    } else {
                        double delta_ms = (double)(now - last_ms);
                        printf("GG packet #%zu received. Interval since last: %.3f ms\n", gg_count + 1, delta_ms);
                    }
                    last_ms = now;
                    gg_count++;
                    fflush(stdout);

                    /* удаляем обработанную часть буфера (до j) */
                    if (j < acc_len) {
                        memmove(acc, acc + j, acc_len - j);
                        acc_len -= j;
                        pos = 0; /* начинаем поиск заново */
                    } else {
                        acc_len = 0;
                        pos = 0;
                    }
                    continue;
                } else {
                    pos++;
                }
            }

            /* Проверяем terminator в текущем фрагменте и сообщаем (не завершаем) */
            recvbuf[r] = '\0';
            if (strstr((char *)recvbuf, terminator) != NULL) {
                printf("\n[Info] Terminator '%s' observed (continuing).\n", terminator);
            }
#endif
        }
    } /* конец while (!stop_requested) */

cleanup:
    printf("\nShutting down (SIGINT or error). Summary:\n");
    printf("  Total bytes received: %zu\n", total_bytes_received);
    printf("  Total recv calls:     %zu\n", total_packets_received);
#ifdef ENABLE_GG_MODE
    printf("  GG events detected:   %zu\n", gg_count);
    free(acc);
#endif

#ifndef ENABLE_GG_MODE
    fclose(hexfile);
#endif
#ifdef _WIN32
    closesocket(sock);
    WSACleanup();
#else
    close(sock);
#endif
    return EXIT_SUCCESS;
}
