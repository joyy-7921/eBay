#pragma once

#include <string>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

class PaymentServer {
public:
    PaymentServer();
    void start();
    void stop();

private:
    int server_fd_ = -1;
    std::atomic<bool> running_{false};

    // Transaction store
    struct Transaction {
        std::string tx_id;
        std::string item_id;
        std::string buyer;
        std::string seller;
        double amount;
        std::string status;  // "completed", "refunded"
    };

    std::unordered_map<std::string, Transaction> transactions_;
    std::mutex tx_mutex_;
    int next_tx_id_ = 1;

    void handle_client(int client_fd);

    json handle_process_payment(const json& data);
    json handle_refund(const json& data);

    bool verify_hmac(const std::string& item_id, double amount,
                     const std::string& buyer, const std::string& provided_hmac);
};
