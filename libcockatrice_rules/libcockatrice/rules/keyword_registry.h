// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_REGISTRY_H
#define COCKATRICE_RULES_KEYWORD_REGISTRY_H

#include "keyword_automation.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

struct CardScript;
struct KeywordLine;

/// Writes the abilities, triggers and `__kw_` SVars a keyword stands for. @p text is the whole card script.
using KeywordExpander = void (*)(CardScript &script, const QString &text);
/// Claims a `K:` line (returns true) and records whether it can be read.
using KeywordDiagnoser = bool (*)(KeywordLine &line);

/// One step of CardScript::parse. The list order is the order abilities and triggers are appended in.
struct KeywordPass
{
    const char *name;
    QStringList families; ///< Empty for a step that no `K:` family owns (a printed sentence or an SVar shape).
    KeywordExpander expand;
};

/// One arm of the keyword diagnosis. The list order decides which check claims a line.
struct KeywordCheck
{
    const char *name;
    QStringList families; ///< Empty when the check claims a line by its shape.
    KeywordDiagnoser diagnose;
};

/// Everything known about one keyword family.
struct KeywordEntry
{
    KeywordAutomation automation; ///< Family, player-facing status and hint.
    bool listed = true;           ///< False when the status table has no row: only the family is meaningful.
    QList<KeywordExpander> expanders;
    QList<KeywordDiagnoser> diagnosers;
};

/// The one owner of the keyword families: their expansion, diagnosis and player-facing status.
class KeywordRegistry
{
public:
    static const KeywordRegistry &instance();

    [[nodiscard]] const KeywordEntry *find(const QString &family) const;
    [[nodiscard]] const QList<KeywordEntry> &entries() const
    {
        return entryList;
    }
    [[nodiscard]] const QList<KeywordPass> &passes() const
    {
        return passList;
    }
    [[nodiscard]] const QList<KeywordCheck> &checks() const
    {
        return checkList;
    }

private:
    KeywordRegistry();

    QList<KeywordEntry> entryList;
    QHash<QString, qsizetype> byFamily;
    QList<KeywordPass> passList;
    QList<KeywordCheck> checkList;
};

namespace detail
{
QList<KeywordPass> keywordPasses();  ///< card_script.cpp, beside the expanders.
QList<KeywordCheck> keywordChecks(); ///< script_support.cpp, beside the checks.
} // namespace detail

} // namespace rules

#endif // COCKATRICE_RULES_KEYWORD_REGISTRY_H
