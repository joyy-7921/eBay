#include "protocol.h"
#include <sys/socket.h>
#include <arpa/inet.h>
#include <cstring>
#include <unistd.h>
#include <random>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <openssl/sha.h>
#include <openssl/hmac.h>
#include <openssl/evp.h>

namespace protocol {

// ─────────────────────────────────────────────
// Length-prefixed TCP messaging
// ─────────────────────────────────────────────

static bool send_all(int sockfd, const char* buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(sockfd, buf + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += n;
    }
    return true;
}

static bool recv_all(int sockfd, char* buf, size_t len) {
    size_t received = 0;
    while (received < len) {
        ssize_t n = ::recv(sockfd, buf + received, len - received, 0);
        if (n <= 0) return false;
        received += n;
    }
    return true;
}

bool send_msg(int sockfd, const json& msg) {
    std::string payload = msg.dump();
    uint32_t length = htonl(static_cast<uint32_t>(payload.size()));

    if (!send_all(sockfd, reinterpret_cast<const char*>(&length), 4))
        return false;
    return send_all(sockfd, payload.c_str(), payload.size());
}

json recv_msg(int sockfd) {
    uint32_t net_length;
    if (!recv_all(sockfd, reinterpret_cast<char*>(&net_length), 4))
        return json();

    uint32_t length = ntohl(net_length);
    if (length == 0 || length > 1024 * 1024)  // Max 1MB message
        return json();

    std::vector<char> buf(length);
    if (!recv_all(sockfd, buf.data(), length))
        return json();

    try {
        return json::parse(std::string(buf.begin(), buf.end()));
    } catch (...) {
        return json();
    }
}

// ─────────────────────────────────────────────
// Crypto utilities (OpenSSL)
// ─────────────────────────────────────────────

std::string sha256(const std::string& input) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(input.c_str()),
           input.size(), hash);

    std::ostringstream ss;
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++)
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)hash[i];
    return ss.str();
}

std::string hmac_sha256(const std::string& key, const std::string& data) {
    unsigned char result[EVP_MAX_MD_SIZE];
    unsigned int result_len = 0;

    HMAC(EVP_sha256(),
         key.c_str(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(data.c_str()),
         data.size(),
         result, &result_len);

    std::ostringstream ss;
    for (unsigned int i = 0; i < result_len; i++)
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)result[i];
    return ss.str();
}

std::string generate_token(const std::string& username) {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();

    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int64_t> dist(100000, 999999);

    std::string raw = username + ":" + std::to_string(ms) + ":" + std::to_string(dist(gen));
    return sha256(raw);
}

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

}  // namespace protocol
