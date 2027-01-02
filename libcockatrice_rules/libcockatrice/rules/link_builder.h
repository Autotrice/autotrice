// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LINK_BUILDER_H
#define COCKATRICE_RULES_LINK_BUILDER_H

#include "card_script.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

namespace detail
{
/// Runs ScriptAbility::parse's post-parse normalization (aliases, implicit Self/NumCards, Forecast timing).
/// Defined in card_script.cpp alongside those helpers.
void normalizeScriptAbility(ScriptAbility &ability);
} // namespace detail

/// Typed continuation and stand-in ability structs built directly as ScriptAbility values (#4656).
/// None of these format or re-parse script text.

struct NothingLink
{
    std::optional<QString> validTgts;
    std::optional<QString> subAbility;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct CleanupLink
{
    bool clearRemembered = false;
    bool emptyRemembered = false;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct TargetOnlyLink
{
    std::optional<QString> validTgts;
    std::optional<QString> targetMin;
    std::optional<QString> targetMax;
    std::optional<QString> tgtPrompt;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct TokenLink
{
    QString tokenScript;
    int tokenAmount = 1;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct TapLink
{
    QString defined;
    QString cardChoices;
    bool anyNumber = false;
    std::optional<int> choiceAmount;
    bool choiceExactly = false;
    QString choicePrompt;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct CharmMemoryLink
{
    QString ability;
    QString restriction;
    QStringList modes;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct ConniveStageLink
{
    QString stage;
    int controllerId = 0;
    int subjectId = 0;
    int num = 0;
    std::optional<int> left;
    QList<int> rest;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct ChosenModeRecordLink
{
    QString mode;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct StoreSVarLink
{
    QString svar;
    QString type;
    QString expression;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct ChangeZoneLink
{
    QString defined;
    QString origin;
    QString destination;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct BranchProbeLink
{
    QString branchConditionSVar;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct UnlessCostProbeLink
{
    QString unlessCost;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct SetStateLink
{
    QString mode;
    QString defined;
    bool optional = false;
    QString validNewFace;
    std::optional<int> turnUpStage;
    std::optional<int> turnUpCtrl;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct AnimateLink
{
    QString defined;
    QString types;
    QString duration;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct PutCounterLink
{
    QString defined;
    QString counterType;
    int counterNum = 1;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct VoteDoneLink
{
    std::optional<QStringList> voteReveal;
    std::optional<QStringList> voteResults;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct RepeatEachLink
{
    QString repeatPlayers;
    QString repeatSubAbility;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct AttachLink
{
    QString validTgts;
    std::optional<QString> tgtZone;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct CounterLink
{
    QString validTgts;
    QString targetType;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct VentureLink
{
    bool undercity = false;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct TakeInitiativeLink
{
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct BecomeMonarchLink
{
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct DrawLink
{
    QString defined;
    int numCards = 1;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct DestroyLink
{
    QString validTgts;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct BookkeepingLink
{
    QStringList clearNotedCardsFor;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct ManaAbilityLink
{
    QString cost;
    QString produced;
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct CyclingAbilityLink
{
    [[nodiscard]] ScriptAbility toAbility() const;
};

struct UnearthAbilityLink
{
    [[nodiscard]] ScriptAbility toAbility() const;
};

/// Minimal structured compatibility builder (no script text concatenation or re-parsing).
/// Kept for callers not yet migrated to the typed structs above. Parameters keep insertion order.
class LinkBuilder
{
public:
    LinkBuilder(const QString &kind, const QString &api);
    static LinkBuilder db(const QString &api)
    {
        return {QStringLiteral("DB"), api};
    }

    LinkBuilder &param(const QString &key, const QString &value);
    LinkBuilder &param(const QString &key, int value)
    {
        return param(key, QString::number(value));
    }
    /// `SubAbility$`: the SVar of the link that follows this one.
    LinkBuilder &sub(const QString &name);

    /// The link with ScriptAbility::parse's normalization (aliases, implicit Self and Forecast timing) applied.
    [[nodiscard]] ScriptAbility build() const;

private:
    QString kind;
    QString api;
    QList<QPair<QString, QString>> params;
};

} // namespace rules

#endif // COCKATRICE_RULES_LINK_BUILDER_H
