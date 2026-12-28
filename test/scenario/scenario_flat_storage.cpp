// P3-B ABI v16 representation regression. Contract: ordered typed inline values,
// stable opaque slots, any-equivalent copy semantics and unchanged admission tags.
// Allocation checks are executable-local; production has no probe or legacy-map flag.
#include <utils/flat_storage.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "scenario_harness.h"

namespace allocation_probe {
thread_local bool enabled = false;
thread_local std::size_t count = 0;
}
void* operator new(std::size_t size) {
    if (void* p = std::malloc(size ? size : 1)) {
        if (allocation_probe::enabled) ++allocation_probe::count;
        return p;
    }
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {
struct TinyRuntime { int value = 17; };
struct ThrowingRuntime {
    static inline int live = 0;
    static inline bool throw_copy = false;
    ThrowingRuntime() { ++live; }
    ThrowingRuntime(const ThrowingRuntime&) {
        if (throw_copy) throw 73;
        ++live;
    }
    ThrowingRuntime(ThrowingRuntime&&) noexcept { ++live; }
    ~ThrowingRuntime() { --live; }
};

void test_typed_copy_allocations() {
    for (int n : {0, 1, 3, 8}) {
        FlatStorage source;
        for (int i = 0; i < n; ++i) source.emplace(i, i * 3);
        allocation_probe::count = 0;
        allocation_probe::enabled = true;
        FlatStorage copy(source);
        FlatStorage assigned;
        assigned = source;
        allocation_probe::enabled = false;
        const auto allocations = allocation_probe::count;
        std::fprintf(stderr, "FLAT_STORAGE_COPY n=%d allocations=%zu\n", n, allocations);
        CHECK_EQ(allocations, 0, "0..8 typed entries copy without map nodes or per-value boxes");
        CHECK_EQ(copy.size(), source.size(), "copied all keys");
        CHECK_EQ(assigned.size(), source.size(), "assigned all keys");
        for (int i = 0; i < n; ++i) {
            CHECK_EQ(storage_cast<int>(copy.at(i)), i * 3, "copy value");
            CHECK(&storage_cast<int&>(copy.at(i)) != &storage_cast<int&>(source.at(i)), "no typed alias");
        }
    }
    FlatStorage overflow;
    for (int i = 0; i < 8; ++i) overflow.emplace(i, false);
    allocation_probe::count = 0; allocation_probe::enabled = true;
    overflow.emplace(8, true);
    allocation_probe::enabled = false;
    CHECK_EQ(allocation_probe::count, 1, "ninth entry makes one contiguous heap allocation");
    CHECK_EQ(overflow.size(), 9, "overflow is not a hard key limit");
}

void test_types_and_ownership() {
    FlatStorage source;
    source[30] = std::string(256, 'x');
    source[-1] = 37;
    source[20] = true;
    source[7] = std::pair<int, int>{4, 9};
    source[8] = std::array<int, 12>{1, 2, 3};
    source[9] = FaithTarget{1, 5};
    source[10] = StorageValue{};
    FlatStorage copy(source);
    const auto& a = storage_cast<const std::string&>(source.at(30));
    auto& b = storage_cast<std::string&>(copy.at(30));
    CHECK(a == b && a.data() != b.data(), "typed strings own independent non-SSO buffers");
    b[0] = 'y';
    CHECK_EQ(a[0], 'x', "string mutation is branch-local");
    CHECK(copy.at(-1).type() == typeid(int), "typed type_info is the original payload type");
    CHECK(copy.at(30).type() == typeid(std::string), "string type_info unchanged");
    CHECK(storage_cast<int>(&copy.at(20)) == nullptr, "type mismatch pointer cast returns null");
    bool threw = false;
    try { (void)storage_cast<int>(copy.at(20)); } catch (const std::bad_any_cast&) { threw = true; }
    CHECK(threw, "throwing cast preserves bad_any_cast semantics");
    CHECK(!copy.at(10).has_value() && copy.at(10).type() == typeid(void), "empty any representation");
    CHECK_EQ((storage_cast<std::pair<int, int>>(copy.at(7)).second), 9, "pair payload");
    CHECK_EQ((storage_cast<std::array<int, 12>>(copy.at(8))[2]), 3, "array payload");
    CHECK_EQ(storage_cast<FaithTarget>(copy.at(9)).slot, 5, "FaithTarget payload");
    for (const auto& [key, value] : copy) CHECK(!value.is_opaque(), "all seven admission alternatives typed");
    std::any old_int = 41;
    StorageValue promoted(old_int);
    CHECK(!promoted.is_opaque() && storage_cast<int>(promoted) == 41, "legacy any int canonicalizes to typed");
    StorageValue absent(std::any{});
    CHECK(!absent.has_value() && !absent.is_opaque(), "legacy empty any canonicalizes to none");
    StorageValue explicit_monostate(std::any{std::monostate{}});
    CHECK(explicit_monostate.is_opaque(), "explicit nonempty monostate was never a clone whitelist type");
    CHECK(storage_cast<std::monostate>(&explicit_monostate), "opaque still supports its real type");
}

void test_stable_opaque_slots() {
    FlatStorage values;
    values.emplace(100, TinyRuntime{});
    TinyRuntime* const address = storage_cast<TinyRuntime>(&values.at(100));
    CHECK(address && values.at(100).is_opaque(), "plugin-defined tiny runtime uses an opaque slot");
    for (int i = 0; i < 96; ++i) {
        values.emplace(i, i);
        CHECK(storage_cast<TinyRuntime>(&values.at(100)) == address, "insertion/growth never moves tiny opaque value");
    }
    for (int i = 0; i < 96; i += 2) {
        values.erase(i);
        CHECK(storage_cast<TinyRuntime>(&values.at(100)) == address, "erasing another key never moves opaque value");
    }
    FlatStorage moved(std::move(values));
    CHECK(storage_cast<TinyRuntime>(&moved.at(100)) == address, "heap-container move transfers stable slot");
    FlatStorage copy(moved);
    auto* copied = storage_cast<TinyRuntime>(&copy.at(100));
    CHECK(copied && copied != address && copied->value == address->value, "opaque copy owns a distinct any slot/value");
    copied->value = 29;
    CHECK_EQ(address->value, 17, "opaque value copy is independent");
    FlatStorage small;
    small[1] = TinyRuntime{};
    auto* small_address = storage_cast<TinyRuntime>(&small.at(1));
    FlatStorage small_move(std::move(small));
    CHECK(storage_cast<TinyRuntime>(&small_move.at(1)) == small_address, "inline-container move also transfers opaque slot");
    small_move[0] = 3;
    small_move.erase(0);
    CHECK(storage_cast<TinyRuntime>(&small_move.at(1)) == small_address, "sorted shift preserves opaque payload address");
    std::weak_ptr<int> lifetime;
    {
        auto owned = std::make_shared<int>(6);
        lifetime = owned;
        small_move[5] = owned;
    }
    CHECK(!lifetime.expired(), "opaque slot owns its payload");
    small_move.erase(1);
    CHECK(!lifetime.expired(), "erasing another opaque key preserves payload lifetime");
    small_move.erase(5);
    CHECK(lifetime.expired(), "erasing own key releases opaque ownership");

    auto win = std::make_shared<std::pair<int, int>>(2, 4);
    std::function<int()> callback = [win] { return win->second; };
    small_move[1153] = win;
    FlatStorage shared_copy(small_move);
    CHECK((storage_cast<std::shared_ptr<std::pair<int, int>>>(shared_copy.at(1153)) == win),
          "any copy preserves 1153 shared_ptr identity, not a deep pointee clone");
    *storage_cast<std::shared_ptr<std::pair<int, int>>>(shared_copy.at(1153)) = {3, 8};
    CHECK_EQ(callback(), 8, "old callback sees refreshed shared window");
    small_move[22] = std::vector<int>{1, 2, 3};
    FlatStorage vector_copy(small_move);
    auto& original_vector = storage_cast<std::vector<int>&>(small_move.at(22));
    auto& copied_vector = storage_cast<std::vector<int>&>(vector_copy.at(22));
    CHECK(original_vector == copied_vector && original_vector.data() != copied_vector.data(), "opaque any uses ordinary value copy");
}

void test_order_and_erase_model() {
    FlatStorage actual;
    std::map<int, int> model;
    unsigned state = 1;
    for (int i = 0; i < 600; ++i) {
        state = state * 1664525u + 1013904223u;
        const int key = static_cast<int>(state % 33) - 16;
        if (i % 3) { actual.insert_or_assign(key, i); model.insert_or_assign(key, i); }
        else CHECK_EQ(actual.erase(key), model.erase(key), "erase count agrees with map");
        CHECK_EQ(actual.size(), model.size(), "size agrees with map");
        auto a = actual.begin();
        for (const auto& [expected_key, expected_value] : model) {
            CHECK(a != actual.end() && a->first == expected_key, "iteration stays in key order");
            CHECK_EQ(storage_cast<int>(a->second), expected_value, "map model payload");
            ++a;
        }
        CHECK(a == actual.end(), "iteration has no extra entries");
    }
    actual.clear();
    CHECK(actual.empty(), "clear after overflow");
    actual = {{3, 9}, {1, 7}, {2, 8}};
    const auto next = actual.erase(actual.find(2));
    CHECK(next != actual.end() && next->first == 3, "erase(iterator) returns next ordered entry");
    CHECK_EQ(actual.count(2), 0, "middle key removed");
    actual = actual;
    CHECK_EQ(actual.size(), 2, "self copy assignment");
    auto* self = &actual;
    actual = std::move(*self);
    CHECK_EQ(actual.size(), 2, "self move assignment");
}

void test_copy_exception_cleanup() {
    CHECK_EQ(ThrowingRuntime::live, 0, "no preexisting opaque lifetimes");
    {
        FlatStorage source;
        for (int i = 0; i < 12; ++i) source[i] = i;
        source[20] = ThrowingRuntime{};
        const int before = ThrowingRuntime::live;
        ThrowingRuntime::throw_copy = true;
        bool threw = false;
        try { FlatStorage failed(source); } catch (int code) { threw = code == 73; }
        ThrowingRuntime::throw_copy = false;
        CHECK(threw, "opaque copy exception propagates");
        CHECK_EQ(ThrowingRuntime::live, before, "failed copy destroys only constructed entries");
        CHECK_EQ(source.size(), 13, "failed copy leaves source intact");
    }
    CHECK_EQ(ThrowingRuntime::live, 0, "opaque slot destruction balances lifetime");
}
} // namespace

int main() {
    test_typed_copy_allocations();
    test_types_and_ownership();
    test_stable_opaque_slots();
    test_order_and_erase_model();
    test_copy_exception_cleanup();
}
