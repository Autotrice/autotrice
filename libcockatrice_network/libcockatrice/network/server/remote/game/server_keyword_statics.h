#ifndef COCKATRICE_SERVER_KEYWORD_STATICS_H
#define COCKATRICE_SERVER_KEYWORD_STATICS_H

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/valid_selector.h>

class Server_Card;
class Server_CardZone;
class Server_Player;
class Server_Game;
class GameEventStorage;

namespace rules
{
class CardScriptLibrary;
}

/// The keywords the battlefield's `S:Mode$ Continuous | AddKeyword$` statics grant a card right now.
struct GrantedKeywords
{
    QStringList keywords;          ///< each keyword once, in the order found
    bool unknown = false;          ///< a grant or selector could not be evaluated; the list may be incomplete
    QStringList uncertainKeywords; ///< keywords that may still apply when `unknown` is true
    bool repeated = false;         ///< a stack grant gave the same Affinity keyword twice (it stacks; not summed)
    /// STACK-CASCADE: the permanents whose `AffectedZone$ Stack` static gives the spell Cascade, one per grant line.
    QList<const Server_Card *> cascadeGrantors;
    /// Parallel to `cascadeGrantors`: the face of the card whose script holds the grant (its SVars hold the trigger).
    /// For an Effect-hosted grant (Bigger on the Inside) the grantor is the receiver but the face is the Effect's.
    QList<const rules::CardFace *> cascadeFaces;
    /// STACK-STORM: the same for a stack grant of Storm (Ral, Crackling Wit; Storm, Force of Nature; Crackling
    /// Spellslinger), one per grant line. The server offers the spell's Storm trigger for each.
    QList<const Server_Card *> stormGrantors;
    QList<const rules::CardFace *> stormFaces;
    /// Newest Layer 6 timestamp seen for each granted keyword (0 when unknown/printed).
    QHash<QString, quint64> keywordTimestamps;
};

/**
 * SHARED-KEYWORDS: whether some card in @p sharedZones (any live player's) that matches @p restrictions has @p keyword
 * (by name: `Flying`, `Protection` matches any `Protection:...`). `you` is the controller the selector's YouCtrl reads
 * and @p source the card whose line asks. Unknown when a card that might match can't be judged (face down, an
 * ability-loss effect that may remove its keywords). Used by the Continuous grants and the Pump / PumpAll arm.
 * @p landwalks, when given and @p keyword is the bare `Landwalk`, gets every `Landwalk:<ValidLand>` keyword the
 * matching cards have (each with its land selector) and the walk reads on instead of stopping at the first.
 */
rules::Match sharedKeywordAmong(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const QStringList &sharedZones,
                                const rules::ValidSelector &restrictions,
                                const Server_Player *you,
                                const Server_Card *source,
                                const QString &keyword,
                                const QList<Server_Card *> *remembered = nullptr,
                                QStringList *landwalks = nullptr);

/**
 * KEYWORD-FACTS: true while grantedKeywordsOf is walking the board's statics on this thread. Whatever builds card facts
 * meanwhile (serverrules::factsOf) answers the printed keywords, so a keyword read inside a keyword walk can't loop.
 */
bool keywordWalkActive();

/// keywordWalkActive() for a place where the walk changes what is returned: the read is recorded (noteWalkRead()), so
/// no cache shares that answer with a read outside the walk.
bool keywordWalkRead();

/**
 * Works out the keywords granted to @p card from the live board. Nothing is cached: every call walks every
 * live player's face-up permanents. A grant the server can't evaluate, or a selector that can't be decided,
 * adds nothing and sets `unknown`. Face-down permanents neither grant nor receive, unless @p faceDownGrants asks what
 * a face-down @p card is given.
 */
GrantedKeywords grantedKeywordsOf(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *card,
                                  bool faceDownGrants = false);

/**
 * Adds to @p uncertain what depends on it: a static whose selector or condition reads a keyword in doubt ("other
 * creatures you control with flying have indestructible") may or may not give @p card its keywords, so those are in
 * doubt too, and so on. @p keywords are the ones @p card has otherwise. Walks the board only when @p uncertain names
 * something.
 */
void addDependentKeywords(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          const QStringList &keywords,
                          QStringList &uncertain);

/**
 * ZONE-KEYWORDS: the `Cycling:<cost>` keywords the battlefield's `AffectedZone$ Hand` statics give @p card while it is
 * in its owner's hand (empty for a card anywhere else or face down). Computed from the live board on every call and
 * never stored, so the grant ends the moment its source leaves. A grant or selector the server can't decide sets
 * `unknown`. @p asHand reads the card as if it were still in that hand (the foretell action reads the grant on the
 * move out, after the card has already left the hand and been turned face down).
 */
GrantedKeywords grantedHandKeywordsOf(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const Server_Card *card,
                                      const Server_CardZone *asHand = nullptr);

/**
 * GRAVEYARD-KEYWORDS: the keywords the battlefield's `AffectedZone$ Graveyard` statics (`Unearth:<cost>`,
 * `Escape:<cost> ExileFromGrave<..>`) give @p card while it is in a graveyard, or while it is a spell cast from one
 * (the cast is priced then). `CardManaCost` is replaced by the card's own mana cost; a card with no payable cost gets
 * nothing from such a grant. Computed on every call, never stored, so the grant ends the moment its source leaves.
 */
GrantedKeywords
grantedGraveyardKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// GRAVEYARD-KEYWORDS: the first supported granted keyword of kind @p wanted that @p card has in a graveyard (kind None
/// when there is none).
rules::AltCastSpec grantedGraveyardAltOf(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Card *card,
                                         rules::AltCastSpec::Kind wanted);

/**
 * STACK-CONVOKE: the keywords (`Convoke`) the battlefield's `AffectedZone$ Stack` statics give @p card while it is a
 * spell on the stack (empty for a card anywhere else or face down). Computed from the live board on every call and
 * never stored. A grant or selector the server can't decide sets `unknown`.
 */
GrantedKeywords
grantedStackKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/// KW-BLITZ: whether an effect gives (or may give: an undecided grant counts) the spell @p card on the stack blitz
/// (`AddKeyword$ Blitz:<cost>:<spells>`). The server doesn't run a granted blitz, so the player is told.
bool hasGrantedBlitz(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/**
 * HASTE-SICKNESS: for every face-up battlefield permanent, works out whether it has Haste now (script,
 * until-end-of-turn grants, continuous statics: combatKeywordsOf) and sends AttrHasHaste to the game for each one that
 * differs from what clients were last told. Run from Server_Game::recomputeStatics, so it follows statics coming and
 * going, Pump grants expiring, control changes and undo. Nothing is sent when nothing changed.
 */
void syncHasteStatics(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges);

/// The granted keywords clients show for @p card (ServerInfo_Card.granted_keywords): grantedKeywordsOf without the
/// marker the server keeps for itself. Empty for a face-down card.
QStringList shownGrantedKeywords(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);

/**
 * Sends Event_CardEffectsChanged with every battlefield card whose until-end-of-turn summary or granted keywords differ
 * from what clients were last told; nothing when none does. Run from Server_Game::recomputeStatics inside its
 * BoardEvalScope and right before syncHasteStatics, which needs the same granted keywords: they are worked out once.
 * With @p ges null nothing is sent: the values are only noted as told (a full game state just carried them).
 */
void syncCardEffects(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage *ges);

/// What a permanent's keywords, printed or granted, say about being targeted.
enum class TargetKeywordVerdict
{
    Allowed,
    Blocked, ///< Shroud, Hexproof, or Hexproof from a quality the targeting object has
    Unknown  ///< protection, or a hexproof quality or grant the server can't read: left to the players
};

/**
 * Whether @p caster (the controller of the spell or ability @p targeting, which may be null when unknown) may
 * target @p card, which @p controller controls: Shroud stops everyone, Hexproof stops opponents, and
 * `Hexproof:<quality>` stops opponents' sources the quality (read with the ValidSelector code) matches. Ward does not
 * stop targeting. Fills @p reason for Blocked and Unknown.
 */
TargetKeywordVerdict targetKeywordVerdict(const rules::CardScriptLibrary &library,
                                          const Server_Card *card,
                                          const Server_Player *controller,
                                          const Server_Player *caster,
                                          const Server_Card *targeting,
                                          QString &reason);

/**
 * KW-PROTECTION: whether @p protectedCard (a battlefield permanent) has protection, printed or granted, from @p source
 * (the card dealing damage, targeting, blocking or being attached: a creature, a spell on the stack, an Aura or an
 * Equipment). Yes when some Protection quality matches, Unknown when none matches but one can't be decided (a quality
 * the ValidSelector doesn't read, or a source whose colours are unknown), No otherwise. A null @p source is Unknown if
 * the permanent has any protection. Always No in a game with automation off.
 * With @p attached, @p source is already attached to the permanent and the question is whether it falls off: "this
 * effect doesn't remove ..." then counts (White Ward stays on, another white Aura or a second White Ward doesn't).
 */
rules::Match protectedFrom(const rules::CardScriptLibrary &library,
                           const Server_Card *protectedCard,
                           const Server_Card *source,
                           bool attached = false);

#endif
