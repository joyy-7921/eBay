#pragma once

#include <string>
#include <atomic>
#include <thread>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

class AuctionClient {
public:
    AuctionClient();
    ~AuctionClient();

    void run();

private:
    // Auth connection
    int auth_fd_ = -1;
    bool connect_to_auth();

    // Market connection
    int market_fd_ = -1;
    bool connect_to_market();

    // UDP listener
    int udp_fd_ = -1;
    int udp_port_ = 0;
    std::thread udp_thread_;
    std::atomic<bool> udp_running_{false};
    void start_udp_listener();
    void stop_udp_listener();
    void udp_listen_loop();

    // Session state
    std::string token_;
    std::string username_;
    std::string role_;
    bool logged_in_ = false;
    bool market_authenticated_ = false;

    // Menu actions
    void do_register();
    void do_login();
    void do_create_auction();
    void do_list_auctions();
    void do_place_bid();
    void do_view_auction();
    void do_view_results();
    void do_logout();

    // Helpers
    json send_to_auth(const json& msg);
    json send_to_market(const json& msg);
    void ensure_market_auth();

    void print_menu();
    void clear_screen();
};
