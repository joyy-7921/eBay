#include "market_server.h"
#include <iostream>
#include <csignal>

static MarketServer* g_server = nullptr;

void signal_handler(int) {
    if (g_server) g_server->stop();
    std::cout << "\n[MARKET] Shutting down...\n";
    exit(0);
}

int main() {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    std::cout << "╔════════════════════════════════════╗\n";
    std::cout << "║    MARKET SERVICE - Starting...     ║\n";
    std::cout << "╚════════════════════════════════════╝\n";

    MarketServer server;
    g_server = &server;
    server.start();

    return 0;
}
