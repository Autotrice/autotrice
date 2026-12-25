// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHANGE_TARGETS_H
#define COCKATRICE_RULES_CHANGE_TARGETS_H

#include "card_script.h"
#include "target_spec.h"
#include "valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * What a Forge `ChangeTargets` link asks for (CHANGE-TARGETS): "change the target of target spell with a single
 * target", "you may choose new targets for target spell". Parsing only. The stack object is named by one target
 * (`ValidTgts$` with `TargetType$`) or by `Defined$ TriggeredSpellAbility` (the spell a trigger is about), `Targeted`
 * (what an earlier link of the chain targeted) or `Remembered` (what an earlier link of the resolve remembered, if it
 * is still on the stack). `TargetRestriction$` is read as player words and/or card selectors. `ChangeSingleTarget$`
 * changes one target only, `RandomTarget$` (with `RandomTargetRestriction$`) picks with the server's RNG, and
 * `Chooser$ You` names the link's controller, who chooses anyway, and `DefinedMagnet$` names the new target directly.
 * The `TargetType$` shape (kinds, `.singleTarget` / `.numTargets EQ1`, `+IsTargeting Self|You`, card words) is read by
 * the shared stack-target reader (target_spec.h). Everything outside the captured set (another `Chooser$`,
 * UnlessCost$, ...) adds a reason to `unsupported` and the link stays manual.
 */
struct ChangeTargetsSpec
{
    QString kind;      ///< `SP`, `AB` or `DB`
    QString defined;   ///< `Defined$` as written
    QString validTgts; ///< `ValidTgts$` as written, empty when the link does not target
    ValidSelector tgts;
    QString targetType;              ///< `TargetType$` as written (empty: a spell)
    StackTargetKinds targetTypeSpec; ///< the same value read by the shared stack-target reader
    /// `DefinedMagnet$ <Defined form>`: the new target is that permanent itself (`Self`: the source; `Enchanted`: the
    /// permanent the source is attached to), when it is a legal target. No choice is asked.
    QString definedMagnet;
    bool optional = false;     ///< `Optional$ True`: "you may choose new targets"
    bool singleTarget = false; ///< every `TargetType$` alternative says `.singleTarget` / `.numTargets EQ1`: only a
                               ///< spell with one target is legal
    /// `TargetValidTargeting$`: what the spell's target must be (card alternatives in `targeting`, player words in
    /// `targetingPlayers`). Empty `targetingText` = no filter.
    QString targetingText;
    ValidSelector targeting;
    QList<ValidSelector::PlayerWord> targetingPlayers;
    /// `ConditionTargetValidTargeting$`: the effect runs only when the stack object's target is one this filter
    /// names (card alternatives in `conditionTargeting`, player words in `conditionTargetingPlayers`). Unlike
    /// `TargetValidTargeting$` it is a condition on the effect, not a filter on the choice: when it fails the link
    /// does nothing and still resolves.
    QString conditionTargetingText;
    ValidSelector conditionTargeting;
    QList<ValidSelector::PlayerWord> conditionTargetingPlayers;
    /// `ConditionTargetsSingleTarget$ True|False`: the effect runs only when the stack object has exactly one
    /// target (or, `False`, when it does not). Same condition semantics as above.
    std::optional<bool> conditionSingleTarget;
    /// `TargetRestriction$` as written; the new target must be one of the player words in `restrictPlayers` when it is
    /// a player, and match the card selector `restrict` when it is a card (`restrictsCards`).
    QString restrictText;
    QList<ValidSelector::PlayerWord> restrictPlayers;
    ValidSelector restrict;
    bool restrictsCards = false;
    /// `ChangeSingleTarget$ True`: change one target of the spell (the first arrow drawn), even when it has several.
    bool changeSingleTarget = false;
    /// `RandomTarget$ True`: the server picks each new target with its RNG instead of asking.
    bool randomTarget = false;
    /// `RandomTargetRestriction$`, read only with `RandomTarget$`: a random pick must satisfy it too (same shape as
    /// `TargetRestriction$`).
    QString randomRestrictText;
    QList<ValidSelector::PlayerWord> randomRestrictPlayers;
    ValidSelector randomRestrict;
    bool randomRestrictsCards = false;
    /// `Chooser$`: who picks the new target. Only `You` (the link's controller, the default) is read.
    QString chooser;
    QStringList unsupported; ///< short reasons, deduplicated, in the order met

    [[nodiscard]] bool hasTargeting() const
    {
        return !targetingText.isEmpty();
    }
    [[nodiscard]] bool hasConditionTargeting() const
    {
        return !conditionTargetingText.isEmpty();
    }
    [[nodiscard]] bool hasRestriction() const
    {
        return !restrictText.isEmpty();
    }
    [[nodiscard]] bool hasRandomRestriction() const
    {
        return !randomRestrictText.isEmpty();
    }
    /// Does the player word list @p words admit a player who is (@p isYou) the link's controller?
    [[nodiscard]] static bool playerAdmitted(const QList<ValidSelector::PlayerWord> &words, bool isYou);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }

    /// Parses one ability line; false when its API is not ChangeTargets (the spec is then untouched).
    static bool parse(const ScriptAbility &line, ChangeTargetsSpec &out);

    /// The stack-object kinds `targetType` allows for @p kind (`Spell`, `Activated`, `Triggered`), whose controller is
    /// @p youControl (the link's controller). `SpellAbility` stands for all three, `.YouCtrl` limits to the link's
    /// controller.
    [[nodiscard]] bool allowsKind(const QString &kind, bool youControl) const;
};

} // namespace rules

#endif
