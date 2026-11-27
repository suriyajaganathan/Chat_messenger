#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_USERS 10
#define NAME_LEN 32
#define LINE_LEN 2048
#define DEFAULT_PORT 5050

typedef struct {
    int fd;
    int active;
    int receiver_started;
    char name[NAME_LEN];
    pthread_t receiver;
} Session;

static Session sessions[MAX_USERS];
static pid_t server_pid = -1;
static volatile sig_atomic_t shutting_down = 0;
static pthread_mutex_t output_lock = PTHREAD_MUTEX_INITIALIZER;

static void print_line(const char *s) {
    pthread_mutex_lock(&output_lock);
    printf("\n%s\n> ", s);
    fflush(stdout);
    pthread_mutex_unlock(&output_lock);
}

static int send_line(int fd, const char *line) {
    char buffer[LINE_LEN + 2];
    int n = snprintf(buffer, sizeof(buffer), "%s\n", line);
    if (n < 0 || (size_t)n >= sizeof(buffer)) return -1;
    size_t sent = 0;
    while (sent < (size_t)n) {
        ssize_t k = send(fd, buffer + sent, (size_t)n - sent, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        sent += (size_t)k;
    }
    return 0;
}

static void *receive_loop(void *arg) {
    Session *s = arg;
    char buffer[LINE_LEN + 1];
    while (!shutting_down && s->active) {
        ssize_t n = recv(s->fd, buffer, LINE_LEN, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        buffer[n] = '\0';
        pthread_mutex_lock(&output_lock);
        printf("\n[%s] %s", s->name, buffer);
        if (buffer[n - 1] != '\n') putchar('\n');
        printf("> ");
        fflush(stdout);
        pthread_mutex_unlock(&output_lock);
    }
    if (s->active && !shutting_down) {
        s->active = 0;
        close(s->fd);
        s->fd = -1;
        char message[100];
        snprintf(message, sizeof(message), "Connection for %s closed.", s->name);
        print_line(message);
    }
    return NULL;
}

static int connect_to_server(const char *host, int port) {
    char service[16];
    snprintf(service, sizeof(service), "%d", port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *result = NULL;
    int e = getaddrinfo(host, service, &hints, &result);
    if (e != 0) {
        fprintf(stderr, "Address error: %s\n", gai_strerror(e));
        return -1;
    }
    int fd = -1;
    for (struct addrinfo *p = result; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd >= 0 && connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(result);
    return fd;
}

static int valid_name(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n >= NAME_LEN) return 0;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

static void read_input(const char *prompt, char *out, size_t size) {
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(out, (int)size, stdin)) {
        out[0] = '\0';
        return;
    }
    out[strcspn(out, "\r\n")] = '\0';
}

static int find_session(const char *name) {
    for (int i = 0; i < MAX_USERS; ++i)
        if (sessions[i].active && strcmp(sessions[i].name, name) == 0) return i;
    return -1;
}

static int add_user(const char *host, int port) {
    char name[NAME_LEN];
    read_input("Enter username: ", name, sizeof(name));
    if (!valid_name(name)) {
        puts("Invalid username. Use 1-31 letters, digits, _ or -.");
        return -1;
    }
    if (find_session(name) >= 0) {
        puts("This username is already connected in this console.");
        return -1;
    }
    int slot = -1;
    for (int i = 0; i < MAX_USERS; ++i)
        if (!sessions[i].active) { slot = i; break; }
    if (slot < 0) { puts("Maximum of 10 simultaneous users reached."); return -1; }

    int fd = connect_to_server(host, port);
    if (fd < 0) { perror("Could not connect to server"); return -1; }
    char login[64];
    snprintf(login, sizeof(login), "LOGIN %s", name);
    if (send_line(fd, login) < 0) { perror("Login send failed"); close(fd); return -1; }

    Session *s = &sessions[slot];
    memset(s, 0, sizeof(*s));
    s->fd = fd;
    s->active = 1;
    snprintf(s->name, sizeof(s->name), "%s", name);
    if (pthread_create(&s->receiver, NULL, receive_loop, s) != 0) {
        perror("Could not start receiver");
        s->active = 0; close(fd); s->fd = -1; return -1;
    }
    s->receiver_started = 1;
    printf("Connected session created for %s.\n", name);
    return slot;
}

static int choose_user(void) {
    char name[NAME_LEN];
    read_input("Enter the username for this action: ", name, sizeof(name));
    int i = find_session(name);
    if (i < 0) puts("That user is not connected in this console.");
    return i;
}

static void send_command_to_user(void) {
    int i = choose_user();
    if (i < 0) return;
    char command[LINE_LEN];
    read_input("Enter server command (example: /users): ", command, sizeof(command));
    if (command[0] && send_line(sessions[i].fd, command) < 0)
        puts("Command could not be sent; connection may be closed.");
}

static void list_local_users(void) {
    puts("Connected users in this console:");
    int any = 0;
    for (int i = 0; i < MAX_USERS; ++i) {
        if (sessions[i].active) { printf(" - %s\n", sessions[i].name); any = 1; }
    }
    if (!any) puts(" (none)");
}

static void disconnect_user(void) {
    int i = choose_user();
    if (i < 0) return;
    Session *s = &sessions[i];
    send_line(s->fd, "/quit");
    shutdown(s->fd, SHUT_RDWR);
    if (s->receiver_started) pthread_join(s->receiver, NULL);
    if (s->active) close(s->fd);
    s->active = 0; s->fd = -1; s->receiver_started = 0;
    printf("Disconnected %s.\n", s->name);
}

static void start_server(void) {
    server_pid = fork();
    if (server_pid < 0) { perror("fork"); exit(1); }
    if (server_pid == 0) {
        FILE *log = fopen("server.log", "a");
        if (log) { dup2(fileno(log), STDOUT_FILENO); dup2(fileno(log), STDERR_FILENO); fclose(log); }
        execl("./server", "./server", "5050", (char *)NULL);
        perror("exec ./server");
        _exit(127);
    }
    printf("Started server process (PID %ld). Log: server.log\n", (long)server_pid);
    for (int attempt = 0; attempt < 30; ++attempt) {
        int fd = connect_to_server("127.0.0.1", DEFAULT_PORT);
        if (fd >= 0) { close(fd); puts("Server is accepting connections on 127.0.0.1:5050."); return; }
        struct timespec pause_time = {0, 200000000L};
        nanosleep(&pause_time, NULL);
    }
    puts("Server did not become ready. Check server.log; port 5050 may already be in use.");
}

static void stop_all(void) {
    shutting_down = 1;
    for (int i = 0; i < MAX_USERS; ++i) {
        if (sessions[i].active) shutdown(sessions[i].fd, SHUT_RDWR);
    }
    for (int i = 0; i < MAX_USERS; ++i) {
        if (sessions[i].receiver_started) pthread_join(sessions[i].receiver, NULL);
        if (sessions[i].active && sessions[i].fd >= 0) close(sessions[i].fd);
        sessions[i].active = 0;
    }
    if (server_pid > 0) {
        kill(server_pid, SIGTERM);
        waitpid(server_pid, NULL, 0);
        printf("Stopped server process %ld.\n", (long)server_pid);
    }
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    puts("========================================");
    puts("       SMARTCONNECT SINGLE CONSOLE");
    puts("========================================");
    puts("This console starts the local server and manages up to 10 TCP clients.");
    start_server();

    char choice[16];
    for (;;) {
        puts("\n--------------- MENU ----------------");
        puts("1. Connect a user");
        puts("2. List connected users in this console");
        puts("3. Send a server command as a user");
        puts("4. Disconnect a user");
        puts("5. Show server log");
        puts("0. Exit (disconnect users and stop server)");
        read_input("Choose: ", choice, sizeof(choice));
        if (!strcmp(choice, "1")) add_user("127.0.0.1", DEFAULT_PORT);
        else if (!strcmp(choice, "2")) list_local_users();
        else if (!strcmp(choice, "3")) send_command_to_user();
        else if (!strcmp(choice, "4")) disconnect_user();
        else if (!strcmp(choice, "5")) { puts("Recent server log:"); system("tail -n 20 server.log 2>/dev/null"); }
        else if (!strcmp(choice, "0")) break;
        else puts("Invalid choice.");
    }
    stop_all();
    puts("SmartConnect console closed.");
    return 0;
}
