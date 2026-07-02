#pragma once

#include <string>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <thread>
#include <atomic>
#include <functional>
#include "../common/models.h"

class UdpBroadcaster;  // forward declaration

class AuctionManager {
public:
    using PaymentCallback = std::function<void(const std::string& item_id,
                                                const std::string& buyer,
                                                const std::string& seller,
                                                double amount)>;

    AuctionManager();
    ~AuctionManager();

    void set_broadcaster(UdpBroadcaster* broadcaster) { broadcaster_ = broadcaster; }
    void set_payment_callback(PaymentCallback cb) { payment_callback_ = std::move(cb); }

    // Start the background timer thread
    void start_timer();
    void stop_timer();

    // Auction operations
    std::string create_auction(const std::string& title,
                                const std::string& description,
                                const std::string& seller,
                                double start_price,
                                int duration_sec);

    BidResult place_bid(const std::string& item_id,
                        const std::string& bidder,
                        double amount);

    json list_active_auctions();
    json get_auction_details(const std::string& item_id);
    json get_auction_result(const std::string& item_id);

private:
    std::unordered_map<std::string, std::unique_ptr<AuctionItem>> auctions_;
    std::mutex global_lock_;  // only for add/remove from the map

    UdpBroadcaster* broadcaster_ = nullptr;
    PaymentCallback payment_callback_;

    // Timer thread
    std::thread timer_thread_;
    std::atomic<bool> timer_running_{false};
    void timer_loop();

    // ID generation
    int next_id_ = 1;
    std::string generate_id();
};
