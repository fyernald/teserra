// Replaces the global allocation functions in every test executable, counting allocations per thread for
// <teserra/test/allocation_counter.hpp>. The nothrow forms are replaced too: the standard library's call the
// throwing forms, but AddressSanitizer brings its own, whose memory would then reach the free() below.

#include <teserra/test/allocation_counter.hpp>

#include <cstddef>
#include <cstdlib>
#include <new>

namespace {

thread_local teserra::u64 threadAllocations = 0;

void* tryAllocate(std::size_t size) noexcept {
    ++threadAllocations;
    return std::malloc(size == 0 ? 1 : size); // operator new(0) returns a unique pointer
}

void* tryAllocateAligned(std::size_t size, std::align_val_t alignment) noexcept {
    ++threadAllocations;
    const auto bytes = static_cast<std::size_t>(alignment);
#if defined(_MSC_VER)
    return _aligned_malloc(size == 0 ? 1 : size, bytes);
#else
    // aligned_alloc requires a size that is a multiple of the alignment.
    return std::aligned_alloc(bytes, size == 0 ? bytes : (size + bytes - 1) / bytes * bytes);
#endif
}

void* allocate(std::size_t size) {
    void* memory = tryAllocate(size);
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void* allocateAligned(std::size_t size, std::align_val_t alignment) {
    void* memory = tryAllocateAligned(size, alignment);
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void freeAligned(void* memory) noexcept {
#if defined(_MSC_VER)
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}

} // namespace

namespace teserra::test {

u64 threadAllocationCount() noexcept {
    return threadAllocations;
}

} // namespace teserra::test

void* operator new(std::size_t size) {
    return allocate(size);
}

void* operator new[](std::size_t size) {
    return allocate(size);
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    return allocateAligned(size, alignment);
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
    return allocateAligned(size, alignment);
}

void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    return tryAllocate(size);
}

void* operator new[](std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    return tryAllocate(size);
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t& /*tag*/) noexcept {
    return tryAllocateAligned(size, alignment);
}

void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t& /*tag*/) noexcept {
    return tryAllocateAligned(size, alignment);
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete[](void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t /*size*/) noexcept {
    std::free(memory);
}

void operator delete[](void* memory, std::size_t /*size*/) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::align_val_t /*alignment*/) noexcept {
    freeAligned(memory);
}

void operator delete[](void* memory, std::align_val_t /*alignment*/) noexcept {
    freeAligned(memory);
}

void operator delete(void* memory, std::size_t /*size*/, std::align_val_t /*alignment*/) noexcept {
    freeAligned(memory);
}

void operator delete[](void* memory, std::size_t /*size*/, std::align_val_t /*alignment*/) noexcept {
    freeAligned(memory);
}

void operator delete(void* memory, const std::nothrow_t& /*tag*/) noexcept {
    std::free(memory);
}

void operator delete[](void* memory, const std::nothrow_t& /*tag*/) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::align_val_t /*alignment*/, const std::nothrow_t& /*tag*/) noexcept {
    freeAligned(memory);
}

void operator delete[](void* memory, std::align_val_t /*alignment*/, const std::nothrow_t& /*tag*/) noexcept {
    freeAligned(memory);
}
