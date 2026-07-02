#pragma once

#include <string>

namespace config {
    // Network
    constexpr const char* HOST = "127.0.0.1";
    constexpr int AUTH_PORT    = 5001;
    constexpr int MARKET_PORT  = 5002;
    constexpr int UDP_PORT     = 5003;
    constexpr int PAYMENT_PORT = 5004;

    // Buffers
    constexpr int BUFFER_SIZE = 8192;

    // Auth
    constexpr int TOKEN_EXPIRY_SEC = 3600;  // 1 hour
    const std::string HMAC_SECRET = "auction_system_secret_key_2024";

    // Market
    constexpr int DEFAULT_AUCTION_DURATION_SEC = 60;
    constexpr int TIMER_CHECK_INTERVAL_MS = 1000;

    // Payment
    const std::string PAYMENT_SHARED_SECRET = "payment_verification_key_2024";
}
