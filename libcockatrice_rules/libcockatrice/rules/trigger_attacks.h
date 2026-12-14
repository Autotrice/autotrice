#ifndef COCKATRICE_RULES_TRIGGER_ATTACKS_H
#define COCKATRICE_RULES_TRIGGER_ATTACKS_H

#include "card_script.h"
#include "trigger_self_state.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/// Who or what an attack was declared against, as a trigger's `Attacked$` / `AttackedTarget$` lists it:
/// comma-separated alternatives of `You`, `Opponent` (or `Player.Opponent`), `Player`, `Planeswalker`,
/// `Planeswalker.YouCtrl` and `Planeswalker.OppCtrl` and `Battle`. An empty list accepts any target.
struct AttackTargets
{
    enum class Kind
    {
        Player,
        Planeswalker,
        Battle
    };
    bool any = true;           ///< no restriction written
    bool you = false;          ///< the trigger's controller
    bool opponent = false;     ///< a player other than the trigger's controller
    bool player = false;       ///< any player
    bool planeswalker = false; ///< a planeswalker
    bool pwYouCtrl = false;    ///< `Planeswalker.YouCtrl`
    bool pwOppCtrl = false;    ///< `Planeswalker.OppCtrl`
    bool battle = false;       ///< `Battle`: any battle

    /// @p controlledByYou: for a player target, it is the trigger's controller; for a planeswalker, the
    /// trigger's controller controls it.
    [[nodiscard]] bool accepts(Kind kind, bool controlledByYou) const;
};

/// The Attacks / AttackersDeclared part of a `T:` line. Parsed by TriggerSpec::parse; the server half
/// consults it once attackers are noted.
struct AttacksSpec
{
    enum class Who
    {
        Any,
        You,
        Opponent
    };

    bool declaredBatch = false; ///< Mode$ AttackersDeclared (once per declaration) or AttackersDeclaredOneTarget (once
                                ///< per attacked target) instead of Mode$ Attacks (per attacker)
    ValidSelector attackers; ///< `ValidCard$` (Attacks) or `ValidAttackers$` (AttackersDeclared; absent means any card)
    bool selfOnly = false;   ///< `ValidCard$ Card.Self` exactly
    TriggerSelfState selfState; ///< Attacks: `IsSaddled` / `wasCastByYou` lifted out of `ValidCard$`
    AttackTargets attacked;     ///< `Attacked$` / `AttackedTarget$`
    /// AttackersDeclared: `.EnchantedBy Aura.YouCtrl` lifted out of `ValidAttackers$`; the attacker also has an Aura
    /// the watcher's controller controls attached.
    bool enchantedByYourAura = false;
    Who attackingPlayer = Who::Any; ///< `AttackingPlayer$` (AttackersDeclared)
    bool alone = false;             ///< `Alone$ True`: the attacker is the only creature declared
    bool hasAmount =
        false;        ///< `ValidAttackersAmount$`: how many attackers pass `ValidAttackers$` (EQ/NE/GE/GT/LE/LT + N)
    QString amountOp; ///< the comparison written, "GE"
    int amountN = 0;  ///< ...and the number it compares to
    [[nodiscard]] bool amountHolds(int count) const;
    bool optional = false; ///< `OptionalDecider$ You`
    QString execute;       ///< the `Execute$` SVar name

    /// Stable reasons (`trigger-valid:...`, `trigger-param:<Mode>.<Key>`, `trigger-zone:...`); empty when
    /// every parameter is understood. Does not include the `trigger:<Mode>` gate TriggerSpec adds.
    QStringList unsupported;

    static AttacksSpec parse(const ScriptAbility &trigger);
};

} // namespace rules

#endif
