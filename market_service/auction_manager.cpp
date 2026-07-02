#include "auction_manager.h"
#include "udp_broadcaster.h"
#include "../common/config.h"
#include "../common/protocol.h"

#include <iostream>
#include <sstream>
#include <iomanip>
#include <chrono>

AuctionManager::AuctionManager() {}

AuctionManager::~AuctionManager() {
    stop_timer();
}

std::string AuctionManager::generate_id() {
    std::lock_guard<std::mutex> lock(global_lock_);
    std::ostringstream ss;
    ss << "ITEM-" << std::setw(4) << std::setfill('0') << next_id_++;
    return ss.str();
}

void AuctionManager::start_timer() {
    timer_running_ = true;
    timer_thread_ = std::thread(&AuctionManager::timer_loop, this);
}

void AuctionManager::stop_timer() {
    timer_running_ = false;
    if (timer_thread_.joinable()) timer_thread_.join();
}

void AuctionManager::timer_loop() {
    while (timer_running_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(config::TIMER_CHECK_INTERVAL_MS));

        // Collect items to check (snapshot keys under global lock)
        std::vector<std::string> keys;
        {
            std::lock_guard<std::mutex> lock(global_lock_);
            for (auto& [id, item] : auctions_) {
                keys.push_back(id);
            }
        }

        // Check each item with fine-grained lock
        for (auto& id : keys) {
            AuctionItem* item = nullptr;
            {
                std::lock_guard<std::mutex> lock(global_lock_);
                auto it = auctions_.find(id);
                if (it == auctions_.end()) continue;
                item = it->second.get();
            }

            std::lock_guard<std::mutex> item_lock(item->mtx);
            if (item->status == AuctionStatus::ACTIVE &&
                Clock::now() > item->end_time) {
                // Auction expired!
                item->status = AuctionStatus::COMPLETED;

                std::cout << "\033[1;33m[MARKET] Auction expired: " << item->title
                          << " (ID: " << item->item_id << ")\033[0m\n";

                if (!item->highest_bidder.empty()) {
                    std::cout << "[MARKET] Winner: " << item->highest_bidder
                              << " at $" << std::fixed << std::setprecision(2)
                              << item->current_price << "\n";

                    // Trigger payment
                    if (payment_callback_) {
                        payment_callback_(item->item_id,
                                          item->highest_bidder,
                                          item->seller,
                                          item->current_price);
                    }
                } else {
                    std::cout << "[MARKET] No bids received. Auction closed with no winner.\n";
                }
            }
        }
    }
}

// ─────────────────────────────────────────────
// Create auction
// ─────────────────────────────────────────────
std::string AuctionManager::create_auction(const std::string& title,
                                            const std::string& description,
                                            const std::string& seller,
                                            double start_price,
                                            int duration_sec) {
    auto item = std::make_unique<AuctionItem>();
    item->item_id = generate_id();
    item->title = title;
    item->description = description;
    item->seller = seller;
    item->start_price = start_price;
    item->current_price = start_price;
    item->end_time = Clock::now() + std::chrono::seconds(duration_sec);
    item->status = AuctionStatus::ACTIVE;

    std::string id = item->item_id;

    {
        std::lock_guard<std::mutex> lock(global_lock_);
        auctions_[id] = std::move(item);
    }

    std::cout << "\033[1;32m[MARKET] Auction created: " << title
              << " (ID: " << id << ", Start: $" << std::fixed
              << std::setprecision(2) << start_price
              << ", Duration: " << duration_sec << "s)\033[0m\n";

    return id;
}

// ─────────────────────────────────────────────
// Place bid — FINE-GRAINED LOCKING
// ─────────────────────────────────────────────
BidResult AuctionManager::place_bid(const std::string& item_id,
                                     const std::string& bidder,
                                     double amount) {
    // Get item pointer (lock-free read after global lock)
    AuctionItem* item = nullptr;
    {
        std::lock_guard<std::mutex> lock(global_lock_);
        auto it = auctions_.find(item_id);
        if (it == auctions_.end()) {
            return {false, "Item not found", 0};
        }
        item = it->second.get();
    }

    // Fine-grained lock: ONLY this item is locked
    // Bids on other items proceed in parallel
    std::lock_guard<std::mutex> item_lock(item->mtx);

    // Check auction is still active
    if (item->status != AuctionStatus::ACTIVE) {
        return {false, "Auction is not active", item->current_price};
    }

    // Check time
    if (Clock::now() > item->end_time) {
        item->status = AuctionStatus::COMPLETED;
        return {false, "Auction has expired", item->current_price};
    }

    // Seller cannot bid on own item
    if (bidder == item->seller) {
        return {false, "Sellers cannot bid on their own items", item->current_price};
    }

    // Bid must exceed current highest
    if (amount <= item->current_price) {
        std::ostringstream ss;
        ss << "Bid must exceed current price of $"
           << std::fixed << std::setprecision(2) << item->current_price;
        return {false, ss.str(), item->current_price};
    }

    // ✅ Accept bid — update atomically under lock
    double old_price = item->current_price;
    item->current_price = amount;
    item->highest_bidder = bidder;
    item->bid_history.push_back({bidder, amount, protocol::now_ms()});

    std::cout << "[MARKET] Bid accepted: " << bidder << " bid $"
              << std::fixed << std::setprecision(2) << amount
              << " on " << item->title << " (was $" << old_price << ")\n";

    // Broadcast price update via UDP (non-blocking)
    if (broadcaster_) {
        auto remaining = std::chrono::duration_cast<std::chrono::seconds>(
            item->end_time - Clock::now()).count();
        broadcaster_->broadcast(item_id, amount, bidder,
                                static_cast<int>(remaining));
    }

    return {true, "Bid accepted", amount};
}

// ─────────────────────────────────────────────
// Queries
// ─────────────────────────────────────────────
json AuctionManager::list_active_auctions() {
    json result = json::array();

    std::lock_guard<std::mutex> lock(global_lock_);
    for (auto& [id, item] : auctions_) {
        std::lock_guard<std::mutex> item_lock(item->mtx);
        if (item->status == AuctionStatus::ACTIVE) {
            result.push_back(auction_to_json(*item));
        }
    }

    return result;
}

json AuctionManager::get_auction_details(const std::string& item_id) {
    std::lock_guard<std::mutex> lock(global_lock_);
    auto it = auctions_.find(item_id);
    if (it == auctions_.end()) {
        return {{"success", false}, {"error", "Item not found"}};
    }

    std::lock_guard<std::mutex> item_lock(it->second->mtx);
    json details = auction_to_json(*it->second);
    details["success"] = true;

    // Include bid history
    json bids = json::array();
    for (auto& b : it->second->bid_history) {
        bids.push_back(b);
    }
    details["bid_history"] = bids;

    return details;
}

json AuctionManager::get_auction_result(const std::string& item_id) {
    std::lock_guard<std::mutex> lock(global_lock_);
    auto it = auctions_.find(item_id);
    if (it == auctions_.end()) {
        return {{"success", false}, {"error", "Item not found"}};
    }

    std::lock_guard<std::mutex> item_lock(it->second->mtx);
    auto& item = *it->second;

    if (item.status != AuctionStatus::COMPLETED) {
        return {{"success", false}, {"error", "Auction still active"}};
    }

    return {
        {"success", true},
        {"item_id", item.item_id},
        {"title", item.title},
        {"winner", item.highest_bidder.empty() ? "No winner" : item.highest_bidder},
        {"final_price", item.current_price},
        {"total_bids", item.bid_history.size()},
        {"status", "completed"}
    };
}
