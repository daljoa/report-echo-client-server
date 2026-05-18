#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <thread>

namespace {

constexpr int kBufferSize = 4096;

void usage() {
    std::cerr << "syntax : echo-client <ip> <port>\n";
    std::cerr << "sample : echo-client 192.168.10.2 1234\n";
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

void receive_loop(int sock, std::atomic_bool& running) {
    char buffer[kBufferSize];

    while (running.load()) {
        ssize_t n = recv(sock, buffer, sizeof(buffer) - 1, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (running.load()) {
                std::cerr << "recv failed: " << std::strerror(errno) << '\n';
            }
            break;
        }
        if (n == 0) {
            std::cout << "\nserver disconnected\n";
            break;
        }

        buffer[n] = '\0';
        std::cout << "server: " << buffer;
        if (buffer[n - 1] != '\n') {
            std::cout << '\n';
        }
        std::cout.flush();
    }

    running.store(false);
}

}  // namespace

int main(int argc, char* argv[]) {
    signal(SIGPIPE, SIG_IGN);

    if (argc != 3) {
        usage();
        return 1;
    }

    uint16_t port = 0;
    if (!parse_port(argv[2], port)) {
        std::cerr << "invalid port: " << argv[2] << '\n';
        usage();
        return 1;
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        std::cerr << "socket failed: " << std::strerror(errno) << '\n';
        return 1;
    }

    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, argv[1], &server_addr.sin_addr) != 1) {
        std::cerr << "invalid ip: " << argv[1] << '\n';
        close(sock);
        return 1;
    }

    if (connect(sock, reinterpret_cast<sockaddr*>(&server_addr), sizeof(server_addr)) < 0) {
        std::cerr << "connect failed: " << std::strerror(errno) << '\n';
        close(sock);
        return 1;
    }

    std::cout << "connected to " << argv[1] << ':' << port << '\n';

    std::atomic_bool running{true};
    std::thread receiver(receive_loop, sock, std::ref(running));

    std::string line;
    while (running.load() && std::getline(std::cin, line)) {
        line.push_back('\n');
        if (!send_all(sock, line.data(), line.size())) {
            std::cerr << "send failed: " << std::strerror(errno) << '\n';
            break;
        }
    }

    running.store(false);
    shutdown(sock, SHUT_RDWR);
    close(sock);

    if (receiver.joinable()) {
        receiver.join();
    }

    return 0;
}
