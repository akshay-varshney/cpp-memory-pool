#include "object_pool.hpp"
#include <cstdint>
#include <random>
#include <set>
#include <stdexcept>
#include <vector>

#define CHECK(expr) do { if (!(expr)) throw std::logic_error(#expr); } while (false)

struct alignas(128) Order {
    static inline int live = 0;
    int id;
    explicit Order(int n) : id(n) {
        if (n < 0) throw std::invalid_argument("negative id");
        ++live;
    }
    Order(const Order&) = delete;
    ~Order() { --live; }
};

int main() {
    using Pool = pool::ObjectPool<Order>;
    static_assert(!std::is_copy_constructible_v<Pool::Lease>);
    CHECK(!Pool(0).try_acquire(0));
    Pool::Lease survivor;
    {
        Pool p(2);
        try {
            auto unexpected = p.try_acquire(-1);
            CHECK(false);
        } catch (const std::invalid_argument&) {}
        CHECK(p.available() == 2);
        auto a = p.try_acquire(1);
        auto b = p.try_acquire(2);
        CHECK(a && b && a.get() != b.get() && !p.try_acquire(3));
        auto address = a.get();
        CHECK(reinterpret_cast<std::uintptr_t>(address) % alignof(Order) == 0);
        a.reset();
        a.reset();
        auto c = p.try_acquire(4);
        CHECK(c.get() == address && c->id == 4);
        b = std::move(c);
        CHECK(!c && Order::live == 1 && p.available() == 1);
        survivor = std::move(b);
    }
    CHECK(survivor->id == 4);
    survivor.reset();
    CHECK(Order::live == 0);

    Pool p(64);
    std::mt19937 rng(42);
    std::vector<Pool::Lease> held;
    std::set<Order*> active;
    for (int i = 0; i < 100000; ++i) {
        if (held.empty() || rng() % 2) {
            auto item = p.try_acquire(i);
            CHECK(bool(item) == (held.size() < p.capacity()));
            if (item) {
                CHECK(active.insert(item.get()).second);
                held.push_back(std::move(item));
            }
        } else {
            auto index = rng() % held.size();
            CHECK(active.erase(held[index].get()) == 1);
            std::swap(held[index], held.back());
            held.pop_back();
        }
        CHECK(p.available() + held.size() == p.capacity());
        CHECK(Order::live == static_cast<int>(held.size()));
    }
    held.clear();
    CHECK(Order::live == 0 && p.available() == p.capacity());
}
