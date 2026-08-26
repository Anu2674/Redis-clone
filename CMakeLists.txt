cmake_minimum_required(VERSION 3.10)
project(RedisClone)

# C++17 standard (required for shared_mutex, thread, etc)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++17")

# Enable threading
set(CMAKE_THREAD_PREFER_PTHREAD TRUE)
set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads REQUIRED)

# Add source files
add_executable(redis-clone
    src/main.cpp
    src/server_epoll.cpp
    src/protocol.cpp
    src/store.cpp
    src/commands.cpp
    src/eviction.cpp
    src/aof.cpp
    src/replication.cpp
)

# Include directories
target_include_directories(redis-clone PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Link libraries
target_link_libraries(redis-clone PRIVATE Threads::Threads)

# Windows socket libraries
if(WIN32)
    target_link_libraries(redis-clone PRIVATE ws2_32 wsock32)
endif()

# Add C++17 flags explicitly for older compilers
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    target_compile_options(redis-clone PRIVATE -std=c++17 -pthread)
    target_link_libraries(redis-clone PRIVATE pthread)
endif()

# Test executable
add_executable(redis-test
    src/test.cpp
    src/server_epoll.cpp
    src/protocol.cpp
    src/store.cpp
    src/commands.cpp
    src/eviction.cpp
    src/aof.cpp
    src/replication.cpp
)

target_include_directories(redis-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(redis-test PRIVATE Threads::Threads)

if(WIN32)
    target_link_libraries(redis-test PRIVATE ws2_32 wsock32)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    target_compile_options(redis-test PRIVATE -std=c++17 -pthread)
    target_link_libraries(redis-test PRIVATE pthread)
endif()
