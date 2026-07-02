# Distributed Online Auction System

A microservices-based auction engine built in C++17, featuring real-time bidding with fine-grained concurrency control, UDP price broadcasts, and secure payment processing.

## Architecture

```
┌─────────┐    TCP     ┌──────────────┐    TCP     ┌─────────────┐
│  Client  │◄─────────►│  Auth :5001  │◄──────────►│ Market :5002│
│  (CLI)   │           └──────────────┘            │             │
│          │◄─────────────────TCP──────────────────►│  Auction    │
│          │◄╌╌╌╌╌╌╌╌╌╌╌╌╌UDP :5003╌╌╌╌╌╌╌╌╌╌╌╌╌╌│  Manager    │
└─────────┘           (price broadcasts)           │             │
                                                   │  UDP Bcast  │
                                                   └──────┬──────┘
                                                          │ TCP
                                                   ┌──────▼──────┐
                                                   │Payment :5004│
                                                   └─────────────┘
```

## Key Design Decisions

### Fine-Grained Locking (not queues)
Each `AuctionItem` has its own `std::mutex`. Bids on **different items** proceed in **parallel** with zero contention. Bids on the **same item** are serialized under the item-level lock (held for microseconds during price comparison + update only).

### Auth Flag Pattern
Instead of calling the Auth Service on every request, the Market Service verifies the client's token **once** on the first message and sets a per-connection `is_authenticated` flag. All subsequent messages on that TCP connection skip authentication entirely.

### HMAC-Signed Payments
When an auction completes, the Market Service sends the final price to the Payment Service with an HMAC-SHA256 signature. This prevents price tampering — even if someone connects directly to the Payment Service, they cannot forge a valid payment request.

### UDP Price Broadcasts
Real-time price updates are broadcast via UDP for minimal latency. Each broadcast includes a sequence number so clients can detect dropped packets.

## Build & Run

### Prerequisites
- C++17 compiler (GCC 7+ / Clang 5+)
- CMake 3.16+
- OpenSSL development libraries (`libssl-dev`)

### Build
```bash
cd eBay
mkdir -p build && cd build
cmake ..
make -j$(nproc)
```

### Run (4 terminals)
```bash
# Terminal 1 - Auth Service
./build/auth_server

# Terminal 2 - Payment Service
./build/payment_server

# Terminal 3 - Market Service
./build/market_server

# Terminal 4+ - Clients
./build/client
```

### Run Integration Tests
```bash
# Start all 3 services first, then:
./build/test_integration
```

## Project Structure
```
eBay/
├── CMakeLists.txt
├── common/               # Shared library
│   ├── config.h          # Port/host constants
│   ├── models.h          # Data structures (User, AuctionItem, Bid)
│   ├── protocol.h/cpp    # TCP message framing + crypto utilities
├── auth_service/          # Authentication microservice
│   ├── auth_server.h/cpp # Register, login, token verify
│   └── main.cpp
├── market_service/        # Core auction engine
│   ├── auction_manager.h/cpp  # Bidding logic + fine-grained locking
│   ├── market_server.h/cpp    # TCP server + auth flag + routing
│   ├── udp_broadcaster.h/cpp  # Real-time price broadcasts
│   └── main.cpp
├── payment_service/       # Payment processing
│   ├── payment_server.h/cpp   # HMAC-verified payment handling
│   └── main.cpp
├── client/                # Interactive CLI
│   ├── cli.h/cpp          # Menu + UDP listener + color output
│   └── main.cpp
└── tests/
    └── test_integration.cpp   # 32 tests: auth, bidding, expiry, concurrency
```

## Test Results
```
  ✅ 32/32 tests passed
  - Auth: register, login, token verify, duplicates, invalid creds
  - Market: create, bid accept/reject, self-bid block, expiry, results
  - Payment: HMAC verification, transaction processing
  - Concurrency: 50 threads bidding simultaneously, no corruption
```
