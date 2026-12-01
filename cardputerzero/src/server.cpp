#include "server.hpp"

#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "rtltcp.h"

namespace cz {

namespace {
constexpr size_t kQueue = 8u << 20;   // ~1.7 s at 2.4 MS/s

uint32_t nowMs(){
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
}  // namespace

RtlTcpServer::~RtlTcpServer(){
    stop();
}

bool RtlTcpServer::start(uint16_t port, Sdr* sdr){
    if (run_) return true;
    sdr_ = sdr;
    port_ = port;
    listen_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_ < 0) return false;
    int one = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(listen_, 1) != 0){
        close(listen_);
        listen_ = -1;
        return false;
    }
    q_.assign(kQueue, 0);
    head_ = size_ = 0;
    run_ = true;
    th_ = std::thread(&RtlTcpServer::loop, this);
    fprintf(stderr, "sp01: rtl_tcp listening on port %u\n", port);
    return true;
}

void RtlTcpServer::stop(){
    if (!run_) return;
    run_ = false;
    if (th_.joinable()) th_.join();
    if (listen_ >= 0) close(listen_);
    listen_ = -1;
    client_ = false;
}

void RtlTcpServer::push(const uint8_t* iq, size_t n){
    if (!client_) return;
    std::lock_guard<std::mutex> l(m_);
    if (n > q_.size() - size_){
        drops_++;   // the client is too slow: this buffer is lost
        return;
    }
    const size_t cap = q_.size();
    const size_t tail = (head_ + size_) % cap;
    const size_t first = n < cap - tail ? n : cap - tail;
    memcpy(&q_[tail], iq, first);
    if (n > first) memcpy(&q_[0], iq + first, n - first);
    size_ += n;
}

sp::ServerStatus RtlTcpServer::status(){
    sp::ServerStatus s;
    s.listening = run_;
    s.client = client_;
    s.port = port_;
    std::lock_guard<std::mutex> l(m_);
    const uint32_t t = nowMs();
    if (t - markMs_ >= 1000){
        mbps_ = markMs_ ? (sent_ - sentMark_) / 1e6f * 1000.0f / (t - markMs_) : 0.0f;
        sentMark_ = sent_;
        markMs_ = t;
    }
    s.mbps = client_ ? mbps_ : 0.0f;
    s.drops = drops_;
    snprintf(s.clientIp, sizeof(s.clientIp), "%s", clientIp_);
    snprintf(s.lastCmd, sizeof(s.lastCmd), "%s", lastCmd_);
    if (sdr_){
        const SdrState d = sdr_->state();
        s.freq = d.freq;
        s.rate = d.rate;
        s.gain = d.gain;
        s.bias = d.bias;
    }
    return s;
}

void RtlTcpServer::loop(){
    while (run_){
        pollfd p = {listen_, POLLIN, 0};
        if (poll(&p, 1, 200) <= 0) continue;
        sockaddr_in a{};
        socklen_t len = sizeof(a);
        const int fd = accept(listen_, reinterpret_cast<sockaddr*>(&a), &len);
        if (fd < 0) continue;
        {
            std::lock_guard<std::mutex> l(m_);
            inet_ntop(AF_INET, &a.sin_addr, clientIp_, sizeof(clientIp_));
            head_ = size_ = 0;
            lastCmd_[0] = 0;
        }
        fprintf(stderr, "sp01: rtl_tcp client %s\n", clientIp_);
        serve(fd);
        close(fd);
        client_ = false;
        fprintf(stderr, "sp01: rtl_tcp client gone\n");
    }
}

void RtlTcpServer::serve(int fd){
    uint8_t h[sp::kTcpHeaderBytes];
    const sp::DeviceInfo d = sdr_ ? sdr_->info() : sp::DeviceInfo();
    sp::tcpHeader(h, strcmp(d.tuner, "R828D") == 0 ? sp::kTunerR828D : 5u, static_cast<uint32_t>(d.gains.size()));
    if (send(fd, h, sizeof(h), MSG_NOSIGNAL) != static_cast<ssize_t>(sizeof(h))) return;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    client_ = true;
    sp::TcpCommandReader reader;
    uint8_t in[256];
    while (run_){
        bool pending;
        {
            std::lock_guard<std::mutex> l(m_);
            pending = size_ > 0;
        }
        pollfd p = {fd, static_cast<short>(POLLIN | (pending ? POLLOUT : 0)), 0};
        if (poll(&p, 1, pending ? 20 : 5) < 0) break;
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
        if (p.revents & POLLIN){
            const ssize_t n = recv(fd, in, sizeof(in), 0);
            if (n == 0) break;
            if (n > 0){
                reader.feed(in, static_cast<int>(n));
                sp::TcpCommand c;
                while (reader.next(&c)){
                    if (sdr_) sdr_->command(c.code, c.param);
                    std::lock_guard<std::mutex> l(m_);
                    snprintf(lastCmd_, sizeof(lastCmd_), "%s %u", sp::tcpCommandName(c.code), c.param);
                }
            }
        }
        if (p.revents & POLLOUT){
            std::lock_guard<std::mutex> l(m_);
            const size_t cap = q_.size();
            const size_t chunk = size_ < cap - head_ ? size_ : cap - head_;
            const ssize_t n = send(fd, &q_[head_], chunk, MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n > 0){
                head_ = (head_ + static_cast<size_t>(n)) % cap;
                size_ -= static_cast<size_t>(n);
                sent_ += static_cast<uint64_t>(n);
            }
        }
    }
}

}  // namespace cz
