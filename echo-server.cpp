#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kBacklog = 16;
constexpr int kBufferSize = 4096;

struct Client {
    int fd;
    std::string address;
};

std::mutex g_clients_mutex;
std::vector<Client> g_clients;

void usage() {
    std::cerr << "syntax : echo-server <port> [-e [-b]]\n";
    std::cerr << "sample : echo-server 1234 -e -b\n";
}

bool parse_port(const char* text, uint16_t& port) {
    char* end = nullptr;
    errno = 0;
    long value = std::strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value <= 0 || value > 65535) {
        return false;
    }
    port = static_cast<uint16_t>(value);
    return true;
}

bool send_all(int fd, const char* data, size_t size) {
    size_t sent = 0;
    while (sent < size) {
        ssize_t n = send(fd, data + sent, size - sent, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

void remove_client(int client_fd) {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    g_clients.erase(
        std::remove_if(g_clients.begin(), g_clients.end(), [client_fd](const Client& client) {
            return client.fd == client_fd;
        }),
        g_clients.end());
}

void send_to_one(int client_fd, const char* data, size_t size) {
    if (!send_all(client_fd, data, size)) {
        std::cerr << "send failed to fd " << client_fd << ": " << std::strerror(errno) << '\n';
    }
}

void broadcast(int sender_fd, const char* data, size_t size) {
    std::vector<int> client_fds;
    {
        std::lock_guard<std::mutex> lock(g_clients_mutex);
        for (const Client& client : g_clients) {
            client_fds.push_back(client.fd);
        }
    }

    for (int fd : client_fds) {
        if (!send_all(fd, data, size)) {
            std::cerr << "send failed to fd " << fd << ": " << std::strerror(errno) << '\n';
            if (fd != sender_fd) {
                shutdown(fd, SHUT_RDWR);
            }
        }
    }
}

std::string make_client_address(const sockaddr_in& addr) {
    char ip[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
    return std::string(ip) + ":" + std::to_string(ntohs(addr.sin_port));
}

void handle_client(int client_fd, std::string client_address, bool echo_enabled, bool broadcast_enabled) {
    char buffer[kBufferSize];
    std::cout << "client connected: " << client_address << '\n';

    while (true) {
        ssize_t n = recv(client_fd, buffer, sizeof(buffer) - 1, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "recv failed from " << client_address << ": " << std::strerror(errno) << '\n';
            break;
        }
        if (n == 0) {
            break;
        }

        buffer[n] = '\0';
        std::cout << client_address << ": " << buffer;
        if (buffer[n - 1] != '\n') {
            std::cout << '\n';
        }
        std::cout.flush();

        if (echo_enabled && broadcast_enabled) {
            broadcast(client_fd, buffer, static_cast<size_t>(n));
        } else if (echo_enabled) {
            send_to_one(client_fd, buffer, static_cast<size_t>(n));
        }
    }

    remove_client(client_fd);
    close(client_fd);
    std::cout << "client disconnected: " << client_address << '\n';
}

}  // namespace

int main(int argc, char* argv[]) {
    signal(SIGPIPE, SIG_IGN);

    if (argc < 2 || argc > 4) {
        usage();
        return 1;
    }

    uint16_t port = 0;
    if (!parse_port(argv[1], port)) {
        std::cerr << "invalid port: " << argv[1] << '\n';
        usage();
        return 1;
    }

    bool echo_enabled = false;
    bool broadcast_enabled = false;
    for (int i = 2; i < argc; ++i) {
        std::string option = argv[i];
        if (option == "-e") {
            echo_enabled = true;
        } else if (option == "-b") {
            broadcast_enabled = true;
        } else {
            std::cerr << "unknown option: " << option << '\n';
            usage();
            return 1;
        }
    }

    if (broadcast_enabled && !echo_enabled) {
        std::cerr << "-b option requires -e\n";
        usage();
        return 1;
    }

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        std::cerr << "socket failed: " << std::strerror(errno) << '\n';
        return 1;
    }

    int reuse = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        std::cerr << "setsockopt failed: " << std::strerror(errno) << '\n';
        close(server_fd);
        return 1;
    }

    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    server_addr.sin_port = htons(port);

    if (bind(server_fd, reinterpret_cast<sockaddr*>(&server_addr), sizeof(server_addr)) < 0) {
        std::cerr << "bind failed: " << std::strerror(errno) << '\n';
        close(server_fd);
        return 1;
    }

    if (listen(server_fd, kBacklog) < 0) {
        std::cerr << "listen failed: " << std::strerror(errno) << '\n';
        close(server_fd);
        return 1;
    }

    std::cout << "echo-server listening on port " << port;
    if (echo_enabled) {
        std::cout << " echo=on";
    }
    if (broadcast_enabled) {
        std::cout << " broadcast=on";
    }
    std::cout << '\n';

    while (true) {
        sockaddr_in client_addr{};
        socklen_t client_addr_len = sizeof(client_addr);
        int client_fd = accept(server_fd, reinterpret_cast<sockaddr*>(&client_addr), &client_addr_len);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "accept failed: " << std::strerror(errno) << '\n';
            break;
        }

        std::string client_address = make_client_address(client_addr);
        {
            std::lock_guard<std::mutex> lock(g_clients_mutex);
            g_clients.push_back({client_fd, client_address});
        }

        std::thread worker(handle_client, client_fd, client_address, echo_enabled, broadcast_enabled);
        worker.detach();
    }

    close(server_fd);
    return 0;
}
