#include "../common/config.h"
#include "../common/protocol.h"
#include "../common/models.h"

#include <iostream>
#include <thread>
#include <vector>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cassert>
#include <chrono>
#include <atomic>
#include <iomanip>
#include <mutex>

#define GREEN  "\033[1;32m"
#define RED    "\033[1;31m"
#define YELLOW "\033[1;33m"
#define CYAN   "\033[1;36m"
#define RESET  "\033[0m"

static int connect_tcp(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, config::HOST, &addr.sin_addr);
    if (connect(fd, (sockaddr*)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static json send_recv(int fd, const json& msg) {
    protocol::send_msg(fd, msg);
    return protocol::recv_msg(fd);
}

static int tests_passed = 0;
static int tests_failed = 0;

static void check(bool cond, const std::string& name) {
    if (cond) {
        std::cout << GREEN << "  ✅ PASS: " << name << RESET << "\n";
        tests_passed++;
    } else {
        std::cout << RED << "  ❌ FAIL: " << name << RESET << "\n";
        tests_failed++;
    }
}

// ─────────────────────────────────────────────
// Test 1: Auth Service
// ─────────────────────────────────────────────
static void test_auth() {
    std::cout << CYAN << "\n═══ TEST: Auth Service ═══\n" << RESET;

    int fd = connect_tcp(config::AUTH_PORT);
    check(fd >= 0, "Connect to Auth Service");

    // Register
    json resp = send_recv(fd, {
        {"action", "register"},
        {"data", {{"username", "seller1"}, {"password", "pass123"}, {"role", "seller"},
                  {"credit_card", "4111111111111111"}, {"phone", "555-1234"},
                  {"address", "123 Main St"}, {"bank_details", "BANK-001"}}}
    });
    check(resp.value("success", false), "Register seller1");

    resp = send_recv(fd, {
        {"action", "register"},
        {"data", {{"username", "buyer1"}, {"password", "pass456"}, {"role", "buyer"},
                  {"credit_card", "4222222222222222"}, {"phone", "555-5678"},
                  {"address", "456 Oak Ave"}, {"bank_details", "BANK-002"}}}
    });
    check(resp.value("success", false), "Register buyer1");

    // Duplicate registration
    resp = send_recv(fd, {
        {"action", "register"},
        {"data", {{"username", "seller1"}, {"password", "x"}, {"role", "seller"}}}
    });
    check(!resp.value("success", false), "Reject duplicate registration");

    // Login
    resp = send_recv(fd, {
        {"action", "login"},
        {"data", {{"username", "seller1"}, {"password", "pass123"}}}
    });
    check(resp.value("success", false), "Login seller1");
    std::string seller_token = resp.value("token", "");
    check(!seller_token.empty(), "Token received");

    // Invalid login
    resp = send_recv(fd, {
        {"action", "login"},
        {"data", {{"username", "seller1"}, {"password", "wrong"}}}
    });
    check(!resp.value("success", false), "Reject wrong password");

    // Verify token
    resp = send_recv(fd, {
        {"action", "verify_token"},
        {"data", {{"token", seller_token}}}
    });
    check(resp.value("valid", false), "Verify valid token");
    check(resp.value("username", "") == "seller1", "Token maps to correct user");

    // Verify invalid token
    resp = send_recv(fd, {
        {"action", "verify_token"},
        {"data", {{"token", "fake_token_12345"}}}
    });
    check(!resp.value("valid", false), "Reject invalid token");

    close(fd);
}

// ─────────────────────────────────────────────
// Test 2: Market Service — Auction & Bidding
// ─────────────────────────────────────────────
static std::string test_item_id;

static void test_market() {
    std::cout << CYAN << "\n═══ TEST: Market Service ═══\n" << RESET;

    // Login users via Auth
    int auth_fd = connect_tcp(config::AUTH_PORT);
    json resp = send_recv(auth_fd, {
        {"action", "login"},
        {"data", {{"username", "seller1"}, {"password", "pass123"}}}
    });
    std::string seller_token = resp.value("token", "");

    resp = send_recv(auth_fd, {
        {"action", "login"},
        {"data", {{"username", "buyer1"}, {"password", "pass456"}}}
    });
    std::string buyer_token = resp.value("token", "");
    close(auth_fd);

    // Connect seller to market
    int seller_fd = connect_tcp(config::MARKET_PORT);
    check(seller_fd >= 0, "Seller connects to Market");

    // Create auction (first message includes token for auth)
    resp = send_recv(seller_fd, {
        {"action", "create_auction"},
        {"token", seller_token},
        {"data", {{"title", "Vintage Watch"}, {"description", "Rare 1960s Omega"},
                  {"start_price", 100.0}, {"duration_sec", 10}}}
    });
    check(resp.value("success", false), "Create auction");
    test_item_id = resp.value("item_id", "");
    check(!test_item_id.empty(), "Item ID received: " + test_item_id);

    // List auctions
    resp = send_recv(seller_fd, {
        {"action", "list_auctions"},
        {"data", json::object()}
    });
    check(resp.value("success", false), "List auctions");
    check(resp["auctions"].size() > 0, "Auction visible in list");

    // Connect buyer to market
    int buyer_fd = connect_tcp(config::MARKET_PORT);
    check(buyer_fd >= 0, "Buyer connects to Market");

    // Buyer bids
    resp = send_recv(buyer_fd, {
        {"action", "place_bid"},
        {"token", buyer_token},
        {"data", {{"item_id", test_item_id}, {"amount", 150.0}}}
    });
    check(resp.value("success", false), "Bid $150 accepted");

    // Bid too low
    resp = send_recv(buyer_fd, {
        {"action", "place_bid"},
        {"data", {{"item_id", test_item_id}, {"amount", 120.0}}}
    });
    check(!resp.value("success", false), "Bid $120 rejected (too low)");

    // Bid higher
    resp = send_recv(buyer_fd, {
        {"action", "place_bid"},
        {"data", {{"item_id", test_item_id}, {"amount", 200.0}}}
    });
    check(resp.value("success", false), "Bid $200 accepted");

    // Seller tries to bid on own item
    resp = send_recv(seller_fd, {
        {"action", "place_bid"},
        {"data", {{"item_id", test_item_id}, {"amount", 500.0}}}
    });
    check(!resp.value("success", false), "Seller self-bid rejected");

    // Bid on non-existent item
    resp = send_recv(buyer_fd, {
        {"action", "place_bid"},
        {"data", {{"item_id", "ITEM-9999"}, {"amount", 100.0}}}
    });
    check(!resp.value("success", false), "Bid on non-existent item rejected");

    // View auction details
    resp = send_recv(buyer_fd, {
        {"action", "get_auction"},
        {"data", {{"item_id", test_item_id}}}
    });
    check(resp.value("success", false), "Get auction details");
    check(resp.value("current_price", 0.0) == 200.0, "Current price is $200");
    check(resp.value("highest_bidder", "") == "buyer1", "Highest bidder is buyer1");

    // Wait for auction to expire
    std::cout << YELLOW << "  ⏳ Waiting 12s for auction to expire..." << RESET << "\n";
    std::this_thread::sleep_for(std::chrono::seconds(12));

    // Bid after expiry
    resp = send_recv(buyer_fd, {
        {"action", "place_bid"},
        {"data", {{"item_id", test_item_id}, {"amount", 1000.0}}}
    });
    check(!resp.value("success", false), "Bid after expiry rejected");

    // Check results
    resp = send_recv(buyer_fd, {
        {"action", "get_results"},
        {"data", {{"item_id", test_item_id}}}
    });
    check(resp.value("success", false), "Get auction results");
    check(resp.value("winner", "") == "buyer1", "Winner is buyer1");
    check(resp.value("final_price", 0.0) == 200.0, "Final price is $200");

    close(seller_fd);
    close(buyer_fd);
}

// ─────────────────────────────────────────────
// Test 3: Concurrency Stress Test
// ─────────────────────────────────────────────
static void test_concurrency() {
    std::cout << CYAN << "\n═══ TEST: Concurrency (50 threads, same item) ═══\n" << RESET;

    // Register 50 bidders
    int auth_fd = connect_tcp(config::AUTH_PORT);
    std::vector<std::string> tokens;

    for (int i = 0; i < 50; i++) {
        std::string name = "bidder_" + std::to_string(i);
        send_recv(auth_fd, {
            {"action", "register"},
            {"data", {{"username", name}, {"password", "pass"}, {"role", "buyer"}}}
        });
        json resp = send_recv(auth_fd, {
            {"action", "login"},
            {"data", {{"username", name}, {"password", "pass"}}}
        });
        tokens.push_back(resp.value("token", ""));
    }

    // Create an auction (use seller1)
    json resp = send_recv(auth_fd, {
        {"action", "login"},
        {"data", {{"username", "seller1"}, {"password", "pass123"}}}
    });
    std::string seller_token = resp.value("token", "");
    close(auth_fd);

    int seller_fd = connect_tcp(config::MARKET_PORT);
    resp = send_recv(seller_fd, {
        {"action", "create_auction"},
        {"token", seller_token},
        {"data", {{"title", "Stress Test Item"}, {"description", "Concurrency test"},
                  {"start_price", 1.0}, {"duration_sec", 30}}}
    });
    std::string item_id = resp.value("item_id", "");
    check(!item_id.empty(), "Created stress test auction: " + item_id);
    close(seller_fd);

    // 50 threads, each bids with increasing amounts
    std::atomic<int> accepted{0};
    std::atomic<int> rejected{0};
    std::mutex cout_mtx;

    std::vector<std::thread> threads;
    for (int i = 0; i < 50; i++) {
        threads.emplace_back([&, i]() {
            int fd = connect_tcp(config::MARKET_PORT);
            if (fd < 0) return;

            double bid_amount = 10.0 + i * 2.0;  // 10, 12, 14, ..., 108
            json resp = send_recv(fd, {
                {"action", "place_bid"},
                {"token", tokens[i]},
                {"data", {{"item_id", item_id}, {"amount", bid_amount}}}
            });

            if (resp.value("success", false)) {
                accepted++;
            } else {
                rejected++;
            }
            close(fd);
        });
    }

    for (auto& t : threads) t.join();

    std::cout << "  Accepted: " << accepted.load() << ", Rejected: " << rejected.load() << "\n";
    check(accepted.load() + rejected.load() == 50, "All 50 bids processed (no crashes/hangs)");
    check(accepted.load() >= 1, "At least one bid accepted");

    // Verify final state is consistent
    int check_fd = connect_tcp(config::MARKET_PORT);
    resp = send_recv(check_fd, {
        {"action", "get_auction"},
        {"token", tokens[0]},
        {"data", {{"item_id", item_id}}}
    });
    double final_price = resp.value("current_price", 0.0);
    std::cout << "  Final price: $" << std::fixed << std::setprecision(2) << final_price << "\n";
    check(final_price > 1.0, "Price increased from start (no corruption)");
    close(check_fd);
}

// ─────────────────────────────────────────────
// Main
// ─────────────────────────────────────────────
int main() {
    std::cout << "\n" << CYAN << "╔══════════════════════════════════════════════╗" << RESET << "\n";
    std::cout << CYAN << "║     AUCTION SYSTEM — INTEGRATION TESTS        ║" << RESET << "\n";
    std::cout << CYAN << "╚══════════════════════════════════════════════╝" << RESET << "\n";

    test_auth();
    test_market();
    test_concurrency();

    std::cout << "\n" << "══════════════════════════════════════════\n";
    std::cout << GREEN << "  Passed: " << tests_passed << RESET << "\n";
    std::cout << RED << "  Failed: " << tests_failed << RESET << "\n";
    std::cout << "══════════════════════════════════════════\n\n";

    return tests_failed > 0 ? 1 : 0;
}
