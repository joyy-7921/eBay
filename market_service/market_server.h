#pragma once

#include <string>
#include <atomic>
#include <mutex>
#include <memory>
#include "auction_manager.h"
#include "udp_broadcaster.h"

class MarketServer {
public:
    MarketServer();
    void start();
    void stop();

private:
    int server_fd_ = -1;
    std::atomic<bool> running_{false};

    AuctionManager auction_mgr_;
    UdpBroadcaster broadcaster_;

    // Auth service connection
    int auth_fd_ = -1;
    std::mutex auth_mutex_;
    bool connect_to_auth();
    json verify_token_with_auth(const std::string& token);

    // Payment service connection
    int payment_fd_ = -1;
    std::mutex payment_mutex_;
    bool connect_to_payment();
    void trigger_payment(const std::string& item_id,
                         const std::string& buyer,
                         const std::string& seller,
                         double amount);

    // Client connection state
    struct ClientState {
        bool is_authenticated = false;
        std::string username;
        std::string role;
    };

    void handle_client(int client_fd);
};
