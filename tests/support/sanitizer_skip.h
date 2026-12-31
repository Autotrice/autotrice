/** @file sanitizer_skip.h
 *  @brief Skips a test that measures time or memory when it is built with AddressSanitizer.
 *  @ingroup Tests
 */

#ifndef COCKATRICE_TESTS_SANITIZER_SKIP_H
#define COCKATRICE_TESTS_SANITIZER_SKIP_H

#include <gtest/gtest.h>

// GCC defines the macro; Clang only answers __has_feature.
#if defined(__SANITIZE_ADDRESS__)
#define COCKATRICE_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define COCKATRICE_ADDRESS_SANITIZER 1
#endif
#endif

/// Put at the top of a test whose limits or measurements AddressSanitizer makes meaningless. Such a build runs
/// several times slower and replaces the allocator. Does nothing in every other build.
#ifdef COCKATRICE_ADDRESS_SANITIZER
#define SKIP_UNDER_ADDRESS_SANITIZER(why) GTEST_SKIP() << "Skipped under AddressSanitizer: " << (why)
#else
#define SKIP_UNDER_ADDRESS_SANITIZER(why) static_cast<void>(0)
#endif

#endif
