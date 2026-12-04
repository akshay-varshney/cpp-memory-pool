#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace pool {

// Single-threaded. Outstanding leases keep the backing array alive.
template<class T>
requires std::is_nothrow_destructible_v<T>
class ObjectPool {
    struct Slot {
        std::optional<T> value;
        Slot* next = nullptr;
    };

    struct State {
        explicit State(std::size_t count)
            : slots(std::make_unique<Slot[]>(count)), capacity(count), available(count) {
            for (auto i = count; i != 0; --i) {
                slots[i - 1].next = head;
                head = &slots[i - 1];
            }
        }

        void recycle(Slot* slot) noexcept {
            slot->value.reset();
            slot->next = head;
            head = slot;
            ++available;
        }

        std::unique_ptr<Slot[]> slots;
        const std::size_t capacity;
        std::size_t available;
        Slot* head = nullptr;
    };

public:
    class Lease {
        friend class ObjectPool;
        std::shared_ptr<State> owner_;
        Slot* slot_ = nullptr;

        Lease(std::shared_ptr<State> owner, Slot* slot) noexcept
            : owner_(std::move(owner)), slot_(slot) {}

    public:
        Lease() noexcept = default;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        Lease(Lease&& other) noexcept
            : owner_(std::move(other.owner_)),
              slot_(std::exchange(other.slot_, nullptr)) {}

        Lease& operator=(Lease&& other) noexcept {
            if (this != &other) {
                reset();
                owner_ = std::move(other.owner_);
                slot_ = std::exchange(other.slot_, nullptr);
            }
            return *this;
        }

        ~Lease() { reset(); }

        void reset() noexcept {
            if (auto* slot = std::exchange(slot_, nullptr)) {
                auto owner = std::move(owner_);
                owner->recycle(slot);
            }
        }

        explicit operator bool() const noexcept { return slot_ != nullptr; }
        T* get() const noexcept {
            return slot_ ? std::addressof(*slot_->value) : nullptr;
        }
        T* operator->() const noexcept { return get(); }
        T& operator*() const noexcept { return *get(); }
    };

    explicit ObjectPool(std::size_t capacity)
        : state_(std::make_shared<State>(capacity)) {}

    ObjectPool(const ObjectPool&) = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

    [[nodiscard]] std::size_t capacity() const noexcept { return state_->capacity; }
    [[nodiscard]] std::size_t available() const noexcept { return state_->available; }
    static constexpr std::size_t slot_bytes() noexcept { return sizeof(Slot); }

    template<class... Args>
    [[nodiscard]] Lease try_acquire(Args&&... args) {
        auto& state = *state_;
        auto* slot = state.head;
        if (!slot) return {};

        // Reserve before invoking user code, which may acquire another slot.
        state.head = slot->next;
        --state.available;
        try {
            slot->value.emplace(std::forward<Args>(args)...);
        } catch (...) {
            state.recycle(slot);
            throw;
        }
        return Lease(state_, slot);
    }

private:
    std::shared_ptr<State> state_;
};

} // namespace pool
