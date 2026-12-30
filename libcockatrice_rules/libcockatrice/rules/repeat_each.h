// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REPEAT_EACH_H
#define COCKATRICE_RULES_REPEAT_EACH_H

#include "card_script.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <functional>

namespace rules
{

/// `Defined$` value naming the player a RepeatEach iteration is on. The check side sees the bare name; the resolver
/// writes `RepeatEachPlayer:<player id>` into each iteration's links.
/// Not a Forge name on purpose: Forge's own `Defined$ RememberedPlayer` outside a RepeatEach has no player to resolve.
constexpr const char *kRememberedPlayer = "RepeatEachPlayer";
/// Written by RepeatEachPlan::instantiate() on an Effect link of a `NextTurnForEachPlayer$` loop: the player whose next
/// turn the effect lasts through (it does nothing before that turn begins).
constexpr const char *kStartsOnTurnOf = "__StartsOnTurnOf";

/// `Defined$` value naming the controller of the card a RepeatEach over cards is on (`RememberedController`). The
/// plan writes it into the chain; RepeatEachPlan::instantiateCard() turns it into `RepeatEachPlayer:<controller id>`.
constexpr const char *kRememberedController = "RepeatEachController";

/// True for `RepeatEachPlayer` and `RepeatEachPlayer:<id>`.
bool isRememberedPlayer(const QString &defined);

/// The parameter keys whose value names the player a RepeatEach pass is on (the iteration's player over players,
/// the iteration card's controller over cards): the keys of the shared pass-player table. The support check, the
/// parse rewrite and instantiate()/instantiateCard() all read that table, so every key support accepts as a
/// pass-player read is rewritten per pass by instantiate().
QStringList passPlayerKeys();

/// A `ChoosePlayer` link a RepeatEach over cards can ask once per pass (Dack Fayden, Helping Hand): the caster picks
/// from `Choices$ Opponent.!IsRemembered` (the opponents not picked by an earlier pass), `RememberChosen$ True`,
/// nothing random and no branch of its own. The server asks it from the pass loop and gives the pick to the pass's
/// links.
bool isPerPassOpponentPick(const ScriptAbility &link);
/// The id in `RepeatEachPlayer:<id>`, or -1 when there is none.
int rememberedPlayerId(const QString &defined);

/// ASSIGN-GROUP: the `RepeatSubAbility$` a choice of an AssignGroup link runs once per player, when the choice is
/// itself a `RepeatEach | RepeatPlayers$ Remembered` over the assigned group. The server plans one pass per player
/// anyway, so it plans that inner chain instead of nesting the two loops. `ClearRememberedBeforeLoop$ True`,
/// `DamageMap$ True` and `ChangeZoneTable$ True` are read as no-ops: a pass starts with its player remembered,
/// damage waits for the resolve to end, and the zone table is display only. Empty when the choice is not that shape.
QString assignGroupPassLink(const ScriptAbility &choice);

/// Whether @p link is a `RepeatEach` whose own `SubAbility$` names the same SVar as its `RepeatSubAbility$` (Cirdan the
/// Shipwright's put loop). The loop already ran that link once per pass, so the trailing run is a no-op: it must not
/// run again after the loop, where `Remembered` is empty. Check and resolver both skip it through this.
bool trailingSubAbilityIsLoopBody(const ScriptAbility &link);

/// t8-989: whether @p link is a `RepeatEach` over players whose passes (the chain from its `RepeatSubAbility$`) end in
/// a `Cleanup | ClearRemembered$ True` that nothing follows: once the loop is done no player is remembered any more.
bool playerLoopClearsRemembered(const ScriptAbility &link, const QMap<QString, QString> &svars);

/// t8-990: the marker the Charm check adds to a mode that is a `RepeatEach` when no sibling mode remembers or imprints
/// anything: the mode's chain starts with an empty remembered set, so its first iteration is the chain's first link.
inline constexpr const char *kCharmModeFirst = "__CharmModeFirst";

/// t8-990: whether any svar reachable from @p start (through any param naming an svar) writes the remembered or
/// imprinted set (`Remember*`, `Imprint*`, `SetRemembered`, `RememberObjects`).
bool chainProducesRemembered(const QString &start, const QMap<QString, QString> &svars);

/// t8-989: whether @p link reads the remembered PLAYERS and nothing else of the memory (`Defined$ Player.IsRemembered`,
/// an amount of `Remembered$Amount`). With nobody remembered such a link does nothing (CR 121), so it follows a loop
/// that cleared the memory as a no-op. A link that reads remembered cards is not one.
bool readsOnlyRememberedPlayers(const ScriptAbility &link, const QMap<QString, QString> &svars);

/**
 * RepeatEach over players (REPEAT-EACH). The sub-ability chain named by `RepeatSubAbility$` runs once for each
 * player (`RepeatPlayers$ Player`, `Opponent`, `Player.Opponent`, or `OppNonDefendingPlayer`: every opponent of the
 * caster except the player this combat's attacker is attacking, which the resolver reads from the trigger event),
 * with the player the iteration is on standing in for `Defined$ Player.IsRemembered` / `Defined$ Remembered`. The
 * chain is rewritten link by link: the SubAbility$ links are flattened into a list and the remembered player becomes
 * `RepeatEachPlayer[:id]`, so the ordinary
 * effect planner reads it through its player lookup. `PlayerCountRemembered$LifeTotal | CardsInHand |
 * CardsInLibrary | CardsInGraveyard` (optionally `/HalfUp` or `/HalfDown`) amounts become literals read when the
 * iteration is planned, and only in the first link of the chain (the planner reads every player's state before
 * anything runs, so a later link would see stale numbers). A `ChooseCard` link may restrict its candidates to the
 * iteration player's cards through `Choices$` or `ControlledByPlayer$ Remembered`. Everything else stays unsupported
 * with a reason.
 *
 * REPEAT-COUNTS: a LoseLife LifeAmount$ or DealDamage NumDmg$ may also count the iteration player's
 * cards: `Count$Valid <sel>.RememberedPlayerCtrl` (battlefield, by controller) or `Count$ValidGraveyard
 * <sel>.RememberedPlayerCtrl` (that player's graveyard), with literal math suffixes. Every count is read before
 * anything runs, so one that an earlier link or an earlier iteration may change is refused (link_facts.h).
 *
 * REPEAT-CARDS: `RepeatCards$ <valid>` (with `Zone$ Battlefield | Graveyard | Hand | Exile | Library`, default
 * Battlefield) and
 * `DefinedCards$ Self` run the chain once for each card, in the listed order or, with `ChooseOrder$ True`, in the order
 * the caster picks. The card the iteration is on stands in for `Remembered`, but only through
 * `Defined$ RememberedController` (the card's controller, as a player) and `DamageSource$ Remembered` (see
 * damageFromCard). Any other use of the remembered card (card-valued Defined$, amounts that read it) stays manual.
 *
 * T8-351: a body selector reads the pass's own subject. `IsRemembered` / `!IsRemembered` is read (the pass frames its
 * subject as the remembered one, or leaves the real remembered set alone when it imprints), `Imprinted` is read under
 * `UseImprinted$ True`, and `ChangeType$ ...RememberedPlayerCtrl` is read in a pass over players.
 * `AlternativeDecider$ RememberedOwner` becomes `TargetedOwner` (the owner of the card the body moves), and a
 * `BranchConditionSVar` is left to the Branch's own check.
 * A RepeatEach inside a repeated chain stays manual (`param:RepeatEach.nested`).
 *
 * REPEAT-TYPES: `RepeatTypesFrom$ Valid<Zone> <selector>` runs the chain once per distinct card type among the cards
 * of that zone matching the selector, the type standing in for `ChosenType` while the pass runs (`Valid` alone is the
 * battlefield); `ThisTurnCast_Card...` reads this turn's cast cards instead of a zone.
 */
struct RepeatEachPlan
{
    enum class Who
    {
        Players,
        Opponents,
        /// `RepeatPlayers$ You`: one pass, for the caster (a vote's per-player count read for just you).
        You,
        /// `OppNonDefendingPlayer`: every opponent except the player the attacking creature is attacking (Myriad).
        /// The resolver knows the defending player from the trigger event; without one it refuses the loop.
        OpponentsExceptDefender,
        /// `Player.Allies`: the caster's teammates. The engine has no teams (every player stands alone), so the loop
        /// runs no pass.
        Allies,
        /// A player filter PlayerSpec reads (`playersForm`): `Opponent.LostLifeThisTurn`, `Player.NotedFor<name>`,
        /// `Player.HasCardsInHand_Card_LTX`. The resolver names the players with definedresolver::resolvePlayers.
        Spec,
    };
    /// A numeric parameter of a chain link whose value reads the iteration's player.
    struct Amount
    {
        int link = 0;
        QString key;
        QString stat;  ///< `LifeTotal`, `CardsInHand`, `CardsInLibrary` or `CardsInGraveyard`
        QString round; ///< empty, `HalfUp` or `HalfDown`
        /// The amount reads the card the iteration is on (`Remembered$CardPower | CardToughness | CardManaCost` in a
        /// LoseLife LifeAmount$ or DealDamage NumDmg$); stat then names that card stat.
        bool card = false;
        /// REPEAT-COUNTS: stat is a whole count expression (rules::CountExpr) in which the iteration's player stands in
        /// for the targeted player; the resolver evaluates it with that player as the target.
        bool count = false;
        /// The amount is a `ConditionCheckSVar$` gate: instantiate() writes the number it read, as `Number$N`, so
        /// the link's own check runs on the per-iteration value.
        bool condition = false;
        /// The amount reads a remembered last-known list (`RememberedLKI$...`): the list is materialized when the
        /// pass is planned, so links of the pass changing the cards themselves don't change what it records.
        bool lastKnownList = false;
        /// T8-991: a `CardsDrawn` history count that follows a Draw of the iteration player's own in the same pass.
        /// instantiate() leaves the count's text in the link instead of a number, and the resolver reads it when the
        /// link is planned, adding the draws already planned this resolve to the turn history.
        bool afterPassDraw = false;
    };

    /// What the RepeatEach iterates (REPEAT-CARDS / REPEAT-TYPES): players, the cards `RepeatCards$` matches,
    /// `DefinedCards$ Self`, or the distinct card types of a `RepeatTypesFrom$` pool.
    enum class Over
    {
        Players,
        Cards,
        DefinedCards,
        Types,
    };

    Who who = Who::Players;
    QString playersForm; ///< Who::Spec: the PlayerSpec form the resolver reads
    Over over = Over::Players;
    QString cardsValid; ///< `RepeatCards$` selector, Over::Cards
    /// `DefinedCards$ Remembered.<type>`: the selector (`Card.<type>`) the remembered cards must match,
    /// Over::DefinedCards
    QString definedValid;
    /// `Valid<Zone> <selector>` pool of a `RepeatTypesFrom$` loop: the distinct card types among the matching cards
    /// run the chain once each. Over::Types
    QString typesValid;
    /// The pool is this turn's cast cards (`ThisTurnCast_Card...`) instead of a zone's cards. Over::Types
    bool typesFromCast = false;
    QString typesFrom; ///< `RepeatTypesFrom$` as written, Over::Types
    /// `Zone$` as server zone names (`table`, `grave`, `hand`, `rfg`, `deck`, ...), in the script's order: Over::Cards
    /// scans each of them, the Over::Types pool is read from the one zone its `Valid<Zone>` prefix names.
    QStringList zones;
    /// `StartingWith$` over players: `You` or `Opponent` (the next opponent) goes first and the others follow in turn
    /// order. Empty when the script doesn't say.
    QString startingWith;
    /// `NextTurnForEachPlayer$ True`: each pass's Effect links carry `__StartsOnTurnOf$ <player id>` (instantiate()).
    bool nextTurnForEachPlayer = false;
    bool chooseOrder = false; ///< `ChooseOrder$ True`: the caster orders the cards before the loop
    /// `RepeatOptionalForEachPlayer$ True`: each player of a player loop is asked whether their pass runs
    /// (the link's `RepeatOptionalMessage$` is the question). A declined pass simply does not run.
    bool optionalForEachPlayer = false;
    /// A link says `DamageSource$ Remembered` (or `Imprinted` under `UseImprinted$`): the card the iteration is on
    /// deals the damage. The parameter stays on the link and the pass frames that card as the source.
    bool damageFromCard = false;
    /// `DefinedCards$ Targeted | DirectRemembered`: the cards are the legal targets of the nearest earlier targeted
    /// link, known only once the resolver has read the arrows. The resolver keeps the link as a marker and splices
    /// the instantiated chain in (one pass per target) after the targets are read.
    bool deferred = false;
    bool directRemembered = false; ///< `DirectRemembered`: the earlier link must be a ChangeZone that remembers
    /// `DefinedCards$ Remembered | DirectRemembered`: the cards are the ones earlier links of this resolve remembered
    /// (read while the chain is planned, spliced in place by the resolver); `DirectRemembered` after a targeted
    /// ChangeZone may instead take that link's targets.
    /// Also `RepeatCards$` when every alternative asks for a remembered card (`Card.greatestRememberedCMC`) and
    /// `Zone$` names every zone the card may be in, after a Discard named by an SVar that remembers its cards (the
    /// face's own ability line can't be seen from here, so a discard written there stays manual): the resolver keeps
    /// the remembered cards the selector matches (over stays Over::Cards). Any other `RepeatCards$` on the resolve's
    /// memory is unsupported.
    bool fromRemembered = false;
    /// `RepeatCards$` over the permanents an earlier TapAll remembered (T8-789): the resolver reads each card's live
    /// controller and power/toughness/mana value where it splices the passes, so a per-card amount can be baked.
    bool cardStats = false;
    /// `DefinedCards$ ChosenCard`: the cards an earlier ChooseCard of the same chain chose. The resolver plans the
    /// chooser before this marker, so it splices one pass of the chain per chosen card there, as for fromRemembered.
    bool fromChosen = false;
    /// `RepeatPlayers$ Player.NotedFor<name>`: the players the chain's Bookkeeping links noted. Those links are
    /// planned before the marker, so the resolver splices one pass per noted player where it reaches the marker.
    bool fromNoted = false;
    /// `RepeatPlayers$ ImprintedOwner`: the distinct owners of the cards the chain's earlier links imprint. Those
    /// links are planned before the marker, so the resolver splices one pass per owner where it reaches the marker.
    bool fromImprintedOwners = false;
    /// `RepeatCards$ Card.IsImprinted` after a `DigUntil | ImprintFound`: the cards this resolve imprinted. The
    /// resolver pauses before the marker, so the cards are where they landed, and splices one pass per card there.
    /// Set by the parser only when rules::imprintedPoolSplicable holds for the links before the marker.
    bool fromImprinted = false;
    /// `UseImprinted$ True`: `ImprintedController` names the iteration card's controller, as `RememberedController`.
    bool useImprinted = false;
    /// `AmountFromVotes$ True`: each pass reads how many votes its card got as `Votes`. Only a loop over the cards a
    /// vote remembered (`DefinedCards$ Remembered`, `UseImprinted$ True`) has them; the resolver inlines the count
    /// into the pass's links.
    bool amountFromVotes = false;
    /// `ClearRemembered$ True` on a loop over remembered cards: the set is cleared once the subject list is taken,
    /// so each pass sees only its own card and the links after the loop see empty memory.
    bool clearRemembered = false;
    /// `ClearRemembered$ True` on a loop that is not over the remembered set: the set is cleared once before the
    /// first pass, so the chain's own Remember writes accumulate across the passes (Starlight Spectacular).
    bool clearRememberedBeforePasses = false;
    /// `ClearRememberedBeforeLoop$ True`, read once here. On a loop over noted players whose body remembers the
    /// caster, each pass starts and ends with its own players only (Master of Ceremonies); the resolver reads this
    /// field to mark the pass group, and the support check above reads it to judge the body.
    bool clearRememberedBeforeLoop = false;
    QList<ScriptAbility> chain; ///< SubAbility$ removed, Defined$ rewritten
    QList<Amount> amounts;
    /// The SVars the count amounts were read with, chain-state operands rewritten to their per-iteration
    /// form (iterationSvars()). The resolver hands this to the count it reads for a pass, so the operand it
    /// evaluates is the one the support check judged (RepeatEachPlayer), not the card's original chain state.
    /// Empty when no amount is a count.
    QMap<QString, QString> countSvars;
    QStringList reasons; ///< why the ability can't be automated; empty when it can

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }
    /// Reads a `RepeatEach` link (its `SubAbility$` is not part of the plan: the caller follows it afterwards).
    static RepeatEachPlan parse(const ScriptAbility &link, const QMap<QString, QString> &svars);
    /// The chain for one iteration. @p playerId is -1 for the support check; @p stat reads a player stat by name.
    [[nodiscard]] QList<ScriptAbility> instantiate(int playerId,
                                                   const std::function<int(const QString &stat)> &stat) const;
    /// The chain for one iteration over cards: `Defined$ RememberedController` names @p controllerId (-1 for the
    /// support check).
    /// @p cardStat reads `CardPower`, `CardToughness` or `CardManaCost` of the iteration's card (null: 1, for the
    /// check).
    [[nodiscard]] QList<ScriptAbility>
    instantiateCard(int controllerId, const std::function<int(const QString &stat)> &cardStat = {}) const;
    /// True when a count amount (Amount::count) may no longer be what the board says now once @p earlier has run: the
    /// links of this resolve that come before the RepeatEach.
    [[nodiscard]] bool countsDisturbedBy(const QList<ScriptAbility> &earlier) const;
    /// #2451: a pass over players has an @p api link (Discard or Sacrifice) whose cards somebody picks. The server
    /// can't ask it once an earlier link of the spell has changed every player's hand or board.
    [[nodiscard]] bool asksForPick(const QString &api) const;
    /// The value of @p stat for a player with these numbers, rounded as @p round says.
    static int rounded(int value, const QString &round);
};

/// The pool a `RepeatCards$ Card.IsImprinted` loop at @p marker reads is only this resolve's `DigUntil | ImprintFound`
/// cards: a DigUntil with `ImprintFound$ True` comes before the marker, and no other link (before it) imprints, keeps
/// or forgets imprinted cards. When @p zones (server zone names) is not empty the dig's landing zone
/// (`FoundDestination$`, Hand by default) must be one of them. The parser and the server splice share this check, so
/// the parser never accepts a pool the splice would refuse.
inline bool imprintedPoolSplicable(const QList<ScriptAbility> &links,
                                   int marker,
                                   const QStringList &zones = {},
                                   bool typesLoop = false)
{
    bool produced = false;
    for (int i = 0; i < marker && i < links.size(); ++i) {
        const ScriptAbility &link = links.at(i);
        const bool dig = link.api == QLatin1String("DigUntil");
        // REPEAT-TYPES: a `RepeatTypesFrom$ ValidLibrary Card.IsImprinted` loop may read the cards a PeekAndReveal
        // revealed (`ImprintRevealed$`); they stay in the library, so the loop's pool zone must be the library.
        const bool peek = typesLoop && link.api == QLatin1String("PeekAndReveal");
        for (const auto &param : link.params) {
            const QString &key = param.first;
            const bool off = param.second.trimmed().compare(QLatin1String("False"), Qt::CaseInsensitive) == 0;
            if (key.startsWith(QLatin1String("Imprint")) || key == QLatin1String("ClearImprinted") ||
                key == QLatin1String("ForgetImprinted") ||
                (key == QLatin1String("ForgetObjects") && param.second.trimmed() == QLatin1String("Imprinted"))) {
                if (off) {
                    continue;
                }
                if (peek && key == QLatin1String("ImprintRevealed")) {
                    if (!zones.isEmpty() && !zones.contains(QStringLiteral("deck"))) {
                        return false;
                    }
                    produced = true;
                    continue;
                }
                if (!(dig && key == QLatin1String("ImprintFound"))) {
                    return false;
                }
                produced = true;
                if (!zones.isEmpty()) {
                    static const QMap<QString, QString> landing = {{"Battlefield", "table"},
                                                                   {"Exile", "rfg"},
                                                                   {"Hand", "hand"},
                                                                   {"Graveyard", "grave"},
                                                                   {"Library", "deck"}};
                    const QString dest =
                        link.param(QStringLiteral("FoundDestination"), QStringLiteral("Hand")).trimmed();
                    if (!landing.contains(dest) || !zones.contains(landing.value(dest))) {
                        return false;
                    }
                }
            }
        }
    }
    return produced;
}

} // namespace rules

#endif
