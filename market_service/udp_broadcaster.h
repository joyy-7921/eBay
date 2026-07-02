#pragma once

#include <string>
#include <unordered_map>
#include <vector>
#include <mutex>
#include <atomic>
#include <netinet/in.h>

class UdpBroadcaster {
public:
    UdpBroadcaster();
    ~UdpBroadcaster();

    // Register a client to receive updates for an item
    void register_watcher(const std::string& item_id,
                          const std::string& client_ip, int client_port);

    // Register a client for ALL items (general watcher)
    void register_global_watcher(const std::string& client_ip, int client_port);

    // Broadcast price update for an item
    void broadcast(const std::string& item_id, double price,
                   const std::string& bidder, int time_remaining);

private:
    int udp_fd_ = -1;

    // item_id -> list of watcher addresses
    std::unordered_map<std::string, std::vector<sockaddr_in>> watchers_;
    std::mutex watchers_mutex_;

    // Global watchers (get all updates)
    std::vector<sockaddr_in> global_watchers_;

    // Sequence number per item
    std::unordered_map<std::string, uint64_t> seq_numbers_;
};
