// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SCOPED_VALUE_H
#define COCKATRICE_RULES_SCOPED_VALUE_H

#include <utility>

namespace rules
{

/// Sets @p target to a value for the life of the guard and puts the old value back when it goes out of scope, on
/// every path out (an early return, an exception). For the `thread_local` recursion flags and depth counters of the
/// support checks: a flag left set would change every later answer on that thread.
template <typename T> class ScopedValue
{
public:
    ScopedValue(T &target, T value) : target(target), saved(std::move(target))
    {
        this->target = std::move(value);
    }
    ~ScopedValue()
    {
        target = std::move(saved);
    }
    ScopedValue(const ScopedValue &) = delete;
    ScopedValue &operator=(const ScopedValue &) = delete;

private:
    T &target;
    T saved;
};

/// Adds one to @p counter for the life of the guard and takes it off again on every path out.
template <typename T> class ScopedIncrement
{
public:
    explicit ScopedIncrement(T &counter) : counter(counter)
    {
        ++this->counter;
    }
    ~ScopedIncrement()
    {
        --counter;
    }
    ScopedIncrement(const ScopedIncrement &) = delete;
    ScopedIncrement &operator=(const ScopedIncrement &) = delete;

private:
    T &counter;
};

} // namespace rules

#endif
