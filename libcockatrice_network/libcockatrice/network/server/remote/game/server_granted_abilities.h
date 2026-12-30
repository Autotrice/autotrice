#ifndef COCKATRICE_SERVER_GRANTED_ABILITIES_H
#define COCKATRICE_SERVER_GRANTED_ABILITIES_H

#include <QList>
#include <QString>
#include <functional>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <optional>

class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
}

namespace serverrules
{
struct EffectStaticSource;
}

/// The `Server_Card::addActivation` key for offers of a granted trigger (`ActivationLimit$`): one count per receiving
/// permanent, grantor name and SVar. Grant list positions shift as grants come and go, so they can't be the key.
int grantedActivationKey(const QString &grantorName, const QString &svar);

/// STATION-ADDSTATIC: @p source's `S:` lines now: those of @p face plus each static a `Station$ N | AddStaticAbility$`
/// line grants while the source has N or more charge counters. Read every call, so removing counters ends the grant.
QList<rules::ScriptAbility> liveStaticsOf(const Server_Card *source, const rules::CardFace &face);

/// One `S:` line some live source holds: a face-up permanent's static, or a running Effect's (FX-S1).
struct ContinuousStatic
{
    const Server_Player *player = nullptr; ///< the source's controller
    const Server_Card *source = nullptr;
    const rules::CardFace *face = nullptr; ///< the source's face: its SVars hold what the line names
    const rules::ScriptAbility *ability = nullptr;
    const serverrules::EffectStaticSource *effect = nullptr; ///< FX-S4: what `IsRemembered` reads
    /// GRANT-STATIC: the grantor's own gate or selector could not be decided, so a match is only Unknown.
    bool uncertain = false;
    /// TIMESTAMPS (CR 613.7): permanent stamp, max(receiver, grantor) for granted static, or effect stamp.
    quint64 timestamp = 0;
};

/// GRANT-STATIC: a static another permanent grants to a receiver (`AddStaticAbility$`, keywords and P/T). The name and
/// its SVars are read from the grantor's face; "Self", "You" and "Equipped" in the line mean the receiver's.
struct GrantedStatic
{
    rules::ScriptAbility ability;
    const rules::CardFace *face = nullptr; ///< the grantor's face
    QString svar;                          ///< the AddStaticAbility$ name on the grantor's face
    bool uncertain = false;                ///< the grantor's gate or selector can't be decided for this receiver
    quint64 timestamp = 0;                 ///< CR 613.7a: max(receiver, grantor)
    const Server_Card *grantor = nullptr;  ///< the permanent whose static made the grant (set for replacement lines)
};

/// The statics other permanents grant, worked out from the live board. Built once per walk; it keeps only the outer
/// lines, so it is empty (and free to ask) on a board with no `AddStaticAbility$` grantor.
class StaticGrants
{
public:
    /// GRANT-COST: with @p costLines the grantors are the `AddStaticAbility$` lines of cost modes (`costStatics`),
    /// read only by the cost reader; otherwise the keyword and P/T ones (`otherStatics`).
    /// AG2: with @p combatLines the grantors are the combat-mode ones (`combatStatics`), and `of` also returns the
    /// receiver's live Animate `staticAbilities$` lines (an `EndOfTurnBuff::addStatics`, read only for combat modes and
    /// CantRegenerate).
    /// R6a: @p playLines reads the `MayPlay$` ones, @p panharmoniconLines the `Panharmonicon` ones, and
    /// @p replacementLines the `AddReplacementEffect$` ones (an `Event$` line each).
    /// With @p onlyKey only grantors that may grant a line with that parameter count (rules::staticMayCarry).
    StaticGrants(Server_Game *game,
                 const rules::CardScriptLibrary &library,
                 bool costLines = false,
                 bool combatLines = false,
                 bool playLines = false,
                 bool panharmoniconLines = false,
                 bool replacementLines = false,
                 const QString &onlyKey = {});

    [[nodiscard]] bool empty() const
    {
        return grantors.isEmpty() && !anyAnimated;
    }
    /// The lines granted to @p receiver. The outer gate and selector are judged with the grantor as the source (a No
    /// drops the line, an Unknown keeps it with `uncertain`). A face-down or phased-out receiver gets nothing.
    [[nodiscard]] QList<GrantedStatic> of(const Server_Card *receiver) const;
    /// CR 614.12: the replacement lines battlefield statics grant to a card that is about to enter (it is still in
    /// hand, on the stack or in the command zone, so `of` would give nothing). @p facts are the entering card's
    /// lookahead facts, @p controller the player it enters under, @p ownerId its owner.
    [[nodiscard]] QList<GrantedStatic> ofEntering(const Server_Card *entering,
                                                  const rules::CardFacts &facts,
                                                  const Server_Player *controller,
                                                  int ownerId,
                                                  const QSet<const Server_Card *> &enteringSet = {}) const;

private:
    struct Grantor
    {
        const Server_Player *player;
        const Server_Card *source;
        const rules::CardFace *face;
        const rules::ScriptAbility *line;
        rules::AbilityGrant grant;
        bool uncertain = false;
        bool onlyItself = false; ///< the selector names the grantor alone (ValidSelector::namesOnlySource)

        [[nodiscard]] bool mayReach(const Server_Card *receiver) const
        {
            return !onlyItself || source == receiver;
        }
    };
    Server_Game *game;
    const rules::CardScriptLibrary &library;
    QList<Grantor> grantors;
    bool combatLines = false;
    bool playLines = false;
    bool panharmoniconLines = false;
    bool replacementLines = false;
    bool anyAnimated = false; ///< some live buff carries `addStatics` (only looked for with combatLines)
};

/**
 * The one walk behind every "what does a continuous static give this card" reader (keywords, granted abilities):
 * visits each static of every face-up permanent, then of each running Effect, in seat order, then card id, then
 * script order. Nothing is cached across calls. The visitor judges the line with gate() and affects().
 */
class ContinuousWalk
{
public:
    ContinuousWalk(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

    /// Whether the line's condition holds now; Unknown when the board can't decide it.
    rules::Match gate(const ContinuousStatic &line, const rules::StaticCondition &condition);
    /// Whether the walked card is one of the line's affected cards.
    /// KEYWORD-FACTS: with @p keywords the walked card is judged as having exactly that keyword list (a selector
    /// reading `withFlying` sees it), instead of the printed one a keyword walk otherwise gives.
    /// @p keywordsIncomplete says the list may be missing keywords (an earlier grant was undecidable), so an
    /// absent keyword is Unknown rather than No.
    rules::Match affects(const ContinuousStatic &line,
                         const rules::ValidSelector &affected,
                         const QStringList *keywords = nullptr,
                         bool keywordsIncomplete = false) const;

    /// With @p onlyKey the visitor uses no line without that parameter, so a granted line that can't have it may be
    /// left out. Working out the granted lines reads the facts of every receiver, and those reads start such walks
    /// again.
    void forEach(const std::function<void(const ContinuousStatic &)> &visit, const QString &onlyKey = {});

private:
    Server_Game *game;
    const rules::CardScriptLibrary &library;
    const Server_Card *card;
    std::optional<bool> typesMutable; ///< only worked out when a gated grant needs a board
    QList<Server_Player *> players;
};

/// A granted `AB$ Mana` line a static gives a permanent right now.
struct GrantedManaSet
{
    QList<rules::GrantedManaLine> lines;
    bool unknown = false; ///< a grant or selector could not be evaluated; the list may be incomplete
};

/**
 * Mana abilities granted to @p card by `AddAbility$` statics on the live board (GRANTED-ABILITIES S2). Derived on every
 * call, never stored: the key `G:<controllerId>:<grantorCardId>:<SVar>` lives exactly as long as the grant. Only grants
 * `AbilityGrant::manaOnly` accepts are read. Face-down permanents neither grant nor receive.
 */
GrantedManaSet grantedManaOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// A trigger grant a static gives a permanent right now (CONT-ADDTRIGGER): the SVars of @c face name the trigger
/// lines, and the offer is made in the grantor's name, as for an Animate-granted trigger.
struct GrantedTriggerSet
{
    struct Line
    {
        const Server_Card *grantor = nullptr;
        const rules::CardFace *face = nullptr;
        QStringList svars; ///< the AddTrigger$ names, in script order (a `#T<n>` marker for a gained printed trigger)
        /// GRANTED-ABILITIES-REST: the trigger is a printed one of @c face, gained through `GainsTriggerAbsOf$`
        /// (`svars` holds `#T<n>`, its index in `face->triggers`). The offer is named after the gained card. Also a
        /// trigger a copy has beside the copied card's own (`GainThisAbility$`, `AddTriggers$`, `AtEOTTrig$`), found
        /// on the card that gave it.
        bool gained = false;
        const Server_Card *printedOn = nullptr; ///< the card the gained trigger is printed on
        /// The players the card that made the grant remembered (an Effect's, or the grantor card's own): what
        /// `Player.OriginalHostRemembered` names in the granted trigger. Unread unless @c hostPlayersKnown.
        QList<int> hostPlayers;
        bool hostPlayersKnown = false;
    };
    QList<Line> lines;
};

/**
 * Triggers granted to @p card by `AddTrigger$` statics on the live board. Derived on every call, never stored: the
 * trigger exists exactly as long as the static is on and @p card is in its affected set. Only grants
 * `AbilityGrant::triggerOnly` accepts are read; a line whose gate or selector can't be decided grants nothing.
 */
GrantedTriggerSet
grantedTriggersOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// An activated ability a static gives a permanent right now (CONT-ADDABILITY).
struct GrantedActivatedAbility
{
    const Server_Card *grantor = nullptr;
    const rules::CardFace *face = nullptr; ///< the grantor's face: its SVars hold the line and its SubAbility chain
    QString svar;
    QString key; ///< `G:<controllerId>:<grantorCardId>:<SVar>`, what Command_ActivateAbility.ability_key names
    rules::ScriptAbility line;
    /// `GainsAbilitiesLimitPerTurn$ N` on the granting static: N uses of this ability per turn (0: no limit).
    int limitPerTurn = 0;
};

/**
 * Activated abilities granted to @p card by `AddAbility$` statics on the live board. Derived on every call, never
 * stored: the ability exists exactly as long as the static is on and @p card is in its affected set, so it is gone
 * the moment the grantor leaves, and a reconnecting client sees it again with no state of its own. Only grants
 * `AbilityGrant::activatedOnly` accepts are read; a line whose gate or selector can't be decided grants nothing.
 */
QList<GrantedActivatedAbility>
grantedAbilitiesOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// A printed activated ability of another card that a `GainsAbilitiesOf$` static gives a permanent right now
/// (GRANTED-ABILITIES-REST).
struct GainedAbility
{
    const Server_Card *grantor = nullptr;  ///< the static's source, not the card the ability is printed on
    const rules::CardFace *face = nullptr; ///< the face the ability is printed on
    QString svar; ///< `#<n>`: the face's n-th printed ability (`#<letter>`: a basic type's; `#T<n>`: its n-th trigger)
    QString key;  ///< `G:<controllerId>:<sourceCardId>:<face name>#<n>`
    rules::ScriptAbility line;
    const Server_Card *printedOn = nullptr; ///< the card the ability is printed on (its provider id names the printing)
    /// `GainsAbilitiesLimitPerTurn$ N` on the granting static: N uses of this ability per turn (0: no limit).
    int limitPerTurn = 0;
    /// `ManaConversion$ <words>` on the granting static: how mana may be spent to pay this ability (empty: none).
    QString manaConversion;
};

/**
 * Every `AB$` line @p card has through `GainsAbilitiesOf$` statics, mana lines included, whether or not a path runs it.
 * With @p includeTriggers the printed triggered abilities (`#T<n>`, `GainsTriggerAbsOf$`) of the same cards come too.
 * Derived on every call, never stored, so an ability is gone when the static's source or the card it is printed on
 * leaves. Printed abilities only: what a keyword or another static gives that card is not read. Two cards with the same
 * face give an ability once. A gate, a selector or a card that can't be decided gives nothing.
 */
QList<GainedAbility> gainedAbilitiesOf(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       const Server_Card *card,
                                       bool includeTriggers = false);

/// The trigger a granted-trigger token stands for: @p svar names an SVar holding a `Mode$` trigger (`AddTrigger$`),
/// or `#T<n>` the @p face's n-th printed trigger (`GainsTriggerAbsOf$`). Invalid when neither names one.
rules::ScriptAbility grantedTriggerLineOf(const rules::CardFace &face, const QString &svar);

/// What an ability token that stands for a granted ability (`isOfferedAbility` with kGrantedAbilityOffer) runs: the
/// line and the grantor's face, found by the face name the token carries. Null face when the grantor is not scripted.
struct GrantedAbilityLine
{
    const rules::CardFace *face = nullptr;
    rules::ScriptAbility line;
    QString svar;
};
GrantedAbilityLine grantedAbilityLineOf(const rules::CardScriptLibrary &library, const Server_Card *token);

/// The text a granted-ability token keeps in `offeredTriggerSvar`.
QString grantedAbilityToken(const rules::CardFace &face, const QString &svar);

/// D2: the `Server_Card::addActivation` key that counts `ActivationLimit$` uses of one granted ability on the
/// permanent that has it: one count per grantor face and SVar, read from the token text @p grantToken.
int grantedAbilityLimitKey(const QString &grantToken);

#endif
