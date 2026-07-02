#include "auth_server.h"
#include "../common/config.h"
#include "../common/protocol.h"

#include <iostream>
#include <thread>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>

AuthServer::AuthServer() {}

void AuthServer::start() {
    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
        std::cerr << "[AUTH] Failed to create socket\n";
        return;
    }

    int opt = 1;
    setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(config::HOST);
    addr.sin_port = htons(config::AUTH_PORT);

    if (bind(server_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[AUTH] Bind failed on port " << config::AUTH_PORT << "\n";
        close(server_fd_);
        return;
    }

    if (listen(server_fd_, 32) < 0) {
        std::cerr << "[AUTH] Listen failed\n";
        close(server_fd_);
        return;
    }

    running_ = true;
    std::cout << "\033[1;32m[AUTH] Server listening on " << config::HOST
              << ":" << config::AUTH_PORT << "\033[0m\n";

    while (running_) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(server_fd_, (sockaddr*)&client_addr, &client_len);
        if (client_fd < 0) {
            if (running_) std::cerr << "[AUTH] Accept failed\n";
            continue;
        }

        std::thread(&AuthServer::handle_client, this, client_fd).detach();
    }
}

void AuthServer::stop() {
    running_ = false;
    if (server_fd_ >= 0) {
        close(server_fd_);
        server_fd_ = -1;
    }
}

void AuthServer::handle_client(int client_fd) {
    while (running_) {
        json msg = protocol::recv_msg(client_fd);
        if (msg.empty()) break;

        std::string action = msg.value("action", "");
        json data = msg.value("data", json::object());
        json response;

        if (action == "register") {
            response = handle_register(data);
        } else if (action == "login") {
            response = handle_login(data);
        } else if (action == "verify_token") {
            response = handle_verify_token(data);
        } else if (action == "logout") {
            response = handle_logout(data);
        } else if (action == "get_user") {
            response = handle_get_user(data);
        } else {
            response = {{"success", false}, {"error", "Unknown action: " + action}};
        }

        if (!protocol::send_msg(client_fd, response)) break;
    }
    close(client_fd);
}

json AuthServer::handle_register(const json& data) {
    std::string username = data.value("username", "");
    std::string password = data.value("password", "");
    std::string role = data.value("role", "both");

    if (username.empty() || password.empty()) {
        return {{"success", false}, {"error", "Username and password required"}};
    }

    std::lock_guard<std::mutex> lock(users_mutex_);
    if (users_.count(username)) {
        return {{"success", false}, {"error", "User already exists"}};
    }

    User user;
    user.username = username;
    user.password_hash = protocol::sha256(password);
    user.role = role;
    user.credit_card = data.value("credit_card", "");
    user.phone = data.value("phone", "");
    user.address = data.value("address", "");
    user.bank_details = data.value("bank_details", "");

    users_[username] = user;

    std::cout << "[AUTH] Registered user: " << username << " (role: " << role << ")\n";
    return {{"success", true}, {"message", "Registration successful"}};
}

json AuthServer::handle_login(const json& data) {
    std::string username = data.value("username", "");
    std::string password = data.value("password", "");
    std::string password_hash = protocol::sha256(password);

    std::lock_guard<std::mutex> lock(users_mutex_);
    auto it = users_.find(username);
    if (it == users_.end() || it->second.password_hash != password_hash) {
        return {{"success", false}, {"error", "Invalid credentials"}};
    }

    // Generate token
    std::string token = protocol::generate_token(username);
    {
        std::lock_guard<std::mutex> tlock(tokens_mutex_);
        active_tokens_[token] = username;
    }

    std::cout << "[AUTH] User logged in: " << username << "\n";
    return {{"success", true}, {"token", token}, {"username", username}, {"role", it->second.role}};
}

json AuthServer::handle_verify_token(const json& data) {
    std::string token = data.value("token", "");

    std::lock_guard<std::mutex> lock(tokens_mutex_);
    auto it = active_tokens_.find(token);
    if (it == active_tokens_.end()) {
        return {{"valid", false}};
    }

    // Get user info
    std::string username = it->second;
    std::lock_guard<std::mutex> ulock(users_mutex_);
    auto uit = users_.find(username);
    if (uit == users_.end()) {
        return {{"valid", false}};
    }

    return {{"valid", true}, {"username", username}, {"role", uit->second.role}};
}

json AuthServer::handle_logout(const json& data) {
    std::string token = data.value("token", "");

    std::lock_guard<std::mutex> lock(tokens_mutex_);
    auto it = active_tokens_.find(token);
    if (it != active_tokens_.end()) {
        std::cout << "[AUTH] User logged out: " << it->second << "\n";
        active_tokens_.erase(it);
        return {{"success", true}};
    }
    return {{"success", false}, {"error", "Invalid token"}};
}

json AuthServer::handle_get_user(const json& data) {
    std::string username = data.value("username", "");

    std::lock_guard<std::mutex> lock(users_mutex_);
    auto it = users_.find(username);
    if (it == users_.end()) {
        return {{"success", false}, {"error", "User not found"}};
    }

    json user_json = it->second;
    user_json["success"] = true;
    return user_json;
}
