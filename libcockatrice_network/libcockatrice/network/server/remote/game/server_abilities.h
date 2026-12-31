#ifndef SERVER_ABILITIES_H
#define SERVER_ABILITIES_H

#include <QList>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/cost.h>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;
struct GrantedActivatedAbility;
namespace rules
{
struct CardFace;
class CardScriptLibrary;
} // namespace rules

/// Whether the server will run ability @p abilityIndex of @p face. @c reason is empty when it will.
struct AbilityRefusal
{
    QString reason;
    /// "the server does not automate this" rather than "there is nothing to activate".
    bool unsupported = false;
    /// The index is a mana ability (they stay on TapForMana).
    bool mana = false;
};

/// The one place that decides what Command_ActivateAbility accepts, shared with the ability list of
/// Response_CardSupport so both always agree on indices.
AbilityRefusal checkAbility(const rules::CardFace &face, int abilityIndex);

/// ACTIVATION-PHASES on a spell: why the spell face @p face (named @p cardName) may not be cast in the game's current
/// phase (its `SP$` line says `ActivationPhases$`, and `ActivationFirstCombat$` once an earlier combat has happened);
/// empty when it may. Shares the phase check of activateAbility.
QString spellPhaseRefusal(const Server_Game *game, const rules::CardFace &face, const QString &cardName);

/// CS10: the activation kinds @p cost shows before it is paid: "TapCost", "SacrificedToPay", "CountersRemovedToPayGE2".
QStringList activationKindsOfCost(const rules::Cost &cost);

/// Mode$ AbilityCast: @p player put an ability of @p source on a stack (@p token, null for a keyword activation that
/// resolves at once) or tapped it for mana (kind "ManaAbility"). @p kinds says what the ability is. Noted before the
/// cost is paid, so a source that is sacrificed as the cost is seen as it was. Nothing when automation is off.
void noteAbilityActivated(Server_Player *player,
                          const rules::CardScriptLibrary &library,
                          Server_Card *source,
                          Server_Card *token,
                          const QStringList &kinds,
                          bool tappedCostPaid = false);

/// An untapped creature that can crew a Vehicle and the power it adds.
struct CrewCandidate
{
    Server_Card *card = nullptr;
    int power = 0;
};

/// TAP-POWER-VALUE: the bonus @p card's own `Mode$ TapPowerValue` statics add when it pays @p kinds (bit 1 Crew,
/// bit 2 Saddle, bit 4 Station, bit 8 Station when the stationed permanent is a Spacecraft: pass 4|8 then, so a plain
/// `Activated.Station` term still applies). @p toughness is set when a matching static says the creature pays with
/// its toughness instead of its power.
int tapPowerValueBonus(const rules::CardScriptLibrary &library, const Server_Card *card, int kinds, bool &toughness);

/// KW-CREW-COST: the untapped creatures @p player controls that can pay `Crew @p needed` of @p vehicle (CR 702.122: any
/// untapped creature, summoning-sick ones too, never the Vehicle itself) with the power each adds, as the P/T compute
/// left it. Returns why the server cannot offer the crew (a creature it cannot read, total power below @p needed, too
/// many to list), empty when @p out is a complete choice list.
QString crewCandidates(Server_Player *player,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *vehicle,
                       int needed,
                       QList<CrewCandidate> &out);

/// What Command_ActivateAbility did (docs/forge-rules.md, "Activated abilities").
struct AbilityActivation
{
    /// The ability token now on the activator's stack; null when refused.
    Server_Card *token = nullptr;
    /// Why the server will not run it; set exactly when @c token is null.
    QString reason;
    /// The refusal is "the server does not automate this" rather than "there is nothing to activate".
    bool unsupported = false;
    /// A rule the activation may break (sorcery speed); never a refusal.
    QString advisory;
    /// The source card's name, empty for a face-down card.
    QString cardName;
    /// PW-LOYALTY-COST: the whole cost is one loyalty part (`AddCounter<N/LOYALTY>` / `SubCounter<N/LOYALTY>`), so
    /// there is nothing to choose and it is paid as the ability is activated (CR 606.4, 602.2b), without a
    /// Command_PayCost.
    bool loyaltyOnlyCost = false;
    /// The whole cost is the source's own {T}: like a loyalty cost there is nothing to choose, so it is paid as the
    /// ability is activated when the source can be tapped for it (serverrules::canPayOwnTap).
    bool tapOnlyCost = false;
    /// KW-CREW-COST (CR 702.122, 602.2b): the ability is a Vehicle's Crew N. Tapping the crew is its cost, so the
    /// caller asks which untapped creatures to tap (@c crewOptions, together at least @c crewNeeded power) as it is
    /// activated. -1 for any other ability.
    int crewNeeded = -1;
    QList<CrewCandidate> crewOptions;
};

/// Puts an ability token for ability @p abilityIndex (an index into the face's `A:` lines) of @p source on
/// @p player's stack. Refuses only what cannot run: a face-down or script-less card, an index that is not an
/// activated ability, a mana ability (those stay on TapForMana) or a chain the server does not automate.
/// A loyalty cost the server pays (loyalty-only, or @p payCost) that would take loyalty below 0 is refused (CR 606.6).
/// Costs are otherwise never checked here; the token's own Cost$ is offered through Command_PayCost.
AbilityActivation activateAbility(Server_Player *player,
                                  const rules::CardScriptLibrary &library,
                                  Server_Card *source,
                                  int abilityIndex,
                                  GameEventStorage &ges,
                                  bool payCost = false);

/// CONT-ADDABILITY: the same for an ability a static grants @p source right now, addressed by its key
/// (`G:<controllerId>:<grantorCardId>:<SVar>`, see grantedAbilitiesOf). Refused when no static gives it any more. The
/// token is named after @p source, marked as an ability of it, and carries the grantor's face name and SVar so it
/// resolves from the grantor's script even if the grant has ended by then.
AbilityActivation activateGrantedAbility(Server_Player *player,
                                         const rules::CardScriptLibrary &library,
                                         Server_Card *source,
                                         const QString &key,
                                         GameEventStorage &ges);

/// Why activating @p granted (an ability of @p source found by its key) would be refused right now; empty when it
/// would run. These are the checks activateGrantedAbility makes before it puts the token on the stack, shared with
/// the ability list of Response_CardSupport so both agree.
QString grantedAbilityRefusal(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              int activatorId,
                              const Server_Card *source,
                              const GrantedActivatedAbility &granted);

/// What Command_ActivateAbility with `cycle` found on a card in hand.
struct CyclingCheck
{
    /// Why the server will not cycle it; empty when it will.
    QString reason;
    /// The refusal is "the server does not automate this" rather than "there is nothing to cycle".
    bool unsupported = false;
    /// The `Cycling` or `TypeCycling` cost (valid when @c reason is empty).
    rules::Cost cost;
    /// A TypeCycling keyword was chosen: after the discard the search is put on the stack. @c searchIndex is its
    /// place among the face's TypeCycling lines and @c cardType what it looks for.
    bool search = false;
    int searchIndex = 0;
    QString cardType;
    /// The TypeCycling line a static gave the card (empty for a printed one): the search still needs it after the card
    /// has left the hand.
    QString grantedLine;
};

/// Looks for a `Cycling` or `TypeCycling` keyword on @p card (in hand) that the server can pay. @p typeChoice 0 takes
/// the first readable plain Cycling line, else the first readable TypeCycling line; N > 0 takes the N-th TypeCycling
/// line.
CyclingCheck checkCycling(const rules::CardScriptLibrary &library, Server_Card *card, int typeChoice = 0);

#endif
