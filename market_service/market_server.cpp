#include "market_server.h"
#include "../common/config.h"
#include "../common/protocol.h"

#include <iostream>
#include <thread>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <sstream>
#include <iomanip>

MarketServer::MarketServer() {
    auction_mgr_.set_broadcaster(&broadcaster_);
    auction_mgr_.set_payment_callback(
        [this](const std::string& item_id, const std::string& buyer,
               const std::string& seller, double amount) {
            trigger_payment(item_id, buyer, seller, amount);
        });
}

// ─────────────────────────────────────────────
// Auth Service connection
// ─────────────────────────────────────────────
bool MarketServer::connect_to_auth() {
    auth_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (auth_fd_ < 0) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config::AUTH_PORT);
    inet_pton(AF_INET, config::HOST, &addr.sin_addr);

    if (connect(auth_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        close(auth_fd_);
        auth_fd_ = -1;
        return false;
    }
    return true;
}

json MarketServer::verify_token_with_auth(const std::string& token) {
    std::lock_guard<std::mutex> lock(auth_mutex_);

    if (auth_fd_ < 0 && !connect_to_auth()) {
        return {{"valid", false}, {"error", "Cannot connect to Auth service"}};
    }

    json request = {
        {"action", "verify_token"},
        {"data", {{"token", token}}}
    };

    if (!protocol::send_msg(auth_fd_, request)) {
        close(auth_fd_);
        auth_fd_ = -1;
        if (!connect_to_auth()) {
            return {{"valid", false}, {"error", "Auth service connection lost"}};
        }
        if (!protocol::send_msg(auth_fd_, request)) {
            return {{"valid", false}, {"error", "Auth service send failed"}};
        }
    }

    json response = protocol::recv_msg(auth_fd_);
    if (response.empty()) {
        close(auth_fd_);
        auth_fd_ = -1;
        return {{"valid", false}, {"error", "Auth service recv failed"}};
    }

    return response;
}

// ─────────────────────────────────────────────
// Payment Service connection
// ─────────────────────────────────────────────
bool MarketServer::connect_to_payment() {
    payment_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (payment_fd_ < 0) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config::PAYMENT_PORT);
    inet_pton(AF_INET, config::HOST, &addr.sin_addr);

    if (connect(payment_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        close(payment_fd_);
        payment_fd_ = -1;
        return false;
    }
    return true;
}

void MarketServer::trigger_payment(const std::string& item_id,
                                    const std::string& buyer,
                                    const std::string& seller,
                                    double amount) {
    std::lock_guard<std::mutex> lock(payment_mutex_);

    if (payment_fd_ < 0 && !connect_to_payment()) {
        std::cerr << "\033[1;31m[MARKET] Cannot connect to Payment service!\033[0m\n";
        return;
    }

    // Create HMAC signature to prevent tampering
    std::ostringstream data_stream;
    data_stream << item_id << std::fixed << std::setprecision(2)
                << amount << buyer;
    std::string hmac_sig = protocol::hmac_sha256(
        config::PAYMENT_SHARED_SECRET, data_stream.str());

    json request = {
        {"action", "process_payment"},
        {"data", {
            {"item_id", item_id},
            {"buyer", buyer},
            {"seller", seller},
            {"amount", amount},
            {"hmac_signature", hmac_sig}
        }}
    };

    if (!protocol::send_msg(payment_fd_, request)) {
        close(payment_fd_);
        payment_fd_ = -1;
        std::cerr << "[MARKET] Failed to send payment request\n";
        return;
    }

    json response = protocol::recv_msg(payment_fd_);
    if (response.empty()) {
        close(payment_fd_);
        payment_fd_ = -1;
        std::cerr << "[MARKET] No payment response received\n";
        return;
    }

    if (response.value("success", false)) {
        std::cout << "\033[1;32m[MARKET] Payment processed! TX: "
                  << response.value("transaction_id", "unknown")
                  << "\033[0m\n";
    } else {
        std::cerr << "\033[1;31m[MARKET] Payment failed: "
                  << response.value("error", "unknown") << "\033[0m\n";
    }
}

// ─────────────────────────────────────────────
// TCP Server
// ─────────────────────────────────────────────
void MarketServer::start() {
    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
        std::cerr << "[MARKET] Failed to create socket\n";
        return;
    }

    int opt = 1;
    setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(config::HOST);
    addr.sin_port = htons(config::MARKET_PORT);

    if (bind(server_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[MARKET] Bind failed on port " << config::MARKET_PORT << "\n";
        close(server_fd_);
        return;
    }

    if (listen(server_fd_, 64) < 0) {
        std::cerr << "[MARKET] Listen failed\n";
        close(server_fd_);
        return;
    }

    // Start auction timer thread
    auction_mgr_.start_timer();

    running_ = true;
    std::cout << "\033[1;32m[MARKET] Server listening on " << config::HOST
              << ":" << config::MARKET_PORT << "\033[0m\n";
    std::cout << "[MARKET] UDP broadcaster ready on port " << config::UDP_PORT << "\n";

    while (running_) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(server_fd_, (sockaddr*)&client_addr, &client_len);
        if (client_fd < 0) {
            if (running_) std::cerr << "[MARKET] Accept failed\n";
            continue;
        }

        std::thread(&MarketServer::handle_client, this, client_fd).detach();
    }
}

void MarketServer::stop() {
    running_ = false;
    auction_mgr_.stop_timer();
    if (server_fd_ >= 0) { close(server_fd_); server_fd_ = -1; }
    if (auth_fd_ >= 0)   { close(auth_fd_);   auth_fd_ = -1; }
    if (payment_fd_ >= 0) { close(payment_fd_); payment_fd_ = -1; }
}

// ─────────────────────────────────────────────
// Per-client handler with AUTH FLAG
// ─────────────────────────────────────────────
void MarketServer::handle_client(int client_fd) {
    ClientState state;  // is_authenticated = false initially

    // Get client IP for UDP registration
    sockaddr_in peer_addr{};
    socklen_t peer_len = sizeof(peer_addr);
    getpeername(client_fd, (sockaddr*)&peer_addr, &peer_len);
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &peer_addr.sin_addr, client_ip, INET_ADDRSTRLEN);

    while (running_) {
        json msg = protocol::recv_msg(client_fd);
        if (msg.empty()) break;

        std::string action = msg.value("action", "");
        json data = msg.value("data", json::object());
        json response;

        // ── First message must authenticate ──
        if (!state.is_authenticated) {
            std::string token = msg.value("token", "");
            if (token.empty()) {
                response = {{"success", false}, {"error", "Token required. Send token on first message."}};
                protocol::send_msg(client_fd, response);
                continue;
            }

            // Verify with Auth Service ONCE
            json auth_result = verify_token_with_auth(token);
            if (!auth_result.value("valid", false)) {
                response = {{"success", false}, {"error", "Invalid token. Please login first."}};
                protocol::send_msg(client_fd, response);
                continue;
            }

            // Set the FLAG — no more Auth calls for this connection
            state.is_authenticated = true;
            state.username = auth_result.value("username", "");
            state.role = auth_result.value("role", "");

            std::cout << "[MARKET] Client authenticated: " << state.username
                      << " (role: " << state.role << ")\n";
        }

        // ── Route authenticated actions ──
        if (action == "create_auction") {
            if (state.role != "seller" && state.role != "both") {
                response = {{"success", false}, {"error", "Only sellers can create auctions"}};
            } else {
                std::string title = data.value("title", "");
                std::string desc = data.value("description", "");
                double start_price = data.value("start_price", 0.0);
                int duration = data.value("duration_sec", config::DEFAULT_AUCTION_DURATION_SEC);

                std::string item_id = auction_mgr_.create_auction(
                    title, desc, state.username, start_price, duration);
                response = {{"success", true}, {"item_id", item_id}};
            }
        }
        else if (action == "place_bid") {
            std::string item_id = data.value("item_id", "");
            double amount = data.value("amount", 0.0);

            BidResult result = auction_mgr_.place_bid(item_id, state.username, amount);
            response = {
                {"success", result.accepted},
                {"message", result.message},
                {"current_price", result.current_price}
            };
        }
        else if (action == "list_auctions") {
            json auctions = auction_mgr_.list_active_auctions();
            response = {{"success", true}, {"auctions", auctions}};
        }
        else if (action == "get_auction") {
            std::string item_id = data.value("item_id", "");
            response = auction_mgr_.get_auction_details(item_id);
        }
        else if (action == "get_results") {
            std::string item_id = data.value("item_id", "");
            response = auction_mgr_.get_auction_result(item_id);
        }
        else if (action == "register_udp") {
            int udp_port = data.value("udp_port", 0);
            std::string item_id = data.value("item_id", "");

            if (udp_port > 0) {
                if (item_id.empty()) {
                    broadcaster_.register_global_watcher(client_ip, udp_port);
                } else {
                    broadcaster_.register_watcher(item_id, client_ip, udp_port);
                }
                response = {{"success", true}, {"message", "UDP watcher registered"}};
            } else {
                response = {{"success", false}, {"error", "Invalid UDP port"}};
            }
        }
        else {
            response = {{"success", false}, {"error", "Unknown action: " + action}};
        }

        if (!protocol::send_msg(client_fd, response)) break;
    }

    close(client_fd);
}
