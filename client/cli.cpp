#include "cli.h"
#include "../common/config.h"
#include "../common/protocol.h"

#include <iostream>
#include <iomanip>
#include <sstream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <limits>

// ─────────────────────────────────────────────
// ANSI colors
// ─────────────────────────────────────────────
#define RESET   "\033[0m"
#define BOLD    "\033[1m"
#define RED     "\033[1;31m"
#define GREEN   "\033[1;32m"
#define YELLOW  "\033[1;33m"
#define BLUE    "\033[1;34m"
#define MAGENTA "\033[1;35m"
#define CYAN    "\033[1;36m"
#define DIM     "\033[2m"

AuctionClient::AuctionClient() {}

AuctionClient::~AuctionClient() {
    stop_udp_listener();
    if (auth_fd_ >= 0) close(auth_fd_);
    if (market_fd_ >= 0) close(market_fd_);
}

// ─────────────────────────────────────────────
// Network connections
// ─────────────────────────────────────────────
bool AuctionClient::connect_to_auth() {
    if (auth_fd_ >= 0) return true;

    auth_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (auth_fd_ < 0) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config::AUTH_PORT);
    inet_pton(AF_INET, config::HOST, &addr.sin_addr);

    if (connect(auth_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        close(auth_fd_);
        auth_fd_ = -1;
        return false;
    }
    return true;
}

bool AuctionClient::connect_to_market() {
    if (market_fd_ >= 0) return true;

    market_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (market_fd_ < 0) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config::MARKET_PORT);
    inet_pton(AF_INET, config::HOST, &addr.sin_addr);

    if (connect(market_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        close(market_fd_);
        market_fd_ = -1;
        return false;
    }
    return true;
}

json AuctionClient::send_to_auth(const json& msg) {
    if (!connect_to_auth()) {
        std::cout << RED << "Cannot connect to Auth Service!" << RESET << "\n";
        return {};
    }
    if (!protocol::send_msg(auth_fd_, msg)) {
        close(auth_fd_); auth_fd_ = -1;
        return {};
    }
    json resp = protocol::recv_msg(auth_fd_);
    if (resp.empty()) {
        close(auth_fd_); auth_fd_ = -1;
    }
    return resp;
}

json AuctionClient::send_to_market(const json& msg) {
    if (!connect_to_market()) {
        std::cout << RED << "Cannot connect to Market Service!" << RESET << "\n";
        return {};
    }
    if (!protocol::send_msg(market_fd_, msg)) {
        close(market_fd_); market_fd_ = -1;
        market_authenticated_ = false;
        return {};
    }
    json resp = protocol::recv_msg(market_fd_);
    if (resp.empty()) {
        close(market_fd_); market_fd_ = -1;
        market_authenticated_ = false;
    }
    return resp;
}

void AuctionClient::ensure_market_auth() {
    if (market_authenticated_) return;

    // Send first message with token to authenticate
    json auth_msg = {
        {"action", "list_auctions"},
        {"token", token_},
        {"data", json::object()}
    };
    json resp = send_to_market(auth_msg);
    if (!resp.empty() && resp.value("success", false)) {
        market_authenticated_ = true;
    }
}

// ─────────────────────────────────────────────
// UDP listener for real-time price broadcasts
// ─────────────────────────────────────────────
void AuctionClient::start_udp_listener() {
    udp_fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp_fd_ < 0) return;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = 0;  // Let OS assign port

    if (bind(udp_fd_, (sockaddr*)&addr, sizeof(addr)) < 0) {
        close(udp_fd_);
        udp_fd_ = -1;
        return;
    }

    // Get assigned port
    socklen_t len = sizeof(addr);
    getsockname(udp_fd_, (sockaddr*)&addr, &len);
    udp_port_ = ntohs(addr.sin_port);

    // Set timeout so thread can check running_ flag
    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(udp_fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    udp_running_ = true;
    udp_thread_ = std::thread(&AuctionClient::udp_listen_loop, this);

    // Register with market for broadcasts
    json reg = {
        {"action", "register_udp"},
        {"token", token_},
        {"data", {{"udp_port", udp_port_}}}
    };
    send_to_market(reg);
}

void AuctionClient::stop_udp_listener() {
    udp_running_ = false;
    if (udp_thread_.joinable()) udp_thread_.join();
    if (udp_fd_ >= 0) { close(udp_fd_); udp_fd_ = -1; }
}

void AuctionClient::udp_listen_loop() {
    char buf[config::BUFFER_SIZE];
    while (udp_running_) {
        ssize_t n = recv(udp_fd_, buf, sizeof(buf) - 1, 0);
        if (n <= 0) continue;
        buf[n] = '\0';

        try {
            json msg = json::parse(buf);
            if (msg.value("type", "") == "price_update") {
                std::cout << "\n" << CYAN << "  📢 PRICE UPDATE" << RESET
                          << " │ " << BOLD << msg.value("item_id", "?") << RESET
                          << " │ $" << GREEN << std::fixed << std::setprecision(2)
                          << msg.value("current_price", 0.0) << RESET
                          << " │ Bidder: " << YELLOW
                          << msg.value("highest_bidder", "?") << RESET
                          << " │ Time: " << msg.value("time_remaining_sec", 0) << "s"
                          << " │ seq:" << msg.value("seq", 0)
                          << "\n> " << std::flush;
            }
        } catch (...) {}
    }
}

// ─────────────────────────────────────────────
// UI
// ─────────────────────────────────────────────
void AuctionClient::clear_screen() {
    std::cout << "\033[2J\033[H";
}

void AuctionClient::print_menu() {
    std::cout << "\n";
    std::cout << CYAN << "╔═══════════════════════════════════════════╗" << RESET << "\n";
    std::cout << CYAN << "║" << BOLD << "        🏷️  ONLINE AUCTION SYSTEM  🏷️      " << RESET << CYAN << "║" << RESET << "\n";
    std::cout << CYAN << "╠═══════════════════════════════════════════╣" << RESET << "\n";

    if (!logged_in_) {
        std::cout << CYAN << "║" << RESET << "  1. Register                              " << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  2. Login                                 " << CYAN << "║" << RESET << "\n";
    } else {
        std::cout << CYAN << "║" << RESET << "  " << DIM << "Logged in as: " << GREEN << username_ << " (" << role_ << ")" << RESET;
        // Pad
        int pad = 23 - (int)username_.size() - (int)role_.size();
        for (int i = 0; i < pad; i++) std::cout << " ";
        std::cout << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "╠═══════════════════════════════════════════╣" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  3. Create Auction (sellers)              " << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  4. List Active Auctions                  " << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  5. Place Bid                             " << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  6. View Auction Details                  " << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  7. View Auction Results                  " << CYAN << "║" << RESET << "\n";
        std::cout << CYAN << "║" << RESET << "  8. Logout                                " << CYAN << "║" << RESET << "\n";
    }

    std::cout << CYAN << "║" << RESET << "  9. Exit                                  " << CYAN << "║" << RESET << "\n";
    std::cout << CYAN << "╚═══════════════════════════════════════════╝" << RESET << "\n";
    std::cout << "> ";
}

void AuctionClient::run() {
    clear_screen();
    std::cout << BOLD << MAGENTA
              << "  ___         _   _              ___         _\n"
              << " / _ \\ _  _ | |_(_)___ _ _     / __| _  _ __| |_ ___ _ __\n"
              << "| (_| | || ||  _| / _ | ' \\    \\__ \\| || (_-|  _/ -_| '  \\\n"
              << " \\___/\\_,_|  \\__|_\\___/_||_|   |___/ \\_, /__/\\__\\___|_|_|_|\n"
              << "                                      |__/\n"
              << RESET << "\n";

    while (true) {
        print_menu();

        int choice;
        if (!(std::cin >> choice)) {
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            continue;
        }
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');

        switch (choice) {
            case 1: do_register(); break;
            case 2: do_login(); break;
            case 3: if (logged_in_) do_create_auction(); break;
            case 4: if (logged_in_) do_list_auctions(); break;
            case 5: if (logged_in_) do_place_bid(); break;
            case 6: if (logged_in_) do_view_auction(); break;
            case 7: if (logged_in_) do_view_results(); break;
            case 8: if (logged_in_) do_logout(); break;
            case 9:
                stop_udp_listener();
                std::cout << YELLOW << "Goodbye!\n" << RESET;
                return;
            default:
                std::cout << RED << "Invalid choice\n" << RESET;
        }
    }
}

// ─────────────────────────────────────────────
// Actions
// ─────────────────────────────────────────────
void AuctionClient::do_register() {
    std::string username, password, role;
    std::string credit_card, phone, address, bank;

    std::cout << BOLD << "\n── Register ──\n" << RESET;
    std::cout << "Username: "; std::getline(std::cin, username);
    std::cout << "Password: "; std::getline(std::cin, password);
    std::cout << "Role (buyer/seller/both): "; std::getline(std::cin, role);
    if (role.empty()) role = "both";
    std::cout << "Credit Card: "; std::getline(std::cin, credit_card);
    std::cout << "Phone: "; std::getline(std::cin, phone);
    std::cout << "Address: "; std::getline(std::cin, address);
    std::cout << "Bank Details: "; std::getline(std::cin, bank);

    json msg = {
        {"action", "register"},
        {"data", {
            {"username", username},
            {"password", password},
            {"role", role},
            {"credit_card", credit_card},
            {"phone", phone},
            {"address", address},
            {"bank_details", bank}
        }}
    };

    json resp = send_to_auth(msg);
    if (resp.empty()) return;

    if (resp.value("success", false)) {
        std::cout << GREEN << "✅ " << resp.value("message", "Registered!") << RESET << "\n";
    } else {
        std::cout << RED << "❌ " << resp.value("error", "Registration failed") << RESET << "\n";
    }
}

void AuctionClient::do_login() {
    std::string username, password;

    std::cout << BOLD << "\n── Login ──\n" << RESET;
    std::cout << "Username: "; std::getline(std::cin, username);
    std::cout << "Password: "; std::getline(std::cin, password);

    json msg = {
        {"action", "login"},
        {"data", {{"username", username}, {"password", password}}}
    };

    json resp = send_to_auth(msg);
    if (resp.empty()) return;

    if (resp.value("success", false)) {
        token_ = resp.value("token", "");
        username_ = resp.value("username", "");
        role_ = resp.value("role", "");
        logged_in_ = true;
        market_authenticated_ = false;

        std::cout << GREEN << "✅ Logged in as " << username_
                  << " (role: " << role_ << ")" << RESET << "\n";

        // Start UDP listener for price broadcasts
        start_udp_listener();
    } else {
        std::cout << RED << "❌ " << resp.value("error", "Login failed") << RESET << "\n";
    }
}

void AuctionClient::do_create_auction() {
    std::string title, desc;
    double start_price;
    int duration;

    std::cout << BOLD << "\n── Create Auction ──\n" << RESET;
    std::cout << "Title: "; std::getline(std::cin, title);
    std::cout << "Description: "; std::getline(std::cin, desc);
    std::cout << "Starting Price ($): "; std::cin >> start_price;
    std::cout << "Duration (seconds): "; std::cin >> duration;
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');

    json msg = {
        {"action", "create_auction"},
        {"token", token_},
        {"data", {
            {"title", title},
            {"description", desc},
            {"start_price", start_price},
            {"duration_sec", duration}
        }}
    };

    json resp = send_to_market(msg);
    if (resp.empty()) return;

    if (resp.value("success", false)) {
        std::cout << GREEN << "✅ Auction created! ID: "
                  << resp.value("item_id", "?") << RESET << "\n";
    } else {
        std::cout << RED << "❌ " << resp.value("error", "Failed") << RESET << "\n";
    }
}

void AuctionClient::do_list_auctions() {
    json msg = {
        {"action", "list_auctions"},
        {"token", token_},
        {"data", json::object()}
    };

    json resp = send_to_market(msg);
    if (resp.empty()) return;

    if (!resp.value("success", false)) {
        std::cout << RED << "❌ " << resp.value("error", "Failed") << RESET << "\n";
        return;
    }

    auto auctions = resp.value("auctions", json::array());
    if (auctions.empty()) {
        std::cout << YELLOW << "No active auctions.\n" << RESET;
        return;
    }

    std::cout << "\n" << BOLD << "Active Auctions:" << RESET << "\n";
    std::cout << "┌────────────┬──────────────────────┬──────────┬──────────────┬──────────┐\n";
    std::cout << "│ " << BOLD << "ID" << RESET << "         │ "
              << BOLD << "Title" << RESET << "                │ "
              << BOLD << "Price" << RESET << "    │ "
              << BOLD << "Top Bidder" << RESET << "   │ "
              << BOLD << "Time(s)" << RESET << "  │\n";
    std::cout << "├────────────┼──────────────────────┼──────────┼──────────────┼──────────┤\n";

    for (auto& a : auctions) {
        std::string id = a.value("item_id", "?");
        std::string title = a.value("title", "?");
        if (title.size() > 20) title = title.substr(0, 17) + "...";
        double price = a.value("current_price", 0.0);
        std::string bidder = a.value("highest_bidder", "-");
        if (bidder.empty()) bidder = "-";
        if (bidder.size() > 12) bidder = bidder.substr(0, 9) + "...";
        int64_t remaining = a.value("time_remaining_sec", 0);

        std::ostringstream price_ss;
        price_ss << "$" << std::fixed << std::setprecision(2) << price;

        printf("│ %-10s │ %-20s │ %8s │ %-12s │ %6llds  │\n",
               id.c_str(), title.c_str(), price_ss.str().c_str(),
               bidder.c_str(), (long long)remaining);
    }
    std::cout << "└────────────┴──────────────────────┴──────────┴──────────────┴──────────┘\n";
}

void AuctionClient::do_place_bid() {
    std::string item_id;
    double amount;

    std::cout << BOLD << "\n── Place Bid ──\n" << RESET;
    std::cout << "Item ID: "; std::getline(std::cin, item_id);
    std::cout << "Bid Amount ($): "; std::cin >> amount;
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');

    json msg = {
        {"action", "place_bid"},
        {"token", token_},
        {"data", {{"item_id", item_id}, {"amount", amount}}}
    };

    json resp = send_to_market(msg);
    if (resp.empty()) return;

    if (resp.value("success", false)) {
        std::cout << GREEN << "✅ " << resp.value("message", "Bid accepted!")
                  << " | Current price: $" << std::fixed << std::setprecision(2)
                  << resp.value("current_price", 0.0) << RESET << "\n";
    } else {
        std::cout << RED << "❌ " << resp.value("message", "Bid rejected") << RESET << "\n";
    }
}

void AuctionClient::do_view_auction() {
    std::string item_id;
    std::cout << BOLD << "\n── View Auction Details ──\n" << RESET;
    std::cout << "Item ID: "; std::getline(std::cin, item_id);

    json msg = {
        {"action", "get_auction"},
        {"token", token_},
        {"data", {{"item_id", item_id}}}
    };

    json resp = send_to_market(msg);
    if (resp.empty()) return;

    if (!resp.value("success", false)) {
        std::cout << RED << "❌ " << resp.value("error", "Not found") << RESET << "\n";
        return;
    }

    std::cout << "\n" << BOLD << "Auction Details:" << RESET << "\n";
    std::cout << "  ID:          " << resp.value("item_id", "?") << "\n";
    std::cout << "  Title:       " << BOLD << resp.value("title", "?") << RESET << "\n";
    std::cout << "  Description: " << resp.value("description", "?") << "\n";
    std::cout << "  Seller:      " << resp.value("seller", "?") << "\n";
    std::cout << "  Start Price: $" << std::fixed << std::setprecision(2)
              << resp.value("start_price", 0.0) << "\n";
    std::cout << "  Current:     " << GREEN << "$" << resp.value("current_price", 0.0)
              << RESET << "\n";
    std::cout << "  Top Bidder:  " << YELLOW << resp.value("highest_bidder", "-") << RESET << "\n";
    std::cout << "  Time Left:   " << resp.value("time_remaining_sec", 0) << "s\n";
    std::cout << "  Status:      " << resp.value("status", "?") << "\n";
    std::cout << "  Total Bids:  " << resp.value("num_bids", 0) << "\n";

    auto bids = resp.value("bid_history", json::array());
    if (!bids.empty()) {
        std::cout << "\n  " << BOLD << "Bid History:" << RESET << "\n";
        for (auto& b : bids) {
            std::cout << "    • " << b.value("bidder", "?") << " bid $"
                      << std::fixed << std::setprecision(2) << b.value("amount", 0.0) << "\n";
        }
    }
}

void AuctionClient::do_view_results() {
    std::string item_id;
    std::cout << BOLD << "\n── Auction Results ──\n" << RESET;
    std::cout << "Item ID: "; std::getline(std::cin, item_id);

    json msg = {
        {"action", "get_results"},
        {"token", token_},
        {"data", {{"item_id", item_id}}}
    };

    json resp = send_to_market(msg);
    if (resp.empty()) return;

    if (!resp.value("success", false)) {
        std::cout << RED << "❌ " << resp.value("error", "Not available") << RESET << "\n";
        return;
    }

    std::cout << "\n" << GREEN << BOLD << "🏆 AUCTION RESULTS" << RESET << "\n";
    std::cout << "  Item:        " << resp.value("title", "?") << "\n";
    std::cout << "  Winner:      " << YELLOW << BOLD << resp.value("winner", "No winner")
              << RESET << "\n";
    std::cout << "  Final Price: " << GREEN << "$" << std::fixed << std::setprecision(2)
              << resp.value("final_price", 0.0) << RESET << "\n";
    std::cout << "  Total Bids:  " << resp.value("total_bids", 0) << "\n";
}

void AuctionClient::do_logout() {
    json msg = {
        {"action", "logout"},
        {"data", {{"token", token_}}}
    };
    send_to_auth(msg);

    stop_udp_listener();
    token_.clear();
    username_.clear();
    role_.clear();
    logged_in_ = false;
    market_authenticated_ = false;

    // Close market connection (flag reset)
    if (market_fd_ >= 0) { close(market_fd_); market_fd_ = -1; }

    std::cout << GREEN << "✅ Logged out successfully\n" << RESET;
}
