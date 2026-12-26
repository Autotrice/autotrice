// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ABILITY_GRANT_H
#define COCKATRICE_RULES_ABILITY_GRANT_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * What one `S:Mode$ Continuous | AddAbility$ / AddTrigger$ / AddStaticAbility$ / AddSVar$ ...` line grants, as far as
 * the server understands it (GRANTED-ABILITIES S1: parser only; the server does not run granted lines yet).
 *
 * The named SVars live on the **grantor's** face, so every granted line is checked against that face. A line that
 * fails keeps the reason names `checkContinuous` has always reported (`static-param:Continuous.AddAbility.<api>`,
 * `.AddTrigger`, `.AddStaticAbility`) so coverage diffs stay readable.
 */
struct AbilityGrant
{
    bool present = false; ///< a Continuous static with AddAbility$, AddTrigger$, AddStaticAbility$ or AddSVar$
    ValidSelector affected;
    StaticCondition condition;
    /// `TopCardOfLibraryIs$ <selector>`: the grant applies only while the top card of the source controller's library
    /// matches. The server's ContinuousWalk reads it for every grant line (same gate as GainedAbilities).
    bool hasTopCard = false;
    ValidSelector topCard;
    QStringList abilities;    ///< SVar names from AddAbility$ (split on " & ")
    QStringList triggers;     ///< SVar names from AddTrigger$
    QStringList statics;      ///< SVar names from AddStaticAbility$
    QStringList replacements; ///< SVar names from AddReplacementEffect$
    QStringList addSvars;     ///< names from AddSVar$; fine when each is an SVar of the grantor face
    QStringList unsupported;  ///< stable reasons
    /// GRANTED-ABILITIES S2: the grant adds only `AB$ Mana` lines the mana path can run for the affected permanent
    /// (no triggers, statics, SVars, riders or conditions), so the server runs it.
    bool manaOnly = false;
    /// CONT-ADDTRIGGER: the grant adds only triggers (AddTrigger$, with at most AddSVar$ beside it), each of which the
    /// trigger path can judge; the server offers them for the affected permanent while the static is on.
    bool triggerOnly = false;
    /// CONT-ADDABILITY: the grant adds only activated abilities (`AB$`, not mana) the activate path can run for the
    /// affected permanent: a cost the payer reads, no zone or per-turn limit, a chain the grantor face passes.
    bool activatedOnly = false;
    /// CONT-GRANTS-2: the AddAbility$ names split by the reader that runs them (mana path, activate path).
    QStringList manaAbilities;
    QStringList activatedAbilities;
    /// T5b-CONT-ADDABILITY: every AddAbility$ line is run by one of those readers and none of them is refused (the
    /// granted line's own reasons are empty). The outer line's other keys may still be unsupported: they are the
    /// line's blockers then, not the grant.
    bool abilitiesRun = false;
    /// CONT-GRANTS-2: the grant adds only AddSVar$ names the grantor face holds and no line, so it changes nothing the
    /// rules engine reads (AI hints such as `SVar:HasAttackEffect:TRUE`).
    bool hintOnly = false;
    /// STATION-ADDSTATIC: every AddStaticAbility$ line is one the server reads as the source's own static while its
    /// `Station$ N` threshold holds: keywords, P/T or land plays, on an `AffectedDefined$ Self` Station line.
    bool stationStatics = false;
    /// GRANT-STATIC: every AddStaticAbility$ line is a keyword or P/T static (never land plays) the server reads as the
    /// receiver's own static, on a line without `Station$`. The grantor's face holds the names and SVars; "Self",
    /// "You" and "Equipped" in the granted line mean the receiver's.
    bool otherStatics = false;
    /// GRANT-COST: every AddStaticAbility$ line is a `ReduceCost` / `RaiseCost` mode, on a line without `Station$`,
    /// from the battlefield. The server prices spells and abilities with it as the receiver's own cost static ("Self"
    /// is the receiver). Never set together with otherStatics: the keyword and P/T readers do not see these lines.
    bool costStatics = false;
    /// AG2: every AddStaticAbility$ line is a combat mode (`isGrantedCombatMode`) on a line without `Station$`, from
    /// the battlefield. The combat readers see it as the receiver's own static ("Self" is the receiver). Never set
    /// together with otherStatics or costStatics: the keyword, P/T and cost readers do not see these lines.
    bool combatStatics = false;
    /// R6a: every AddStaticAbility$ line is a `MayPlay$` permission static on a line without `Station$`, from the
    /// battlefield or command zone. The play-permission reader sees it as the receiver's own static ("Self", "You" and
    /// "Equipped" are the receiver's).
    bool playStatics = false;
    /// R6a: every AddStaticAbility$ line is a `Panharmonicon` static on a line without `Station$`, from the
    /// battlefield. The trigger-offer reader counts it as the receiver's own static.
    bool panharmoniconStatics = false;
    /// R6a: every AddReplacementEffect$ line names an `Event$ ...` replacement the server applies, on a line without
    /// `Station$`, from the battlefield. The replacement readers see it as the receiver's own replacement.
    bool replacementStatics = false;
    /// CONT-GRANTS-2: the server runs every part of the grant: each AddAbility$ line is a mana or activated line its
    /// reader runs, each AddTrigger$ line passes, AddStaticAbility$ only as stationStatics or otherStatics (mixed
    /// grants included). AddSVar$ is fine beside them: the granted lines are always read from the grantor face, where
    /// those SVars already are.
    bool runs = false;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty() &&
               !(abilities.isEmpty() && triggers.isEmpty() && statics.isEmpty() && replacements.isEmpty());
    }

    static AbilityGrant parse(const ScriptAbility &ability, const CardFace &grantorFace);
};

/// AG2: the combat modes a granted static (an Animate's `staticAbilities$` or a Continuous `AddStaticAbility$`) may
/// have, each read by the combat restriction holders for the receiver.
bool isGrantedCombatMode(const QString &mode);

/// The switch that lets `checkContinuous` stop reporting a supported grant as manual. Off in S1: the server cannot
/// run granted lines yet, so every grant still reports its legacy reason.
constexpr bool kAbilityGrantsRun = false;

/// S2 turns on the one case the server runs: a grant whose lines are all mana abilities (`AbilityGrant::manaOnly`).
constexpr bool kManaGrantsRun = true;

/// CONT-ADDTRIGGER turns on the second case: a grant whose lines are all triggers (`AbilityGrant::triggerOnly`).
constexpr bool kTriggerGrantsRun = true;

/// CONT-ADDABILITY turns on the third case: a grant whose lines are all activated abilities
/// (`AbilityGrant::activatedOnly`).
constexpr bool kActivatedGrantsRun = true;

/// The per-turn cap on a granted ability: the tighter of the granted line's `ActivationLimit$` and the granting
/// static's `GainsAbilitiesLimitPerTurn$`. 0 means no limit, and a limit on one side does not loosen the other.
int grantedActivationLimit(int lineLimit, int grantLimit);

/// CONT-GRANTS-2: whether the activate path pays @p costText for a granted ability: a cost v1 pays, or one with a
/// single `Sac<N/...>` / `Discard<N/...>` / `Return<N/...>` part the ability-cost picker reads (`Sac<1/CARDNAME>` is
/// the affected permanent) and the rest v1 pays. A part naming `OriginalHost` (the grantor) is not read. `Q` and
/// `SubCounter<N/TYPE>` are paid on the receiver (GRANTED-COST); #3026: a counter put on it (`AddCounter<1/M1M1>`)
/// is not.
bool grantedCostPayable(const QString &costText);

/// GRANTED-ABILITIES-REST: the line the grantor face's SVar @p svar holds, without a `Secondary$ True` marker (it only
/// says the text is printed elsewhere). `#<n>` names the face's n-th printed ability instead: a gained one.
ScriptAbility grantedAbilityLine(const CardFace &grantor, const QString &svar);

/// Whether the activate path runs @p line (an `AB$`, not mana) for a permanent it isn't printed on: no zone, loyalty or
/// per-turn limit, every activation gate readable and a cost the payer reads. The chain is checkAbilityChain's to
/// judge.
///
/// With @p allowLoyalty a `Planeswalker$ True` line whose whole cost is one loyalty part (`AddCounter<N/LOYALTY>`,
/// `SubCounter<N/LOYALTY>`, `SubCounter<X/LOYALTY>`) is read too: a static's AddAbility$ gives it to a planeswalker,
/// which pays it like a printed loyalty ability. The Continuous AddAbility$ path and the GainsAbilitiesOf$ path
/// (Kasmina, Nicol Bolas, Dragon-God) ask for this; the activation path keeps CR 606.3 (one loyalty ability per
/// permanent per turn, printed and granted together).
bool grantedActivationRuns(const CardFace &grantor, const ScriptAbility &line, bool allowLoyalty = false);

/**
 * GRANTED-ABILITIES-REST: `GainsAbilitiesOf$ <selector> | GainsAbilitiesOfZones$ <zones>`: the affected permanent has
 * the activated abilities of every card the selector matches (Necrotic Ooze). Only the battlefield, graveyards and
 * exile are read, and only selectors that need no link between the source and the card. `GainsAbilitiesOfDefined$
 * Self|ChosenCard` names the source or its chosen cards instead, and `GainsValidAbilities$` narrows the gained set
 * (loyalty / mana abilities). Each ability that is gained is judged when it is asked for: one no path runs is not
 * offered and stays with the player.
 */
struct GainedAbilities
{
    /// Which of the source card's abilities are gained. Forge's `GainsValidAbilities$ Activated[.<predicate>]` narrows
    /// the activated set; every form so far starts with Activated (Triggered and other categories stay manual).
    struct AbilityFilter
    {
        std::optional<bool> loyalty; ///< true: loyalty abilities only, false: none of them
        std::optional<bool> mana;    ///< true: mana abilities only, false: none of them

        /// Whether @p line, whose SVars are on @p face, is one the filter keeps: isManaAbility() and
        /// isLoyaltyAbility() (the same tests the activate path uses).
        [[nodiscard]] bool accepts(const ScriptAbility &line, const CardFace &face = {}) const;
    };

    /// What `GainsAbilitiesOfDefined$` names, when the server can find it.
    enum class FromDefined
    {
        None,
        Self,       ///< the static's own source (Kasmina gives her loyalty abilities)
        ChosenCard, ///< the cards a ChooseCard link kept on the source
    };

    bool present = false;
    ValidSelector affected;
    /// `GainsAbilitiesOf$` (or `GainsAbilitiesOfDefined$`) is on the line: activated abilities are gained.
    bool hasFrom = false;
    ValidSelector from; ///< whose abilities; judged with the static's source as the source
    /// `GainsTriggerAbsOf$ <selector>`: whose triggered abilities are gained too, beside the activated ones. Judged
    /// like `GainsAbilitiesOf$` (the selector matches the card the abilities are printed on).
    ValidSelector triggersFrom;
    bool hasTriggersFrom = false;
    FromDefined fromDefined = FromDefined::None;
    AbilityFilter filter;
    /// `GainsAbilitiesLimitPerTurn$ N`: each gained ability may be activated N times per turn (0: no limit given).
    /// The activate path counts it per receiving permanent and grant, like `ActivationLimit$` on the gained line.
    int limitPerTurn = 0;
    /// `ManaConversion$ <words>` on the line: how mana may be spent to pay the gained abilities (empty: none).
    QString manaConversion;
    QStringList zones; ///< Battlefield, Graveyard, Exile, Library (the top card only)
    /// `TopCardOfLibraryIs$ <selector>`: the gate on the top card of the source controller's library, read from
    /// the live top card like KeywordGrant's. hasTopCard is false when the line has no such gate.
    bool hasTopCard = false;
    ValidSelector topCard;
    StaticCondition condition;
    QStringList unsupported;
    /// The keys this parse did not read, each with the reason it left (an empty list: no reason more specific than
    /// the key itself). A key missing here was read; keys the gain does not own at all are not listed.
    QMap<QString, QStringList> unreadKeys;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty();
    }

    /// Whether @p key is one this gain judges: the Gains* parameters it reads (activated and triggered),
    /// Affected / AffectedDefined / EffectZone and the static's gate keys. Every other key of the line belongs to
    /// another reader.
    static bool ownsKey(const QString &key);

    static GainedAbilities parse(const ScriptAbility &ability, const CardFace &face);
};

/// The `Server_Card::offeredAbility` number of an ability token that stands for a granted ability. The token's
/// `offeredTriggerSvar` is `<grantor face name><SVar>`, which names the line on the grantor's face.
constexpr int kGrantedAbilityOffer = 92002;

} // namespace rules

#endif
