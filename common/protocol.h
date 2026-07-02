#pragma once

#include <nlohmann/json.hpp>
#include <string>

using json = nlohmann::json;

namespace protocol {

// Send a JSON message over TCP with 4-byte length prefix (big-endian)
bool send_msg(int sockfd, const json& msg);

// Receive a JSON message from TCP with 4-byte length prefix
// Returns empty json on error/disconnect
json recv_msg(int sockfd);

// Simple SHA-256 hash (hex string output)
std::string sha256(const std::string& input);

// HMAC-SHA-256 for payment verification
std::string hmac_sha256(const std::string& key, const std::string& data);

// Generate a random token string
std::string generate_token(const std::string& username);

// Get current time in milliseconds since epoch
int64_t now_ms();

}  // namespace protocol
