// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CONTROL_SPEC_H
#define COCKATRICE_RULES_CONTROL_SPEC_H

#include "card_script.h"
#include "target_spec.h"
#include "valid_selector.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What one control-changing script line says (CTRL-S1a). Parsing only: nothing here moves control, untaps or
 * grants keywords. It reads the `GainControl`, `ExchangeControl` and `ControlPlayer` ability APIs (`AB$`,
 * `SP$` and `DB$`) and `S:Mode$ Continuous | GainControl$ <player>` statics.
 *
 * Anything the spec does not model (mass `AllValid$`, remembered or imprinted cards, conditions, optional or
 * unless-paid effects, other durations, selectors the server cannot evaluate, ...) is listed in `reasons` and
 * the line must stay manual. Reasons are stable short codes: `param:<Key>`, `valid:<part>`, `defined:<v>`,
 * `newController:<v>`, `loseControl:<v>`, `affected:<v>`, `shape:<what>`.
 */
struct ControlSpec
{
    enum class Api
    {
        None,
        GainControl,
        /// `GainControlVariant`: the same shape as GainControl (CTRL-S1a), under a Forge AbilityKey some cards use
        /// for a `NewController$` other than `You` (a chosen or targeted player instead of the caster).
        GainControlVariant,
        ExchangeControl,
        ControlPlayer,
        Static, ///< `S:Mode$ Continuous | GainControl$ ...`
    };

    /// How long the change lasts, derived from `LoseControl$`.
    enum class Duration
    {
        Indefinite,           ///< no LoseControl: lasts until something else changes control
        UntilEndOfTurn,       ///< LoseControl contains EOT
        WhileSource,          ///< ends with the source leaving, losing control, untapping, or its static check failing
        NextTurn,             ///< ControlPlayer: the target player's next turn
        UntilYourNextTurnEnd, ///< `LoseControl$ UntilTheEndOfYourNextTurn`: until the end of the caster's next turn
        UntilEndOfCombat,     ///< `LoseControl$ EndOfCombat`: until the combat phase ends
    };

    Api api = Api::None;
    QString kind; ///< `AB`, `SP`, `DB`, or `Mode` for a static

    /// `ValidTgts$` as written, empty when the line does not target.
    QString validTgts;
    /// ValidTgts names a player (`Player`, `Opponent`) rather than permanents; `tgts` is then unused.
    bool targetsPlayer = false;
    bool opponentOnly = false; ///< `Opponent`
    ValidSelector tgts;        ///< for permanent targets
    int targetMin = -1;        ///< `TargetMin$`, -1 when absent
    int targetMax = -1;        ///< `TargetMax$`, -1 when absent
    /// The bound was written as an amount the resolve works out (`TargetMax$ OneEach` with its SVar), not a
    /// fixed integer; the server's target-range reader computes the real number for the cast/resolve.
    bool targetMinComputed = false;
    bool targetMaxComputed = false;
    /// `Defined$` as written (`Self`, `Targeted`, `ParentTarget`, `Enchanted`, ...), empty when absent.
    QString defined;

    /// Who ends up in control, as written: `NewController$` (GainControl), `Controller$` (ControlPlayer) or the
    /// static's `GainControl$` value. `You` when absent. For a GainControl whose ValidTgts is a player, that
    /// targeted player is the new controller and this stays `You` (see `controllerIsTarget`).
    QString newController = QStringLiteral("You");
    /// GainControl with `ValidTgts$ Opponent|Player` and a `Defined$` card: the target player gets the card.
    bool controllerIsTarget = false;

    /// `LoseControl$` values as written, in order.
    QStringList loseControl;
    bool endOfTurn = false;            ///< `EOT`
    bool leavesPlay = false;           ///< `LeavesPlay`: the source leaves the battlefield
    bool loseControlCondition = false; ///< `LoseControl`: the source's controller changes
    bool untilNextTurnEnd = false;     ///< `UntilTheEndOfYourNextTurn`
    bool endOfCombat = false;          ///< `EndOfCombat`
    bool combatOnly = false;           ///< ControlPlayer `Combat$ True`: the target's next combat phase only (CR 722.1)
    bool untapCondition = false;       ///< `Untap`: the source untaps
    bool staticCommandCheck = false;   ///< `StaticCommandCheck`: the static's condition stops holding
    Duration duration = Duration::Indefinite;

    /// ExchangeControl: the two permanents must share a card type (`TargetsWithSameCardType$`) or be controlled by
    /// different players (`TargetsWithDifferentControllers$`); otherwise the exchange does nothing (CR 701.12b).
    bool sameCardType = false;
    bool differentControllers = false;
    /// ExchangeControl's comparison with the parent target: `TargetsWithSharedCardType$ ParentTarget` (any shared
    /// card type), `TargetsWithSharedTypes$ <list>` (only these types count) and `TargetsWithRelatedProperty$
    /// LEPower|LECMC` (the target's power / mana value is at most the parent's). Empty when not written.
    QString sharedCardType;
    QStringList sharedTypes;
    QString relatedProperty;

    /// GAINCONTROL-DIRECTION: `GainControlVariant | AllValid$ <selector> | ChangeController$
    /// NextPlayerInChosenDirection`: each player gains control of the matching permanents of the next player in the
    /// direction an earlier ChooseDirection link picked. GAINCONTROL-OWNER: with `ChangeController$ CardOwner` each
    /// matching permanent goes to its owner instead (`toOwner`). Empty for every other line.
    QString allValid;
    ValidSelector allSelector;
    bool toOwner = false;
    /// `ChangeController$ Random` (Scrambleverse): each matching permanent goes to a player drawn at random for that
    /// permanent alone, so one resolve can scatter them over every seat.
    bool randomPlayer = false;

    bool untap = false;      ///< `Untap$ True`: untap the permanent when control changes
    QStringList addKeywords; ///< `AddKWs$ Haste & Flying`, one entry per keyword

    /// `RememberControlled$` / `RememberExchanged$`: the permanents whose control changed are remembered for the
    /// later links of the resolve (`Defined$ Remembered`).
    bool rememberControlled = false;
    bool rememberExchanged = false;

    /// Statics: `Affected$` selector and `AffectedDefined$` (`Enchanted`, `Equipped`, `Self`).
    QString affected;
    ValidSelector affectedSelector;
    QString affectedDefined;

    /// Why the server cannot act on this line; empty when it can.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return api != Api::None && reasons.isEmpty();
    }

    /// One ability or static line. api is None when the line is not one of the control APIs.
    /// @p allowX accepts `cmcLEX` style tests in ValidTgts$ (the target legality check reads SVar X).
    /// @p svars is the face's SVar map: when given, ValidTgts$ is read with the same X, Y and named-value
    /// binding the target picker does (`Creature.powerLTZ` with `Z:Count$CardPower`).
    static ControlSpec
    parse(const ScriptAbility &line, bool allowX = false, const QMap<QString, QString> *svars = nullptr);

    /// Every control line of a face: `A:` abilities, `S:` statics and ability SVars (sub-abilities).
    static QList<ControlSpec> parseFace(const CardFace &face);
};

/// Whether @p value names exactly one player a control-changing line can hand a permanent to: `NewController$`,
/// `Controller$` or a static's `GainControl$`. The parser (control_spec.cpp) and the GainControl family's own
/// check (effects/gain_control.cpp) both read this one table, so a form is never supported on one side only. A form
/// naming several players (`Player.Opponent`, a tie for the most life) is not here: one card goes to one player.
bool isSinglePlayerRef(const QString &value);

/**
 * `ControlSpell` (T8-494): taking control of a spell on the stack. The target is one stack object (a spell), named
 * by `ValidTgts$` (with `TargetType$ Spell`) or by `Defined$` (`Targeted`, `TriggeredSpellAbility`, `Remembered`).
 * `NewController$` names who takes it (`You` when absent), `Mode$ Gain` moves it and `Mode$ Exchange` swaps it with
 * the source permanent, `Remember$` / `RememberTargets$` keep it for the later links of the resolve. Anything else
 * is listed in reasons and stays manual.
 */
struct ControlSpellSpec
{
    QString kind;                                  ///< `SP`, `AB` or `DB`
    QString validTgts;                             ///< `ValidTgts$` as written, empty when the link reads `Defined$`
    TargetSpec tgts;                               ///< the target's player and card words
    QString targetType;                            ///< `TargetType$` as written
    StackTargetKinds targetKinds;                  ///< which stack objects the target may be
    QString defined;                               ///< `Defined$` as written
    QString mode = QStringLiteral("Gain");         ///< `Mode$`: `Gain` or `Exchange`
    QString newController = QStringLiteral("You"); ///< `NewController$`
    bool remember = false;                         ///< `Remember$ True`
    bool rememberTargets = false;                  ///< `RememberTargets$ True`
    QString targetValidTargeting;                  ///< `TargetValidTargeting$`: what the spell's own target must be
    int targetMin = -1;                            ///< `TargetMin$`, -1 when absent
    int targetMax = -1;                            ///< `TargetMax$`, -1 when absent
    QStringList reasons;                           ///< why the server can't act on this line; empty when it can

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    /// One `ControlSpell` ability link; false when @p line is not one.
    static bool parse(const ScriptAbility &line, ControlSpellSpec &out);
};

} // namespace rules

#endif
