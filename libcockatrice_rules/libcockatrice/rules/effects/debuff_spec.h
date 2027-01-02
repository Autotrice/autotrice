// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DEBUFF_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DEBUFF_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Debuff` / `AB$ Debuff` / `SP$ Debuff` link, shared by checkDebuff() and
/// debuff_handler.cpp.
struct DebuffSpec
{
    static constexpr const char *kAllSuffixPrefix = "AllSuffixKeywords:";

    bool hasValidTgts = false;
    TargetSpec validTgts;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    bool hasAllSuffixKeywords = false;
    QStringList keywords;
    bool hasAnySuffixKeyword = false;

    QString duration;
    bool untilYourNextTurn = false;
    bool permanent = false;
    bool validDuration = true;

    static DebuffSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const DebuffSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DEBUFF_SPEC_H
