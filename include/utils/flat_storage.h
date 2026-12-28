#ifndef SBS_FLAT_STORAGE_H
#define SBS_FLAT_STORAGE_H

// ABI v16 effect storage. Keys are kept in std::map order, using a linear scan.
// Reference contracts (independent of std::any's implementation/SBO threshold):
//   * opaque payloads live in an individually allocated std::any slot. Insertion,
//     growth, and erasing OTHER keys never move that slot or its contained value.
//     Erasing its own key invalidates it; replacing its value follows any's rules.
//   * typed values live in the contiguous entries. Their references/iterators are
//     transient: do not retain them across a potentially structural container write.
// Copying an opaque slot copies its any, NOT its address: value payloads are copied,
// while a stored shared_ptr retains exactly the ordinary any-copy shared identity.
// Empty/int/bool/string/pair/array/FaithTarget are canonical typed alternatives;
// strings own their bytes. Opaque values remain legal at runtime but not at clone
// admission. No plugin-defined runtime type is enumerated here.

#include <abnormal-system/abnormal-types.h>
#include <any>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <variant>

namespace storage_detail {
struct OpaqueSlot {
    std::unique_ptr<std::any> value;
    template<class T> explicit OpaqueSlot(T&& v)
        : value(std::make_unique<std::any>(std::forward<T>(v))) {}
    OpaqueSlot(const OpaqueSlot& other)
        : value(other.value ? std::make_unique<std::any>(*other.value) : nullptr) {}
    OpaqueSlot(OpaqueSlot&&) noexcept = default;
    OpaqueSlot& operator=(const OpaqueSlot& other) {
        if (this != &other) {
            if (value && other.value) *value = *other.value;
            else value = other.value ? std::make_unique<std::any>(*other.value) : nullptr;
        }
        return *this;
    }
    OpaqueSlot& operator=(OpaqueSlot&& other) noexcept {
        if (this != &other) {
            if (value && other.value) {
                *value = std::move(*other.value);
                other.value.reset();
            } else value = std::move(other.value);
        }
        return *this;
    }
};

template<class T> inline constexpr bool typed =
    std::is_same_v<T, int> || std::is_same_v<T, bool> ||
    std::is_same_v<T, std::string> || std::is_same_v<T, std::pair<int, int>> ||
    std::is_same_v<T, std::array<int, 12>> || std::is_same_v<T, FaithTarget>;
} // namespace storage_detail

class StorageValue {
public:
    using Payload = std::variant<std::monostate, int, bool, std::string,
                                 std::pair<int, int>, std::array<int, 12>, FaithTarget,
                                 storage_detail::OpaqueSlot>;
    StorageValue() noexcept = default;
    StorageValue(const StorageValue&) = default;
    StorageValue(StorageValue&&) noexcept = default;
    StorageValue& operator=(const StorageValue&) = default;
    StorageValue& operator=(StorageValue&&) noexcept = default;

    StorageValue(const std::any& value) { assign_any(value); }
    StorageValue(std::any&& value) { assign_any(std::move(value)); }
    template<class T, class D = std::decay_t<T>,
             std::enable_if_t<!std::is_same_v<D, StorageValue> &&
                              !std::is_same_v<D, std::any>, int> = 0>
    StorageValue(T&& value) {
        if constexpr (storage_detail::typed<D>) payload_.template emplace<D>(std::forward<T>(value));
        else payload_.template emplace<storage_detail::OpaqueSlot>(std::forward<T>(value));
    }
    template<class T> StorageValue& operator=(T&& value) {
        StorageValue prepared(std::forward<T>(value));
        *this = std::move(prepared);
        return *this;
    }
    bool has_value() const noexcept {
        if (payload_.index() == 0) return false;
        if (const auto* slot = std::get_if<storage_detail::OpaqueSlot>(&payload_))
            return slot->value && slot->value->has_value();
        return true;
    }
    bool is_opaque() const noexcept {
        return std::holds_alternative<storage_detail::OpaqueSlot>(payload_) && has_value();
    }
    const std::type_info& type() const noexcept {
        return std::visit([](const auto& value) -> const std::type_info& {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::monostate>) return typeid(void);
            else if constexpr (std::is_same_v<T, storage_detail::OpaqueSlot>)
                return value.value ? value.value->type() : typeid(void);
            else return typeid(T);
        }, payload_);
    }
    void reset() noexcept { payload_.template emplace<std::monostate>(); }
    void swap(StorageValue& other) noexcept { payload_.swap(other.payload_); }

    template<class T> T* get_if() noexcept {
        using U = std::remove_cv_t<T>;
        if constexpr (storage_detail::typed<U>) return std::get_if<U>(&payload_);
        else {
            auto* slot = std::get_if<storage_detail::OpaqueSlot>(&payload_);
            return slot && slot->value ? std::any_cast<T>(slot->value.get()) : nullptr;
        }
    }
    template<class T> const T* get_if() const noexcept {
        using U = std::remove_cv_t<T>;
        if constexpr (storage_detail::typed<U>) return std::get_if<U>(&payload_);
        else {
            const auto* slot = std::get_if<storage_detail::OpaqueSlot>(&payload_);
            return slot && slot->value ? std::any_cast<T>(static_cast<const std::any*>(slot->value.get())) : nullptr;
        }
    }
    template<class T, class... Args> T& emplace(Args&&... args) {
        StorageValue prepared(T(std::forward<Args>(args)...));
        *this = std::move(prepared);
        return *get_if<T>();
    }
private:
    template<class Any> void assign_any(Any&& value) {
        if (!value.has_value()) return;
        const auto& t = value.type();
#define SBS_STORAGE_PROMOTE(T) \
        if (t == typeid(T)) { payload_.template emplace<T>(std::any_cast<T>(std::forward<Any>(value))); return; }
        SBS_STORAGE_PROMOTE(int)
        SBS_STORAGE_PROMOTE(bool)
        SBS_STORAGE_PROMOTE(std::string)
        using Pair = std::pair<int, int>;
        using Array = std::array<int, 12>;
        SBS_STORAGE_PROMOTE(Pair)
        SBS_STORAGE_PROMOTE(Array)
        SBS_STORAGE_PROMOTE(FaithTarget)
#undef SBS_STORAGE_PROMOTE
        payload_.template emplace<storage_detail::OpaqueSlot>(std::forward<Any>(value));
    }
    Payload payload_;
};

// Deliberately outside namespace std: no non-standard overloads of std::any_cast.
// The overloads for actual std::any keep non-storage callers mechanically compatible.
template<class T> T* storage_cast(StorageValue* value) noexcept {
    return value ? value->template get_if<T>() : nullptr;
}
template<class T> const T* storage_cast(const StorageValue* value) noexcept {
    return value ? value->template get_if<T>() : nullptr;
}
template<class T> T storage_cast(StorageValue& value) {
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    auto* p = storage_cast<U>(&value);
    if (!p) throw std::bad_any_cast();
    return static_cast<T>(*p);
}
template<class T> T storage_cast(const StorageValue& value) {
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    const auto* p = storage_cast<U>(&value);
    if (!p) throw std::bad_any_cast();
    return static_cast<T>(*p);
}
template<class T> T storage_cast(StorageValue&& value) {
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    auto* p = storage_cast<U>(&value);
    if (!p) throw std::bad_any_cast();
    return static_cast<T>(std::move(*p));
}
template<class T> T* storage_cast(std::any* value) noexcept { return std::any_cast<T>(value); }
template<class T> const T* storage_cast(const std::any* value) noexcept { return std::any_cast<T>(value); }
template<class T> T storage_cast(std::any& value) { return std::any_cast<T>(value); }
template<class T> T storage_cast(const std::any& value) { return std::any_cast<T>(value); }
template<class T> T storage_cast(std::any&& value) { return std::any_cast<T>(std::move(value)); }

template<std::size_t InlineCapacity> class InlineOrderedStorage {
public:
    using key_type = int;
    using mapped_type = StorageValue;
    using value_type = std::pair<const int, StorageValue>;
    using size_type = std::size_t;
    using iterator = value_type*;
    using const_iterator = const value_type*;
    static_assert(InlineCapacity > 0);
    static_assert(std::is_nothrow_move_constructible_v<value_type>);
    static constexpr size_type inline_capacity = InlineCapacity;

    InlineOrderedStorage() noexcept : data_(inline_data()) {}
    InlineOrderedStorage(std::initializer_list<value_type> values) : InlineOrderedStorage() {
        // The delegated constructor has completed: this destructor handles failure.
        for (const auto& v : values) emplace(v.first, v.second);
    }
    InlineOrderedStorage(const InlineOrderedStorage& other) : InlineOrderedStorage() {
        // One ordered pass. POD values are copied inline without any boxing or
        // per-entry allocation; strings copy their owned bytes; opaque slots deep-copy.
        // Do not memcpy non-trivially-copyable variants containing strings/owners.
        reserve(other.size_);
        for (; size_ < other.size_; ++size_) std::construct_at(data_ + size_, other.data_[size_]);
    }
    InlineOrderedStorage(InlineOrderedStorage&& other) noexcept : InlineOrderedStorage() { take(other); }
    InlineOrderedStorage& operator=(const InlineOrderedStorage& other) {
        if (this != &other) { InlineOrderedStorage copy(other); *this = std::move(copy); }
        return *this;
    }
    InlineOrderedStorage& operator=(InlineOrderedStorage&& other) noexcept {
        if (this != &other) {
            clear(); release_heap(); data_ = inline_data(); capacity_ = InlineCapacity;
            take(other);
        }
        return *this;
    }
    InlineOrderedStorage& operator=(std::initializer_list<value_type> values) {
        InlineOrderedStorage copy(values); *this = std::move(copy); return *this;
    }
    ~InlineOrderedStorage() { clear(); release_heap(); }

    iterator begin() noexcept { return data_; }
    const_iterator begin() const noexcept { return data_; }
    const_iterator cbegin() const noexcept { return data_; }
    iterator end() noexcept { return data_ + size_; }
    const_iterator end() const noexcept { return data_ + size_; }
    const_iterator cend() const noexcept { return data_ + size_; }
    bool empty() const noexcept { return size_ == 0; }
    size_type size() const noexcept { return size_; }
    iterator find(int key) noexcept {
        const auto i = lower_index(key); return i < size_ && data_[i].first == key ? data_ + i : end();
    }
    const_iterator find(int key) const noexcept {
        const auto i = lower_index(key); return i < size_ && data_[i].first == key ? data_ + i : end();
    }
    size_type count(int key) const noexcept { return find(key) == end() ? 0 : 1; }
    bool contains(int key) const noexcept { return find(key) != end(); }
    mapped_type& operator[](int key) { return try_emplace(key).first->second; }
    mapped_type& at(int key) {
        const auto it = find(key); if (it == end()) throw std::out_of_range("FlatStorage::at");
        return it->second;
    }
    const mapped_type& at(int key) const {
        const auto it = find(key); if (it == end()) throw std::out_of_range("FlatStorage::at");
        return it->second;
    }
    template<class... Args> std::pair<iterator, bool> try_emplace(int key, Args&&... args) {
        const auto i = lower_index(key);
        if (i < size_ && data_[i].first == key) return {data_ + i, false};
        mapped_type prepared(std::forward<Args>(args)...); // before any relocation (argument may alias a value)
        reserve(size_ + 1);
        for (size_type j = size_; j > i; --j) {
            std::construct_at(data_ + j, std::move(data_[j - 1]));
            std::destroy_at(data_ + j - 1);
        }
        std::construct_at(data_ + i, key, std::move(prepared));
        ++size_;
        return {data_ + i, true};
    }
    template<class... Args> std::pair<iterator, bool> emplace(int key, Args&&... args) {
        return try_emplace(key, std::forward<Args>(args)...);
    }
    template<class T> std::pair<iterator, bool> insert_or_assign(int key, T&& value) {
        const auto it = find(key);
        if (it == end()) return try_emplace(key, std::forward<T>(value));
        it->second = std::forward<T>(value); return {it, false};
    }
    std::pair<iterator, bool> insert(const value_type& value) { return emplace(value.first, value.second); }
    std::pair<iterator, bool> insert(value_type&& value) { return emplace(value.first, std::move(value.second)); }
    template<class Pair> std::pair<iterator, bool> insert(Pair&& value) {
        return emplace(value.first, std::forward<Pair>(value).second);
    }
    void insert(std::initializer_list<value_type> values) { for (const auto& v : values) insert(v); }
    iterator erase(const_iterator position) noexcept {
        const size_type i = static_cast<size_type>(position - data_);
        if (i >= size_) return end();
        return erase(data_ + i, data_ + i + 1);
    }
    iterator erase(const_iterator first, const_iterator last) noexcept {
        const size_type i = static_cast<size_type>(first - data_);
        const size_type n = static_cast<size_type>(last - first);
        if (!n) return data_ + i;
        for (size_type j = i; j + n < size_; ++j) {
            std::destroy_at(data_ + j);
            std::construct_at(data_ + j, std::move(data_[j + n]));
        }
        for (size_type j = size_ - n; j < size_; ++j) std::destroy_at(data_ + j);
        size_ -= n;
        return data_ + i;
    }
    size_type erase(int key) noexcept {
        const auto it = find(key); if (it == end()) return 0;
        erase(it); return 1;
    }
    void clear() noexcept {
        for (size_type i = 0; i < size_; ++i) std::destroy_at(data_ + i);
        size_ = 0;
    }
    void swap(InlineOrderedStorage& other) noexcept {
        if (this == &other) return;
        InlineOrderedStorage temporary(std::move(other)); other = std::move(*this); *this = std::move(temporary);
    }
    // Overflow grows geometrically on the heap; erase/clear retain capacity.
    // There is no hard key limit, hashing, or switch to a differently ordered map.
    void reserve(size_type wanted) {
        if (wanted <= capacity_) return;
        const size_type maximum = std::numeric_limits<size_type>::max() / sizeof(value_type);
        if (wanted > maximum) throw std::length_error("FlatStorage capacity overflow");
        size_type next = capacity_;
        while (next < wanted) next = next > maximum / 2 ? wanted : next * 2;
        value_type* fresh = std::allocator<value_type>{}.allocate(next);
        for (size_type i = 0; i < size_; ++i) std::construct_at(fresh + i, std::move(data_[i]));
        for (size_type i = 0; i < size_; ++i) std::destroy_at(data_ + i);
        release_heap(); data_ = fresh; capacity_ = next;
    }
private:
    value_type* inline_data() noexcept { return reinterpret_cast<value_type*>(inline_bytes_); }
    bool is_inline() const noexcept { return data_ == reinterpret_cast<const value_type*>(inline_bytes_); }
    size_type lower_index(int key) const noexcept {
        size_type i = 0; while (i < size_ && data_[i].first < key) ++i; return i;
    }
    void release_heap() noexcept {
        if (!is_inline()) std::allocator<value_type>{}.deallocate(data_, capacity_);
    }
    void take(InlineOrderedStorage& other) noexcept {
        if (!other.is_inline()) {
            data_ = other.data_; size_ = other.size_; capacity_ = other.capacity_;
            other.data_ = other.inline_data(); other.size_ = 0; other.capacity_ = InlineCapacity;
        } else {
            for (; size_ < other.size_; ++size_) std::construct_at(data_ + size_, std::move(other.data_[size_]));
            other.clear();
        }
    }
    alignas(value_type) std::byte inline_bytes_[InlineCapacity * sizeof(value_type)];
    value_type* data_;
    size_type size_ = 0;
    size_type capacity_ = InlineCapacity;
};

using FlatStorage = InlineOrderedStorage<8>;

#endif // SBS_FLAT_STORAGE_H
