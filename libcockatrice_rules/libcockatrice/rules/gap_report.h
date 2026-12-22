// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_GAP_REPORT_H
#define COCKATRICE_RULES_GAP_REPORT_H

#include <QString>

namespace rules
{

/**
 * GAP-LOG: lets rules code that has no game in reach (a selector that answers Unknown, an expression it cannot
 * read) say "automation could not decide this". The server installs a handler for the duration of one command
 * (serverrules::GapScope); with no handler installed reportGap does nothing, so tests and tools are unaffected.
 * The handler is thread-local: commands run one at a time per game thread.
 */
using GapHandler = void (*)(void *context, const QString &code, const QString &detail);

/// Reports a gap to the handler of the current thread, if any. @p code is a reason code (`valid:unknown`,
/// `expr:Draw.NumCards`); @p detail is the script text involved (never a player name).
void reportGap(const QString &code, const QString &detail);

/// Installs a handler for this scope and restores the previous one on exit.
class GapHandlerScope
{
public:
    GapHandlerScope(GapHandler handler, void *context);
    ~GapHandlerScope();
    GapHandlerScope(const GapHandlerScope &) = delete;
    GapHandlerScope &operator=(const GapHandlerScope &) = delete;

private:
    GapHandler previousHandler;
    void *previousContext;
};

} // namespace rules

#endif
