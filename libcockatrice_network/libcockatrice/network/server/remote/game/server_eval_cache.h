#ifndef SERVER_EVAL_CACHE_H
#define SERVER_EVAL_CACHE_H

#include "server_effect_statics.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_rules_support.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QStringList>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/valid_selector.h>
#include <memory>
#include <optional>

class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
} // namespace rules

namespace serverrules
{

struct TapModifierLines;

/// The one key of every per-card facts answer a BoardEvalCache keeps: the card, and the walk state it was read
/// in (factsCacheWalk()). Built only by factsKey(), so no cache can key on its own subset of the walk flags.
struct FactsKey
{
    const Server_Card *card = nullptr;
    int walk = 0;

    bool operator==(const FactsKey &other) const = default;
};

inline size_t qHash(const FactsKey &key, size_t seed = 0) noexcept
{
    return qHashMulti(seed, key.card, key.walk);
}

/// The walk state a per-card facts answer is kept under: factsWalkFlagsBesideResolveObjects() without the
/// greatestPower board fill, whose reads are kept only when KeepableRead finds them plain (they then share the plain
/// key). The caches that leave out reads lent a resolving ability's objects still say so at their call site.
int factsCacheWalk();
/// The key of @p card's answer read now. Every per-card facts cache reads and writes through it.
FactsKey factsKey(const Server_Card *card);

/// The two walk bits of FactsKey::walk that most answers never look at: a keyword walk and a walk judging the ability
/// changes. An answer worked out without looking is the same with them set or not, and WalkCache shares it.
inline constexpr int kKeywordWalkBit = 2;
inline constexpr int kJudgingAbilityChangesBit = 8;

/// Records that the walk state behind @p bits (of those two) shaped the answer being worked out. Every place that
/// lets a keyword walk or judgingAbilityChanges change what it returns calls this first, whichever way the flag is set.
void noteWalkRead(int bits);

/// The two bits' reads since this was made.
class WalkReads
{
public:
    WalkReads();
    [[nodiscard]] int bits() const;

private:
    quint64 keyword;
    quint64 judging;
};

/// Held by the guard that sets @p bit: a read of it below the guard finds it set whatever the caller's walk, so it
/// says nothing about the caller's answer and is forgotten.
class SettledWalkBit
{
public:
    explicit SettledWalkBit(int bit);
    ~SettledWalkBit();
    SettledWalkBit(const SettledWalkBit &) = delete;
    SettledWalkBit &operator=(const SettledWalkBit &) = delete;

private:
    int bit;
    quint64 before;
};

/// A per-card facts cache. An answer is filed under every walk state that differs from the one it was read in
/// only by bits it never looked at. One that did look is found only by that exact walk state, and finding it counts as
/// a look, so an answer built on top of it is filed the same way.
template <typename V> class WalkCache
{
public:
    [[nodiscard]] const V *find(const FactsKey &key) const
    {
        const auto it = entries.constFind(key);
        if (it == entries.cend()) {
            return nullptr;
        }
        noteWalkRead(it->read);
        return &it->value;
    }

    /// @p read is the WalkReads::bits() of working @p value out.
    void insert(const FactsKey &key, const V &value, int read)
    {
        const int unread = (kKeywordWalkBit | kJudgingAbilityChangesBit) & ~read;
        // every subset of the unread bits, the empty one last
        for (int set = unread;; set = (set - 1) & unread) {
            entries.insert({key.card, (key.walk & ~unread) | set}, {value, read});
            if (set == 0) {
                break;
            }
        }
    }

private:
    struct Entry
    {
        V value;
        int read = 0;
    };
    QHash<FactsKey, Entry> entries;
};

/// Which RefCardsScope a read was taken in, and the objects it lent then (refScopeKey()). The Remembered and
/// Exiled cards are kept themselves: a RepeatEach pass swaps one Remembered card for another of the same count. The
/// sacrificed and discarded facts are only appended to during a resolve, so their counts tell them apart.
struct RefScopeKey
{
    qint64 serial = -1;
    std::optional<QList<const Server_Card *>> remembered;
    std::optional<QList<const Server_Card *>> exiled;
    qint64 sacrificed = -1;
    qint64 discarded = -1;
    bool operator==(const RefScopeKey &other) const = default;
};

/**
 * Per-thread, strictly read-only evaluation cache valid only inside a BoardEvalScope.
 * Never spans mutations (Layer 2 moves, attribute writes, SBA moves, or trigger offer creation).
 * Callers with re-entrancy guards (abilityLossWalkActive, keywordWalkActive, isGrantingTypes, goadFillActive)
 * MUST check those guards before reading or writing per-card results.
 */
struct BoardEvalCache
{
    struct StaticCardRef
    {
        Server_Player *player = nullptr;
        const Server_Card *card = nullptr;
        const rules::CardFace *printedFace = nullptr;
        bool hasRemoveAllAbilities = false;
        bool hasTypeGrant = false;
        bool hasColorStatic = false;
        bool hasStaticGrantor = false;
        bool hasCantTarget = false;
    };

    /// A card (or Effect source) carrying a non-Inert replacement line, for the replacement readers' early outs.
    struct ReplacementRef
    {
        Server_Player *controller = nullptr;
        const Server_Card *card = nullptr;
        QString zone;   ///< TABLE or COMMAND; empty for an EffectStatic source
        int events = 0; ///< union of spec.events of its non-Inert lines
    };

    struct PermNameEntry
    {
        const Server_Card *card = nullptr;
        bool known = true;
        QStringList names;
    };

    struct PlayerNameCache
    {
        bool built = false;
        rules::CardFacts::NameRef yourGraveyardNames;
        rules::CardFacts::NameRef roomYouCtrlNames;
        /// `SharesColorWith TopOfLibrary`: the colours of this player's library top card, read once per command.
        bool topLibraryBuilt = false;
        rules::CardFacts::ColorRef topLibraryColorRef;
        QStringList allBattlefieldNames;
        QHash<QString, int> nameCounts;
        int unknownNameCards = 0;
        QHash<const Server_Card *, PermNameEntry> byCard;
        /// Shared BoardContext snapshot when cardPlayer == youPlayer and the card has no unique name to exclude.
        rules::detail::ColdPtr<rules::CardFactsBoardContext> sharedBoardContext;
        bool sharedBoardContextHasCounts = false;
    };

    struct OffBoardStaticRef
    {
        Server_Player *player = nullptr;
        const Server_Card *card = nullptr;
        const rules::CardFace *printedFace = nullptr;
        QString zoneWord;
    };

    struct CachedCombatKeywords
    {
        QStringList keywords;
        bool unknown = false;
        bool unscopedUnknown = false;
        QStringList uncertain; ///< the keywords `unknown` is about
    };

    struct BoardViewKey
    {
        const Server_Player *controller = nullptr;
        const Server_Card *source = nullptr;
        bool typesMutable = false;
        int walkFlags = 0;

        bool operator==(const BoardViewKey &other) const = default;
    };

    Server_Game *game = nullptr;
    const rules::CardScriptLibrary *library = nullptr;
    quint64 generation = 0;

    std::optional<QList<Server_Player *>> players;
    QHash<const Server_Card *, const rules::CardFace *> printedFaces;
    QHash<const Server_Card *, FaceChoice> defaultFaceChoices;
    std::optional<QList<EffectStaticSource>> effectStatics;
    std::optional<bool> typesMutable;
    std::optional<bool> hasKeywordLine;
    std::optional<bool> hasKeywordGrant;
    /// Some `Event$ ProduceMana` line on the board may change the type of mana a permanent makes (CR 106.7).
    std::optional<bool> manaTypeReplaced;
    /// Some static or effect on the board is a `Goad$` line, or may grant one: `IsGoaded` is read only then.
    std::optional<bool> anyGoadStatic;

    bool staticIndexBuilt = false;
    QList<StaticCardRef> cardsWithStatics;
    QList<StaticCardRef> typeGrantCards;
    QList<StaticCardRef> colorStaticCards;
    QList<StaticCardRef> nameStaticCards; ///< Permanents with a `SetName$` line
    QList<StaticCardRef> cantTargetCards;
    QList<StaticCardRef> etbOtherCounterCards;
    QList<OffBoardStaticRef> offBoardStaticCards;
    bool anyRemoveAllAbilities = false;
    /// Some static or effect has `RemoveKeyword$`, or grants (or may grant) a static that has it.
    bool anyRemoveKeyword = false;
    /// witherDamageActive()'s answer, kept: it reads every permanent and is asked once per card.
    std::optional<bool> witherDamage;
    /// The permanents with a static line in their text box, in board order: a cast restriction can only be on one of
    /// these, and is looked for once per card.
    std::optional<QList<QPair<Server_Player *, const Server_Card *>>> textStaticHolders;
    /// What in play adds to or changes the mana of a tap, collected once: every mana source asks for it, for
    /// each colour it can make. Read and written by tapModifierLines() (server_mana.cpp), outside any walk only.
    std::shared_ptr<const TapModifierLines> tapModifiers;
    /// The mana abilities granted to each card: its mana summary asks for them several times. Read and written
    /// by grantedManaOf(), outside any walk only.
    WalkCache<GrantedManaSet> grantedMana;
    bool anyStaticGrantor = false;
    /// Some permanent's static has `AddReplacementEffect$`: granted replacement lines exist to read.
    bool anyReplacementGrantor = false;
    bool anyColorEffectOrBuff = false;
    bool anyTriggerGrant = false;
    bool anyGainedAbilities = false;
    /// Something on the board can change which activated or mana abilities a card has
    /// (rules::changesAbilityFacts, or an Animate's); RemoveAllAbilities$ is anyRemoveAllAbilities.
    bool anyAbilityChange = false;

    bool replacementIndexBuilt = false;
    QList<ReplacementRef> cardsWithReplacements;
    int replacementEventsMask = 0;

    // Every per-card facts answer is keyed by factsKey(): the walk state (a keyword walk's printed keywords, a
    // type walk's printed types...) is part of the key, not a map of its own.
    WalkCache<AbilityLoss> abilityLosses;
    WalkCache<QList<TypeGrantStep>> typeGrants;
    /// A board and the WalkReads::bits() of building it, so that finding it counts as the same looks.
    struct ReadBoard
    {
        std::shared_ptr<const rules::BoardView> board;
        int walkRead = 0;
    };
    QHash<BoardViewKey, ReadBoard> boardViews;
    /// Boards read under a RefCardsScope, where boardViews keeps none (factsWalkFlags() is -1): a static's gate
    /// read for every card a resolve judges would otherwise build the whole board each time. Keyed as boardViews, by
    /// the walk state beside the resolve's objects; each names the RefCardsScope it was read in and is served only
    /// there.
    struct RefScopedBoard
    {
        RefScopeKey refKey{};
        std::shared_ptr<const rules::BoardView> board;
        int walkRead = 0;
    };
    QHash<BoardViewKey, RefScopedBoard> refBoards;
    WalkCache<GrantedKeywords> grantedKeywords;
    WalkCache<CachedCombatKeywords> combatKeywords;
    WalkCache<rules::CardFacts> sourceFactsNoHost;
    /// Base facts with every keyword, and with printed keywords only (a read that needs none, or a keyword walk).
    WalkCache<rules::CardFacts> baseFactsFullKw;
    WalkCache<rules::CardFacts> baseFactsPrintedKw;
    std::shared_ptr<const void> parsedRemovers;
    std::shared_ptr<const void> parsedKeywordGrants;
    std::shared_ptr<const void> parsedAbilityChanges;
    /// Every static one permanent grants another, per factsWalkFlags() (the walk state the grantors'
    /// selectors were judged in). The list doesn't depend on the card a ContinuousWalk is about.
    QHash<int, std::shared_ptr<const void>> grantedStatics;
    WalkCache<rules::AbilityFacts> abilityFacts;
    QHash<QPair<const rules::CardFace *, bool>, QString> ptFaceUntrusted;

    /// ControllerControls: the permanents each player controls by printed type word, from one board pass. Built
    /// only while no type-changing static exists, so a type count is never a guess.
    QHash<const Server_Player *, QHash<QString, int>> printedTypeCounts;
    QSet<const Server_Player *> printedTypeCountsBuilt;

    bool globalNamesBuilt = false;
    rules::CardFacts::NameRef graveyardNames;
    rules::CardFacts::NameRef battlefieldNames;
    rules::CardFacts::NameRef nonTokenNames;
    QHash<const Server_Player *, PlayerNameCache> playerNames;
};

inline size_t qHash(const BoardEvalCache::BoardViewKey &key, size_t seed = 0) noexcept
{
    return qHashMulti(seed, key.controller, key.source, key.typesMutable, key.walkFlags);
}

/// What greatestPower takes from its board (the power extremes and the board summary), read under one
/// RefCardsScope. @c refKey names that scope (its serial) and the sizes of its memory lists when it was read: a list
/// that grew since is a different read.
struct RefScopedExtremes
{
    RefScopeKey refKey{};
    bool filled = false;
    rules::PowerExtremes powerExtremes;
    rules::BoardSummary boardSummary;
    rules::detail::ColdPtr<rules::BoardReadFacts> boardRead;
};

class BoardEvalScope
{
public:
    /// UnscopedRead is the short fallback one card read opens when its caller did not open a scope.
    enum class Origin
    {
        Explicit,
        UnscopedRead,
    };

    BoardEvalScope(Server_Game *game, const rules::CardScriptLibrary &library, Origin origin = Origin::Explicit);
    ~BoardEvalScope();

    BoardEvalScope(const BoardEvalScope &) = delete;
    BoardEvalScope &operator=(const BoardEvalScope &) = delete;

private:
    friend bool evalScopeOpen(Server_Game *game, const rules::CardScriptLibrary &library);
    friend std::shared_ptr<const rules::BoardView> *
    uncachedExtremesBoard(Server_Game *game, const rules::CardScriptLibrary &library, int walkFlags);
    friend void invalidateActiveEvalCache(Server_Game *game);
    friend RefScopedExtremes *
    refScopedExtremes(Server_Game *game, const rules::CardScriptLibrary &library, int walkFlags);
    friend BoardEvalCache *scopeStaticIndex(Server_Game *game, const rules::CardScriptLibrary &library);

    std::optional<BoardEvalCache> storage;
    BoardEvalCache *prev = nullptr;
    bool explicitScope = false;
    // Kept whether or not the cache is on, so what a read does inside a scope doesn't depend on it.
    Server_Game *scopeGame = nullptr;
    const rules::CardScriptLibrary *scopeLibrary = nullptr;
    BoardEvalScope *prevOpen = nullptr;
    // greatestPower's boards for this scope when the cache is off, by walk state as the BoardView cache keys
    // them, so each facts build doesn't read the whole board again. Dropped with the cache by
    // invalidateActiveEvalCache.
    // A nested scope for the same game and library shares its outer scope's boards, as it shares its cache.
    QHash<int, std::shared_ptr<const rules::BoardView>> extremesBoards;
    // The same two reads of greatestPower's board under a RefCardsScope, cache on or off, by walk state beside
    // the resolve's objects. Each entry names the RefCardsScope it was read in, so it is never served outside it.
    QHash<int, RefScopedExtremes> refExtremes;
    // The board's static index when the cache is off (only the index: no per-card answer is kept in it), so a
    // read that chooses by what the board holds chooses the same way with the cache on or off.
    std::optional<BoardEvalCache> uncachedIndex;
    BoardEvalScope *boardsOwner = nullptr;
};

BoardEvalCache *activeEvalCache(Server_Game *game);
/// The open scope's slot for greatestPower's reads under a RefCardsScope in walk state @p walkFlags
/// (factsWalkFlagsBesideResolveObjects()), with the cache on or off; nullptr when no scope for @p game and @p library
/// is open. The BoardView cache keeps no board there (factsWalkFlags() is -1), so without this every facts build would
/// read the whole board again. The caller checks refKey. Dropped by invalidateActiveEvalCache.
RefScopedExtremes *refScopedExtremes(Server_Game *game, const rules::CardScriptLibrary &library, int walkFlags);
/// True inside a BoardEvalScope for @p game and @p library, also when the cache is turned off (the scope then keeps
/// nothing). A choice of what to read (not just whether to keep it) asks this, never activeEvalCache: cached and
/// uncached reads must give the same facts.
bool evalScopeOpen(Server_Game *game, const rules::CardScriptLibrary &library);
/// The open scope's static board index (ensureStaticIndex has run on it), from the cache when it is on and from
/// the scope itself when it is off; nullptr when no scope for @p game and @p library is open. Read only its index
/// fields: with the cache off it keeps no per-card answers. Dropped by invalidateActiveEvalCache.
BoardEvalCache *scopeStaticIndex(Server_Game *game, const rules::CardScriptLibrary &library);
/// The open scope's slot for greatestPower's board read in walk state @p walkFlags (factsWalkFlags(), >= 0) when the
/// cache is off; nullptr when the cache is on (the BoardView cache keeps it then) or no scope for @p game and
/// @p library is open.
std::shared_ptr<const rules::BoardView> *
uncachedExtremesBoard(Server_Game *game, const rules::CardScriptLibrary &library, int walkFlags);
BoardEvalCache *activeEvalCache(Server_Game *game, const rules::CardScriptLibrary &library);
BoardEvalCache *activeEvalCache(const rules::CardScriptLibrary &library, const Server_Card *card);
void ensureStaticIndex(BoardEvalCache &cache);
/// Separate pass from ensureStaticIndex (which skips faces with no `S:` line): indexes every face-up or face-down
/// battlefield card, command-zone card and effect source carrying a non-Inert replacement line. Only ever too broad.
void ensureReplacementIndex(BoardEvalCache &cache);
void invalidateActiveEvalCache(Server_Game *game);
void setEvalCacheEnabledForTest(bool enabled);
bool isEvalCacheEnabled();
/// How many times this thread built the static board index. For tests.
quint64 boardIndexBuiltCount();
/// How many of those builds ran with no explicit BoardEvalScope around the read (a per-card fallback scope). For tests.
quint64 unscopedBoardIndexBuiltCount();

} // namespace serverrules

#endif
