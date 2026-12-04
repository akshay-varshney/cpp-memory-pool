# cpp-memory-pool

A header-only C++20 object pool for workloads with a known upper bound on live objects. For example, an order processor can reserve 10,000 slots at startup and explicitly handle overload when all slots are occupied.

[Implementation](include/object_pool.hpp) · [Validation tests](tests/test.cpp) · [Benchmark](bench/main.cpp) · [CI](.github/workflows/ci.yml)

## Build and run

Use one pool per object type and thread. No external dependencies. Requires CMake 3.20+ and a C++20 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/pool_bench
```

## Using the pool

Add the include directory to your compiler search path or link the CMake interface target `object_pool`.

```cpp
#include "object_pool.hpp"
struct Order { int id; double price; };

int main() {
    pool::ObjectPool<Order> orders(1024);
    auto order = orders.try_acquire(Order{7, 99.5});
    if (!order) return 1; // exhausted
    order->price = 100;
    // Scope exit destroys the order and returns the slot.
}
```

## API

| Operation | Result | Pool bookkeeping |
| --- | --- | --- |
| `ObjectPool<T>(n)` | Reserve and link n slots | O(n) |
| `try_acquire(args...)` | Construct T in place or return an empty lease | O(1) |
| `lease.reset()` | Destroy the object and return its slot | O(1) |
| `available()`, `capacity()` | Free and total slot counts | O(1) |
| `slot_bytes()` | Storage per slot including padding | Compile-time constant |

## How reuse works

Suppose a pool has three slots. Acquiring A and B consumes slots 0 and 1. Releasing A puts slot 0 at the front of the free list. The next acquisition constructs a fresh object in slot 0 while B stays at its original address. No live object moves. A pointer previously borrowed from A must be discarded.

The implementation uses `std::optional<T>` to manage each object's lifetime and a separate next pointer to link free slots. A move-only lease returns its slot automatically, including during exception unwinding.

## Ownership and failure behavior

- Capacity is fixed, including zero. Construction allocates contiguous slots and links them in O(capacity). Allocation failure during setup propagates.
- Acquisition pops a free slot. Release pushes it back. Both take O(1) bookkeeping and perform no additional pool allocations. User constructors and destructors have their own costs. Constructor exceptions restore capacity and propagate. Destructors must be nonthrowing.
- A move-only Lease supports reset and pointer access. Check it before dereferencing. Borrowed pointers expire on release. A lease can outlive the pool because it shares ownership of the backing state. This adds reference counting and retains the entire array until the last owner disappears. Avoid storing leases inside objects in the same pool, which can create ownership cycles.
- All operations including lease destruction require external synchronization if shared across threads. Shared ownership alone provides no free-list synchronization.

## Memory and performance

Every free slot fits any object of the chosen type, so scattered free slots do not prevent acquisition. Unused capacity stays reserved. Each slot includes optional lifetime state, a next pointer and possible alignment padding. Multiply slot_bytes() by capacity for array bytes, excluding allocator and state overhead. Over-aligned objects can be expensive.

Contiguous storage favors sequential initial allocation. LIFO reuse may revisit warm cache lines. Random release can disrupt traversal locality. Measure cache misses separately on representative workloads.

## Reading benchmark results

The benchmark compares the pool with `new/delete` and `std::pmr::unsynchronized_pool_resource`. It warms up each implementation, then times 2,000 batches of 256 acquisitions followed by releases. Percentiles describe batch averages in ns per pair. They cannot establish individual tail latency. Timing includes handle management, vector operations and a volatile pointer store. Repeat on an idle machine. PMR and new can grow while this pool has a hard limit.

## Validation and roadmap

CTest runs release-safe checks including exhaustion, alignment, exception recovery, ownership transfer and 100,000 seeded operations. GitHub Actions runs GCC and Clang with address and undefined behavior sanitizers.

Next steps include variable-size classes, a PMR resource adapter with explicit alignment and fallback rules, concurrent variants, and individual latency and cache profiling. This typed pool cannot directly satisfy arbitrary contiguous STL allocation requests.
