// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "link_builder.h"

namespace rules
{

namespace
{

const QString kDb = QStringLiteral("DB");
const QString kSp = QStringLiteral("SP");
const QString kAb = QStringLiteral("AB");
const QString kTrue = QStringLiteral("True");

bool isValidKind(const QString &kind)
{
    static const QStringList kinds = {QStringLiteral("SP"), QStringLiteral("AB"), QStringLiteral("DB"),
                                      QStringLiteral("Mode"), QStringLiteral("Event")};
    return kinds.contains(kind);
}

ScriptAbility finish(QString kind, QString api, QList<QPair<QString, QString>> params)
{
    ScriptAbility result;
    const QString trimmedKind = kind.trimmed();
    if (!isValidKind(trimmedKind)) {
        return {};
    }
    result.kind = trimmedKind;
    result.api = api.trimmed();
    result.params.reserve(params.size());
    for (auto &[key, value] : params) {
        result.params.append({key.trimmed(), value.trimmed()});
    }
    detail::normalizeScriptAbility(result);
    return result;
}

void appendIfSet(QList<QPair<QString, QString>> &params, const QString &key, const std::optional<QString> &value)
{
    if (value.has_value()) {
        params.append({key, *value});
    }
}

void appendIfSet(QList<QPair<QString, QString>> &params, const QString &key, const std::optional<int> &value)
{
    if (value.has_value()) {
        params.append({key, QString::number(*value)});
    }
}

void appendIfNonEmpty(QList<QPair<QString, QString>> &params, const QString &key, const QString &value)
{
    if (!value.isEmpty()) {
        params.append({key, value});
    }
}

void appendIfTrue(QList<QPair<QString, QString>> &params, const QString &key, bool value)
{
    if (value) {
        params.append({key, kTrue});
    }
}

} // namespace

ScriptAbility NothingLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfSet(params, QStringLiteral("ValidTgts"), validTgts);
    appendIfSet(params, QStringLiteral("SubAbility"), subAbility);
    return finish(kDb, QStringLiteral("Nothing"), std::move(params));
}

ScriptAbility CleanupLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfTrue(params, QStringLiteral("ClearRemembered"), clearRemembered);
    appendIfTrue(params, QStringLiteral("EmptyRemembered"), emptyRemembered);
    return finish(kDb, QStringLiteral("Cleanup"), std::move(params));
}

ScriptAbility TargetOnlyLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfSet(params, QStringLiteral("ValidTgts"), validTgts);
    appendIfSet(params, QStringLiteral("TargetMin"), targetMin);
    appendIfSet(params, QStringLiteral("TargetMax"), targetMax);
    appendIfSet(params, QStringLiteral("TgtPrompt"), tgtPrompt);
    return finish(kDb, QStringLiteral("TargetOnly"), std::move(params));
}

ScriptAbility TokenLink::toAbility() const
{
    return finish(
        kDb, QStringLiteral("Token"),
        {{QStringLiteral("TokenScript"), tokenScript}, {QStringLiteral("TokenAmount"), QString::number(tokenAmount)}});
}

ScriptAbility TapLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfNonEmpty(params, QStringLiteral("Defined"), defined);
    appendIfNonEmpty(params, QStringLiteral("CardChoices"), cardChoices);
    appendIfTrue(params, QStringLiteral("AnyNumber"), anyNumber);
    appendIfSet(params, QStringLiteral("ChoiceAmount"), choiceAmount);
    appendIfTrue(params, QStringLiteral("ChoiceExactly"), choiceExactly);
    appendIfNonEmpty(params, QStringLiteral("ChoicePrompt"), choicePrompt);
    return finish(kDb, QStringLiteral("Tap"), std::move(params));
}

ScriptAbility CharmMemoryLink::toAbility() const
{
    return finish(kDb, QStringLiteral("CharmMemory"),
                  {{QStringLiteral("Ability"), ability},
                   {QStringLiteral("Restriction"), restriction},
                   {QStringLiteral("Modes"), modes.join(QLatin1Char(','))}});
}

ScriptAbility ConniveStageLink::toAbility() const
{
    QList<QPair<QString, QString>> params{
        {QStringLiteral("ConniveStage"), stage},
        {QStringLiteral("ConniveCtrl"), QString::number(controllerId)},
        {QStringLiteral("ConniveSubject"), QString::number(subjectId)},
        {QStringLiteral("ConniveNum"), QString::number(num)},
    };
    appendIfSet(params, QStringLiteral("ConniveLeft"), left);
    if (!rest.isEmpty()) {
        QStringList ids;
        ids.reserve(rest.size());
        for (const int id : rest) {
            ids.append(QString::number(id));
        }
        params.append({QStringLiteral("ConniveRest"), ids.join(QLatin1Char(','))});
    }
    return finish(kDb, QStringLiteral("Connive"), std::move(params));
}

ScriptAbility ChosenModeRecordLink::toAbility() const
{
    return finish(kDb, QStringLiteral("ChosenModeRecord"), {{QStringLiteral("Mode"), mode}});
}

ScriptAbility StoreSVarLink::toAbility() const
{
    return finish(
        kDb, QStringLiteral("StoreSVar"),
        {{QStringLiteral("SVar"), svar}, {QStringLiteral("Type"), type}, {QStringLiteral("Expression"), expression}});
}

ScriptAbility ChangeZoneLink::toAbility() const
{
    return finish(kDb, QStringLiteral("ChangeZone"),
                  {{QStringLiteral("Defined"), defined},
                   {QStringLiteral("Origin"), origin},
                   {QStringLiteral("Destination"), destination}});
}

ScriptAbility BranchProbeLink::toAbility() const
{
    return finish(kDb, QStringLiteral("Branch"), {{QStringLiteral("BranchConditionSVar"), branchConditionSVar}});
}

ScriptAbility UnlessCostProbeLink::toAbility() const
{
    return finish(kDb, QStringLiteral("GainLife"), {{QStringLiteral("UnlessCost"), unlessCost}});
}

ScriptAbility SetStateLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfNonEmpty(params, QStringLiteral("Mode"), mode);
    appendIfNonEmpty(params, QStringLiteral("Defined"), defined);
    appendIfTrue(params, QStringLiteral("Optional"), optional);
    appendIfNonEmpty(params, QStringLiteral("ValidNewFace"), validNewFace);
    appendIfSet(params, QStringLiteral("TurnUpStage"), turnUpStage);
    appendIfSet(params, QStringLiteral("TurnUpCtrl"), turnUpCtrl);
    return finish(kDb, QStringLiteral("SetState"), std::move(params));
}

ScriptAbility AnimateLink::toAbility() const
{
    return finish(kDb, QStringLiteral("Animate"),
                  {{QStringLiteral("Defined"), defined},
                   {QStringLiteral("Types"), types},
                   {QStringLiteral("Duration"), duration}});
}

ScriptAbility PutCounterLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfNonEmpty(params, QStringLiteral("Defined"), defined);
    params.append({QStringLiteral("CounterType"), counterType});
    params.append({QStringLiteral("CounterNum"), QString::number(counterNum)});
    return finish(kDb, QStringLiteral("PutCounter"), std::move(params));
}

ScriptAbility VoteDoneLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    if (voteReveal.has_value()) {
        params.append({QStringLiteral("VoteReveal"), voteReveal->join(QLatin1Char(','))});
    }
    if (voteResults.has_value()) {
        params.append({QStringLiteral("VoteResults"), voteResults->join(QLatin1Char(','))});
    }
    return finish(kDb, QStringLiteral("VoteDone"), std::move(params));
}

ScriptAbility RepeatEachLink::toAbility() const
{
    return finish(
        kDb, QStringLiteral("RepeatEach"),
        {{QStringLiteral("RepeatPlayers"), repeatPlayers}, {QStringLiteral("RepeatSubAbility"), repeatSubAbility}});
}

ScriptAbility AttachLink::toAbility() const
{
    QList<QPair<QString, QString>> params{{QStringLiteral("ValidTgts"), validTgts}};
    appendIfSet(params, QStringLiteral("TgtZone"), tgtZone);
    return finish(kSp, QStringLiteral("Attach"), std::move(params));
}

ScriptAbility CounterLink::toAbility() const
{
    return finish(kDb, QStringLiteral("Counter"),
                  {{QStringLiteral("ValidTgts"), validTgts}, {QStringLiteral("TargetType"), targetType}});
}

ScriptAbility VentureLink::toAbility() const
{
    QList<QPair<QString, QString>> params;
    appendIfTrue(params, QStringLiteral("Undercity"), undercity);
    return finish(kDb, QStringLiteral("Venture"), std::move(params));
}

ScriptAbility TakeInitiativeLink::toAbility() const
{
    return finish(kDb, QStringLiteral("TakeInitiative"), {});
}

ScriptAbility BecomeMonarchLink::toAbility() const
{
    return finish(kDb, QStringLiteral("BecomeMonarch"), {});
}

ScriptAbility DrawLink::toAbility() const
{
    return finish(kDb, QStringLiteral("Draw"),
                  {{QStringLiteral("Defined"), defined}, {QStringLiteral("NumCards"), QString::number(numCards)}});
}

ScriptAbility DestroyLink::toAbility() const
{
    return finish(kSp, QStringLiteral("Destroy"), {{QStringLiteral("ValidTgts"), validTgts}});
}

ScriptAbility BookkeepingLink::toAbility() const
{
    return finish(kDb, QStringLiteral("Bookkeeping"),
                  {{QStringLiteral("ClearNotedCardsFor"), clearNotedCardsFor.join(QLatin1Char(','))}});
}

ScriptAbility ManaAbilityLink::toAbility() const
{
    return finish(kAb, QStringLiteral("Mana"),
                  {{QStringLiteral("Cost"), cost}, {QStringLiteral("Produced"), produced}});
}

ScriptAbility CyclingAbilityLink::toAbility() const
{
    return finish(kAb, QStringLiteral("Cycling"), {});
}

ScriptAbility UnearthAbilityLink::toAbility() const
{
    return finish(kAb, QStringLiteral("Unearth"), {});
}

LinkBuilder::LinkBuilder(const QString &kind, const QString &api) : kind(kind), api(api)
{
}

LinkBuilder &LinkBuilder::param(const QString &key, const QString &value)
{
    params.append({key, value});
    return *this;
}

LinkBuilder &LinkBuilder::sub(const QString &name)
{
    return param(QStringLiteral("SubAbility"), name);
}

ScriptAbility LinkBuilder::build() const
{
    return finish(kind, api, params);
}

} // namespace rules
