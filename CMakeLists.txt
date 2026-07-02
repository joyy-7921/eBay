cmake_minimum_required(VERSION 3.16)
project(AuctionSystem CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Include paths
include_directories(${CMAKE_SOURCE_DIR}/third_party)

# Find OpenSSL
find_package(OpenSSL REQUIRED)

# ── Common library ──
add_library(common STATIC
    common/protocol.cpp
)
target_include_directories(common PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(common PUBLIC OpenSSL::SSL OpenSSL::Crypto)

# ── Auth Server ──
add_executable(auth_server
    auth_service/main.cpp
    auth_service/auth_server.cpp
)
target_include_directories(auth_server PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(auth_server common pthread)

# ── Market Server ──
add_executable(market_server
    market_service/main.cpp
    market_service/market_server.cpp
    market_service/auction_manager.cpp
    market_service/udp_broadcaster.cpp
)
target_include_directories(market_server PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(market_server common pthread)

# ── Payment Server ──
add_executable(payment_server
    payment_service/main.cpp
    payment_service/payment_server.cpp
)
target_include_directories(payment_server PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(payment_server common pthread)

# ── Client ──
add_executable(client
    client/main.cpp
    client/cli.cpp
)
target_include_directories(client PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(client common pthread)

# ── Integration Test ──
add_executable(test_integration
    tests/test_integration.cpp
)
target_include_directories(test_integration PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_integration common pthread)

# ── Real Life Test ──
add_executable(test_real_life
    tests/test_real_life.cpp
)
target_include_directories(test_real_life PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_real_life common pthread)
