#pragma once

#include <string>
#include <vector>
#include <mutex>
#include <chrono>
#include <atomic>
#include <nlohmann/json.hpp>

using json = nlohmann::json;
using Clock = std::chrono::system_clock;
using TimePoint = std::chrono::system_clock::time_point;

// ─────────────────────────────────────────────
// User model (Auth Service)
// ─────────────────────────────────────────────
struct User {
    std::string username;
    std::string password_hash;  // SHA-256 hex
    std::string role;           // "buyer", "seller", "both"
    std::string credit_card;
    std::string phone;
    std::string address;
    std::string bank_details;
};

inline void to_json(json& j, const User& u) {
    j = json{
        {"username", u.username},
        {"role", u.role},
        {"credit_card", u.credit_card},
        {"phone", u.phone},
        {"address", u.address},
        {"bank_details", u.bank_details}
    };
}

// ─────────────────────────────────────────────
// Auction item (Market Service)
// ─────────────────────────────────────────────
enum class AuctionStatus { ACTIVE, COMPLETED, CANCELLED };

inline std::string status_to_string(AuctionStatus s) {
    switch (s) {
        case AuctionStatus::ACTIVE:    return "active";
        case AuctionStatus::COMPLETED: return "completed";
        case AuctionStatus::CANCELLED: return "cancelled";
    }
    return "unknown";
}

struct Bid {
    std::string bidder;
    double amount;
    int64_t timestamp_ms;
};

inline void to_json(json& j, const Bid& b) {
    j = json{{"bidder", b.bidder}, {"amount", b.amount}, {"timestamp_ms", b.timestamp_ms}};
}

struct AuctionItem {
    std::string item_id;
    std::string title;
    std::string description;
    std::string seller;
    double start_price;
    double current_price;
    std::string highest_bidder;
    TimePoint end_time;
    AuctionStatus status = AuctionStatus::ACTIVE;
    std::vector<Bid> bid_history;

    // Fine-grained lock for this specific item
    std::mutex mtx;

    // Non-copyable, non-movable due to mutex
    AuctionItem() = default;
    AuctionItem(const AuctionItem&) = delete;
    AuctionItem& operator=(const AuctionItem&) = delete;
};

inline json auction_to_json(AuctionItem& item) {
    // Caller must hold item.mtx
    auto end_epoch = std::chrono::duration_cast<std::chrono::seconds>(
        item.end_time.time_since_epoch()).count();
    auto now_epoch = std::chrono::duration_cast<std::chrono::seconds>(
        Clock::now().time_since_epoch()).count();
    int64_t remaining = end_epoch - now_epoch;
    if (remaining < 0) remaining = 0;

    return json{
        {"item_id", item.item_id},
        {"title", item.title},
        {"description", item.description},
        {"seller", item.seller},
        {"start_price", item.start_price},
        {"current_price", item.current_price},
        {"highest_bidder", item.highest_bidder},
        {"status", status_to_string(item.status)},
        {"time_remaining_sec", remaining},
        {"num_bids", item.bid_history.size()}
    };
}

// ─────────────────────────────────────────────
// Bid result
// ─────────────────────────────────────────────
struct BidResult {
    bool accepted;
    std::string message;
    double current_price;
};

// ─────────────────────────────────────────────
// Payment request
// ─────────────────────────────────────────────
struct PaymentRequest {
    std::string item_id;
    std::string buyer;
    std::string seller;
    double amount;
    std::string hmac_signature;  // HMAC(item_id+amount+buyer, SECRET)
};

inline void to_json(json& j, const PaymentRequest& p) {
    j = json{
        {"item_id", p.item_id},
        {"buyer", p.buyer},
        {"seller", p.seller},
        {"amount", p.amount},
        {"hmac_signature", p.hmac_signature}
    };
}

inline void from_json(const json& j, PaymentRequest& p) {
    j.at("item_id").get_to(p.item_id);
    j.at("buyer").get_to(p.buyer);
    j.at("seller").get_to(p.seller);
    j.at("amount").get_to(p.amount);
    j.at("hmac_signature").get_to(p.hmac_signature);
}
