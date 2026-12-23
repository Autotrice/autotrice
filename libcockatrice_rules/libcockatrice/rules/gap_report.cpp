// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "gap_report.h"

namespace rules
{

namespace
{
thread_local GapHandler currentHandler = nullptr;
thread_local void *currentContext = nullptr;
} // namespace

void reportGap(const QString &code, const QString &detail)
{
    if (currentHandler) {
        currentHandler(currentContext, code, detail);
    }
}

GapHandlerScope::GapHandlerScope(GapHandler handler, void *context)
    : previousHandler(currentHandler), previousContext(currentContext)
{
    currentHandler = handler;
    currentContext = context;
}

GapHandlerScope::~GapHandlerScope()
{
    currentHandler = previousHandler;
    currentContext = previousContext;
}

} // namespace rules
