#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <atomic>
#include "../common/models.h"

class AuthServer {
public:
    AuthServer();
    void start();
    void stop();

private:
    // Socket
    int server_fd_ = -1;
    std::atomic<bool> running_{false};

    // User store
    std::unordered_map<std::string, User> users_;
    std::mutex users_mutex_;

    // Active tokens: token -> username
    std::unordered_map<std::string, std::string> active_tokens_;
    std::mutex tokens_mutex_;

    // Handle a single client connection
    void handle_client(int client_fd);

    // Actions
    json handle_register(const json& data);
    json handle_login(const json& data);
    json handle_verify_token(const json& data);
    json handle_logout(const json& data);
    json handle_get_user(const json& data);
};
