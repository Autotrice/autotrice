/** @file sanitizer.h
 *  @brief Tells a test whether its build's timings and heap sizes mean anything.
 *  @ingroup Tests
 */

#ifndef COCKATRICE_TESTS_SANITIZER_H
#define COCKATRICE_TESTS_SANITIZER_H

// GCC defines the macro; Clang only answers __has_feature.
#if defined(__SANITIZE_ADDRESS__)
#define COCKATRICE_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define COCKATRICE_ADDRESS_SANITIZER 1
#endif
#endif

/// False under AddressSanitizer, which runs several times slower and replaces the allocator. Put only the checks of
/// a time or a size behind it, so that the rest of the test still runs there and its memory accesses are checked.
#ifdef COCKATRICE_ADDRESS_SANITIZER
inline constexpr bool kTimeAndSizeHold = false;
#else
inline constexpr bool kTimeAndSizeHold = true;
#endif

#endif
