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
// Real Life Scenario: Snipe Bidding
// ─────────────────────────────────────────────
static void test_snipe_bidding_scenario() {
    std::cout << CYAN << "\n═══ TEST: Real Life Scenario - 5 Clients Bidding ═══\n" << RESET;

    int auth_fd = connect_tcp(config::AUTH_PORT);
    check(auth_fd >= 0, "Connect to Auth Service");

    // Register 1 seller and 5 buyers
    std::vector<std::string> buyer_tokens(5);
    
    send_recv(auth_fd, {
        {"action", "register"},
        {"data", {{"username", "apple_store"}, {"password", "pass123"}, {"role", "seller"},
                  {"credit_card", "1111"}, {"phone", "111"}, {"address", "Apple Park"}, {"bank_details", "B1"}}}
    });
    json resp = send_recv(auth_fd, {
        {"action", "login"},
        {"data", {{"username", "apple_store"}, {"password", "pass123"}}}
    });
    std::string seller_token = resp.value("token", "");

    for (int i = 0; i < 5; i++) {
        std::string buyer_name = "buyer_" + std::to_string(i + 1);
        send_recv(auth_fd, {
            {"action", "register"},
            {"data", {{"username", buyer_name}, {"password", "pass"}, {"role", "buyer"},
                      {"credit_card", "2222"}, {"phone", "222"}, {"address", "Home"}, {"bank_details", "B2"}}}
        });
        resp = send_recv(auth_fd, {
            {"action", "login"},
            {"data", {{"username", buyer_name}, {"password", "pass"}}}
        });
        buyer_tokens[i] = resp.value("token", "");
    }
    close(auth_fd);

    // Seller creates auction
    int seller_fd = connect_tcp(config::MARKET_PORT);
    resp = send_recv(seller_fd, {
        {"action", "create_auction"},
        {"token", seller_token},
        {"data", {{"title", "iPhone 15 Pro"}, {"description", "Brand new"},
                  {"start_price", 800.0}, {"duration_sec", 6}}} // Short duration for test
    });
    std::string item_id = resp.value("item_id", "");
    check(!item_id.empty(), "Seller 'apple_store' created auction for iPhone 15 Pro");
    close(seller_fd);

    // Simulate 5 buyers bidding concurrently
    std::vector<std::thread> buyer_threads;
    std::atomic<int> accepted_bids{0};
    
    std::cout << YELLOW << "  Buyers are analyzing the auction and placing bids...\n" << RESET;

    for (int i = 0; i < 5; i++) {
        buyer_threads.emplace_back([&, i]() {
            int fd = connect_tcp(config::MARKET_PORT);
            if (fd < 0) return;

            // Introduce slight random delays to simulate real users
            std::this_thread::sleep_for(std::chrono::milliseconds(100 * (i + 1)));

            double bid_amounts[] = {850.0, 820.0, 900.0, 950.0, 880.0};
            
            json bid_resp = send_recv(fd, {
                {"action", "place_bid"},
                {"token", buyer_tokens[i]},
                {"data", {{"item_id", item_id}, {"amount", bid_amounts[i]}}}
            });

            if (bid_resp.value("success", false)) {
                accepted_bids++;
            }
            
            // Buyer 4 tries to snipe at the last second
            if (i == 3) {
                std::this_thread::sleep_for(std::chrono::milliseconds(4000));
                send_recv(fd, {
                    {"action", "place_bid"},
                    {"data", {{"item_id", item_id}, {"amount", 1000.0}}}
                });
            }

            close(fd);
        });
    }

    for (auto& t : buyer_threads) t.join();

    check(accepted_bids.load() > 0, "Concurrent bidding processed without errors");

    // Wait for auction to expire
    std::cout << YELLOW << "  ⏳ Waiting 6s for auction to expire...\n" << RESET;
    std::this_thread::sleep_for(std::chrono::seconds(6));

    // Verify results
    int check_fd = connect_tcp(config::MARKET_PORT);
    // Authenticate first before checking results
    json auth_check_msg = {
        {"action", "list_auctions"},
        {"token", buyer_tokens[0]},
        {"data", json::object()}
    };
    send_recv(check_fd, auth_check_msg);

    resp = send_recv(check_fd, {
        {"action", "get_results"},
        {"data", {{"item_id", item_id}}}
    });
    
    check(resp.value("success", false), "Get auction results");
    double final_price = resp.value("final_price", 0.0);
    std::string winner = resp.value("winner", "");
    
    std::cout << GREEN << "  Final Price: $" << final_price << "\n";
    std::cout << "  Winner: " << winner << RESET << "\n";
    
    check(final_price == 1000.0, "Sniper (Buyer 4) won with highest bid of $1000");
    check(winner == "buyer_4", "Correct winner assigned");

    close(check_fd);
}

int main() {
    std::cout << "\n" << CYAN << "╔══════════════════════════════════════════════╗" << RESET << "\n";
    std::cout << CYAN << "║   AUCTION SYSTEM — REAL LIFE SCENARIO TEST   ║" << RESET << "\n";
    std::cout << CYAN << "╚══════════════════════════════════════════════╝" << RESET << "\n";

    test_snipe_bidding_scenario();

    std::cout << "\n" << "══════════════════════════════════════════\n";
    std::cout << GREEN << "  Passed: " << tests_passed << RESET << "\n";
    std::cout << RED << "  Failed: " << tests_failed << RESET << "\n";
    std::cout << "══════════════════════════════════════════\n\n";

    return tests_failed > 0 ? 1 : 0;
}
