# C++ Memory Pool

## Project overview

`cpp-memory-pool` is a header-only C++20 library for applications that repeatedly create and destroy objects of the same type. It reserves storage upfront and reuses that storage throughout the application’s lifetime.

Consider an order book that processes millions of orders over a trading session but holds at most 10,000 live orders at once. A pool of 10,000 slots can serve the entire session. When an order leaves the book, its slot becomes available for the next order.

The project explores three questions in low-latency C++ development.

- **Allocation overhead** — How much work can we move from the request path to startup?
- **Fragmentation** — How much memory do fixed-size slots save or waste?
- **Cache locality** — When does reusing nearby memory help?

The current implementation has a fixed capacity and supports one object type per pool. It is designed for single-threaded use. Applications must handle exhaustion explicitly.

## Implementation

[`ObjectPool<T>`](include/object_pool.hpp) stores a contiguous array of slots. Each slot contains a `std::optional<T>` and a pointer used to link available slots into a free list.

1. **Initialize.** The pool allocates the array and links all slots. It constructs no instances of `T` at this stage.
2. **Acquire.** `try_acquire()` removes the first free slot and constructs an object in place. If construction throws, the pool restores the slot and propagates the exception.
3. **Use.** The caller receives a move-only handle called a lease. The object stays at the same address while the lease owns it.
4. **Release.** Calling `reset()` or letting the lease go out of scope destroys the object and puts its slot at the front of the free list.

Acquisition and release each require constant-time bookkeeping. The cost of constructing and destroying `T` depends on the type.

### Example of slot reuse

| Action | Slot 0 | Slot 1 | Next available slot |
| --- | --- | --- | --- |
| Initialize | Free | Free | 0 |
| Acquire A | A | Free | 1 |
| Acquire B | A | B | None |
| Release A | Free | B | 0 |
| Acquire C | C | B | None |

C occupies the storage previously used by A. Any pointer borrowed from A expires when A is released.

## How to use

Add `include/` to your compiler’s header search path or link the CMake interface target `object_pool`. This example uses one slot to demonstrate exhaustion and recovery.

```cpp
#include "object_pool.hpp"
#include <cassert>

struct Order {
    int id;
    int price_ticks;
};

int main() {
    pool::ObjectPool<Order> orders(1);

    auto first = orders.try_acquire(Order{101, 9950});
    if (!first) return 1;
    first->price_ticks = 9960;

    auto second = orders.try_acquire(Order{102, 9970});
    assert(!second);  // The only slot is occupied.

    first.reset();
    second = orders.try_acquire(Order{102, 9970});
    if (!second) return 1;

    assert(second->id == 102);
    // Scope exit returns the slot automatically.
}
```

Save the example as `example.cpp` in the repository root and run it with a C++20 compiler.

```sh
c++ -std=c++20 -Iinclude example.cpp -o example
./example
```

## Use cases

| Workload | What occupies a slot | When the application releases it |
| --- | --- | --- |
| Limit order book | One resting order | Full execution or cancellation |
| Market data processing | One decoded update | After the consumer processes it |
| Simulation | One active entity | When the entity leaves the simulation |

Size the pool for peak simultaneous demand. Decide what happens at capacity, such as applying backpressure or rejecting new work. For workloads with unpredictable growth, mixed allocation sizes or concurrent access, evaluate a general-purpose allocator or a suitable synchronized resource.

## Build and run

Use one pool per object type and thread. No external dependencies. Requires CMake 3.20+ and a C++20 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/pool_bench
```

## API

| Operation | Result | Pool bookkeeping |
| --- | --- | --- |
| `ObjectPool<T>(n)` | Reserve and link n slots | O(n) |
| `try_acquire(args...)` | Construct T in place or return an empty lease | O(1) |
| `lease.reset()` | Destroy the object and return its slot | O(1) |
| `available()`, `capacity()` | Free and total slot counts | O(1) |
| `slot_bytes()` | Storage per slot including padding | Compile-time constant |

## Ownership and failure behavior

- Capacity is fixed, including zero. Construction allocates contiguous slots and links them in O(capacity). Allocation failure during setup propagates.
- Acquisition pops a free slot. Release pushes it back. Both take O(1) bookkeeping and perform no additional pool allocations. User constructors and destructors have their own costs. Constructor exceptions restore capacity and propagate. Destructors must be nonthrowing.
- A move-only Lease supports reset and pointer access. Check it before dereferencing. Borrowed pointers expire on release. A lease can outlive the pool because it shares ownership of the backing state. This adds reference counting and retains the entire array until the last owner disappears. Avoid storing leases inside objects in the same pool, which can create ownership cycles.
- All operations including lease destruction require external synchronization if shared across threads. Shared ownership alone provides no free-list synchronization.

## Memory and performance

Every free slot fits any object of the chosen type, so scattered free slots do not prevent acquisition. Unused capacity stays reserved. Each slot includes optional lifetime state, a next pointer and possible alignment padding. Multiply slot_bytes() by capacity for array bytes, excluding allocator and state overhead. Over-aligned objects can be expensive.

Contiguous storage favors sequential initial allocation. LIFO reuse may revisit warm cache lines. Random release can disrupt traversal locality. Measure cache misses separately on representative workloads.

## Reading benchmark results

The [benchmark](bench/main.cpp) compares the pool with `new/delete` and `std::pmr::unsynchronized_pool_resource`. It warms up each implementation, then times 2,000 batches of 256 acquisitions followed by releases. Percentiles describe batch averages in ns per pair. They cannot establish individual tail latency. Timing includes handle management, vector operations and a volatile pointer store. Repeat on an idle machine. PMR and new can grow while this pool has a hard limit.

## Validation

[CTest](tests/test.cpp) runs release-safe checks including exhaustion, alignment, exception recovery, ownership transfer and 100,000 seeded operations. [GitHub Actions](.github/workflows/ci.yml) runs GCC and Clang with address and undefined behavior sanitizers.

## Roadmap

Next steps include variable-size classes, a PMR resource adapter with explicit alignment and fallback rules, concurrent variants, and individual latency and cache profiling. This typed pool cannot directly satisfy arbitrary contiguous STL allocation requests.
