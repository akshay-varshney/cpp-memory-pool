#include "object_pool.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <memory_resource>
#include <vector>

struct Order { long long id, price, quantity, timestamp; };
using Clock = std::chrono::steady_clock;
static const Order* volatile observed;

template<class Acquire, class Release>
void measure(const char* name, Acquire acquire, Release release) {
    constexpr int batch = 256;
    std::vector<decltype(acquire())> held;
    held.reserve(batch);
    std::vector<double> samples;
    for (int round = -100; round < 2000; ++round) {
        auto start = Clock::now();
        for (int i = 0; i < batch; ++i) {
            held.push_back(acquire());
            observed = &*held.back();
        }
        for (auto& item : held) release(item);
        held.clear();
        auto elapsed = Clock::now() - start;
        if (round >= 0)
            samples.push_back(std::chrono::duration<double, std::nano>(elapsed).count() / batch);
    }
    std::sort(samples.begin(), samples.end());
    std::cout << name << " batch mean ns/pair, p50 " << samples[999]
              << ", p99 " << samples[1979] << '\n';
}

int main() {
    pool::ObjectPool<Order> pool(256);
    std::pmr::unsynchronized_pool_resource resource;
    std::pmr::polymorphic_allocator<Order> alloc(&resource);
    std::cout << "Payload bytes " << sizeof(Order) << ", slot bytes "
              << pool.slot_bytes() << '\n';
    measure("new/delete", [] { return new Order{}; }, [](Order* p) { delete p; });
    measure("PMR", [&] { return alloc.new_object<Order>(); },
            [&](Order* p) { alloc.delete_object(p); });
    measure("ObjectPool", [&] { return pool.try_acquire(); },
            [](auto& lease) { lease.reset(); });
}
