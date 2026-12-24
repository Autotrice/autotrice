// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SAGA_SPEC_H
#define COCKATRICE_RULES_SAGA_SPEC_H

#include "card_script.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * A Saga face's `K:Chapter:N:SVar1,SVar2,...` keyword (one SVar per chapter, in chapter order) and its
 * `K:Read ahead` keyword. Parser only: every Saga stays manual (the coverage report keeps `keyword:Chapter`).
 *
 * A face with no Chapter keyword is not present. A malformed keyword, a chapter count that does not match the
 * SVar list, a chapter SVar the face does not define, or more than one Chapter keyword is present but
 * unsupported, with the reasons listed.
 */
struct SagaSpec
{
    bool present = false;
    int chapterCount = 0;
    /// The SVar name each chapter runs; index 0 is chapter I.
    QStringList chapterSVars;
    bool readAhead = false;
    /// Why the spec can't be used (`keyword:Chapter.count`, `keyword:Chapter.svars`, `keyword:Chapter.svar-missing`,
    /// `keyword:Chapter.duplicate`).
    QStringList unsupported;

    [[nodiscard]] bool isSupported() const
    {
        return present && unsupported.isEmpty() && chapterCount > 0 && chapterSVars.size() == chapterCount;
    }

    /// Parses the face's `K:` lines; SVars are checked against the face's own. @p grantedKeywords are keywords the
    /// permanent has from statics (`AddKeyword$ Read ahead`); only Read ahead is read from them.
    static SagaSpec parse(const CardFace &face, const QStringList &grantedKeywords = {});
};

} // namespace rules

#endif
