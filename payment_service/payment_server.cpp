#include "payment_server.h"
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

PaymentServer::PaymentServer() {}

void PaymentServer::start() {
    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
        std::cerr << "[PAYMENT] Failed to create socket\n";
        return;
    }

    int opt = 1;
    setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(config::HOST);
    addr.sin_port = htons(config::PAYMENT_PORT);

    if (bind(server_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[PAYMENT] Bind failed on port " << config::PAYMENT_PORT << "\n";
        close(server_fd_);
        return;
    }

    if (listen(server_fd_, 16) < 0) {
        std::cerr << "[PAYMENT] Listen failed\n";
        close(server_fd_);
        return;
    }

    running_ = true;
    std::cout << "\033[1;32m[PAYMENT] Server listening on " << config::HOST
              << ":" << config::PAYMENT_PORT << "\033[0m\n";

    while (running_) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(server_fd_, (sockaddr*)&client_addr, &client_len);
        if (client_fd < 0) {
            if (running_) std::cerr << "[PAYMENT] Accept failed\n";
            continue;
        }

        std::thread(&PaymentServer::handle_client, this, client_fd).detach();
    }
}

void PaymentServer::stop() {
    running_ = false;
    if (server_fd_ >= 0) { close(server_fd_); server_fd_ = -1; }
}

void PaymentServer::handle_client(int client_fd) {
    while (running_) {
        json msg = protocol::recv_msg(client_fd);
        if (msg.empty()) break;

        std::string action = msg.value("action", "");
        json data = msg.value("data", json::object());
        json response;

        if (action == "process_payment") {
            response = handle_process_payment(data);
        } else if (action == "refund") {
            response = handle_refund(data);
        } else {
            response = {{"success", false}, {"error", "Unknown action"}};
        }

        if (!protocol::send_msg(client_fd, response)) break;
    }
    close(client_fd);
}

bool PaymentServer::verify_hmac(const std::string& item_id, double amount,
                                 const std::string& buyer,
                                 const std::string& provided_hmac) {
    std::ostringstream data_stream;
    data_stream << item_id << std::fixed << std::setprecision(2) << amount << buyer;
    std::string expected = protocol::hmac_sha256(
        config::PAYMENT_SHARED_SECRET, data_stream.str());
    return expected == provided_hmac;
}

json PaymentServer::handle_process_payment(const json& data) {
    std::string item_id = data.value("item_id", "");
    std::string buyer = data.value("buyer", "");
    std::string seller = data.value("seller", "");
    double amount = data.value("amount", 0.0);
    std::string hmac_sig = data.value("hmac_signature", "");

    // Verify HMAC — ensures Market Service sent this, not a tampered client
    if (!verify_hmac(item_id, amount, buyer, hmac_sig)) {
        std::cerr << "\033[1;31m[PAYMENT] HMAC verification FAILED for "
                  << item_id << " — possible tampering!\033[0m\n";
        return {{"success", false}, {"error", "Payment verification failed — invalid signature"}};
    }

    std::cout << "[PAYMENT] Processing payment:\n";
    std::cout << "  Item: " << item_id << "\n";
    std::cout << "  Buyer: " << buyer << "\n";
    std::cout << "  Seller: " << seller << "\n";
    std::cout << "  Amount: $" << std::fixed << std::setprecision(2) << amount << "\n";

    // Simulate payment processing
    // In production: validate buyer's card, debit buyer, credit seller

    // Simulate: 90% success rate
    bool debit_success = true;   // Simulated debit from buyer
    bool credit_success = true;  // Simulated credit to seller

    if (!debit_success) {
        std::cerr << "[PAYMENT] Debit from buyer failed\n";
        return {{"success", false}, {"error", "Payment debit failed"}};
    }

    if (!credit_success) {
        // Debit succeeded but credit failed — need refund
        std::cerr << "\033[1;31m[PAYMENT] Credit to seller failed! Initiating refund...\033[0m\n";
        // In production: refund the buyer
        return {{"success", false}, {"error", "Payment credit failed — refund initiated"}};
    }

    // Create transaction record
    std::lock_guard<std::mutex> lock(tx_mutex_);
    std::ostringstream tx_ss;
    tx_ss << "TX-" << std::setw(6) << std::setfill('0') << next_tx_id_++;

    Transaction tx;
    tx.tx_id = tx_ss.str();
    tx.item_id = item_id;
    tx.buyer = buyer;
    tx.seller = seller;
    tx.amount = amount;
    tx.status = "completed";

    transactions_[tx.tx_id] = tx;

    std::cout << "\033[1;32m[PAYMENT] ✅ Payment successful! TX: "
              << tx.tx_id << "\033[0m\n";

    return {
        {"success", true},
        {"transaction_id", tx.tx_id},
        {"message", "Payment processed successfully"}
    };
}

json PaymentServer::handle_refund(const json& data) {
    std::string tx_id = data.value("transaction_id", "");

    std::lock_guard<std::mutex> lock(tx_mutex_);
    auto it = transactions_.find(tx_id);
    if (it == transactions_.end()) {
        return {{"success", false}, {"error", "Transaction not found"}};
    }

    if (it->second.status == "refunded") {
        return {{"success", false}, {"error", "Already refunded"}};
    }

    it->second.status = "refunded";
    std::cout << "[PAYMENT] Refund processed for TX: " << tx_id << "\n";

    return {{"success", true}, {"message", "Refund processed"}};
}
