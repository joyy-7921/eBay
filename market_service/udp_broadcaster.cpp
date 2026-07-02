#include "udp_broadcaster.h"
#include "../common/config.h"

#include <iostream>
#include <cstring>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

UdpBroadcaster::UdpBroadcaster() {
    udp_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp_fd_ < 0) {
        std::cerr << "[UDP] Failed to create UDP socket\n";
    }
}

UdpBroadcaster::~UdpBroadcaster() {
    if (udp_fd_ >= 0) close(udp_fd_);
}

void UdpBroadcaster::register_watcher(const std::string& item_id,
                                       const std::string& client_ip,
                                       int client_port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(client_port);
    inet_pton(AF_INET, client_ip.c_str(), &addr.sin_addr);

    std::lock_guard<std::mutex> lock(watchers_mutex_);
    watchers_[item_id].push_back(addr);

    std::cout << "[UDP] Registered watcher for " << item_id
              << " at " << client_ip << ":" << client_port << "\n";
}

void UdpBroadcaster::register_global_watcher(const std::string& client_ip,
                                              int client_port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(client_port);
    inet_pton(AF_INET, client_ip.c_str(), &addr.sin_addr);

    std::lock_guard<std::mutex> lock(watchers_mutex_);
    global_watchers_.push_back(addr);

    std::cout << "[UDP] Registered global watcher at "
              << client_ip << ":" << client_port << "\n";
}

void UdpBroadcaster::broadcast(const std::string& item_id, double price,
                                const std::string& bidder, int time_remaining) {
    if (udp_fd_ < 0) return;

    std::lock_guard<std::mutex> lock(watchers_mutex_);

    // Increment sequence number
    uint64_t seq = ++seq_numbers_[item_id];

    json msg = {
        {"type", "price_update"},
        {"item_id", item_id},
        {"current_price", price},
        {"highest_bidder", bidder},
        {"time_remaining_sec", time_remaining},
        {"seq", seq}
    };

    std::string payload = msg.dump();

    // Collect all target addresses
    std::vector<sockaddr_in*> targets;

    auto it = watchers_.find(item_id);
    if (it != watchers_.end()) {
        for (auto& addr : it->second) {
            targets.push_back(&addr);
        }
    }
    for (auto& addr : global_watchers_) {
        targets.push_back(&addr);
    }

    // Send to all watchers (non-blocking, best-effort)
    for (auto* addr : targets) {
        sendto(udp_fd_, payload.c_str(), payload.size(), 0,
               (sockaddr*)addr, sizeof(sockaddr_in));
    }

    if (!targets.empty()) {
        std::cout << "[UDP] Broadcast price update: " << item_id
                  << " -> $" << price << " (seq: " << seq
                  << ", sent to " << targets.size() << " watchers)\n";
    }
}
