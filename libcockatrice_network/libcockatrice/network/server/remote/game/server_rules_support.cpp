#include "server_rules_support.h"

#include "../server.h"
#include "../server_room.h"
#include "copy_origin.h"
#include "effect_support_card_snapshot.h"
#include "server_arrow.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_cast_preview.h"
#include "server_combat.h"
#include "server_combat_restrictions.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_player.h"
#include "server_text_box_swap.h"
#include "server_trigger_offers.h"

#include <QHash>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/rules/ability_change.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/goad_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/rules_support_link_spec.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/refusal_reason.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/scoped_value.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_self_state.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>
#include <map>
#include <unordered_map>

namespace serverrules
{

bool exists(const Server_Card *card)
{
    return card && !card->getPhasedOut();
}

bool onBattlefield(const Server_Card *card)
{
    return exists(card) && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
}

CardPublicIdentity publicIdentityOf(const Server_Card *card, bool forceFaceDown)
{
    CardPublicIdentity out;
    if (!card) {
        return out;
    }
    out.faceDown = card->getFaceDown() || forceFaceDown;
    out.nameless = out.faceDown;
    if (out.faceDown) {
        return out;
    }
    out.name = card->getName();
    out.activeFace = CastPreviewOverlay::activeFaceOf(card);
    out.providerId = card->getProviderId();
    return out;
}

void applyPublicIdentity(TriggerEvent &event, const Server_Card *card, bool forceFaceDown)
{
    const CardPublicIdentity id = publicIdentityOf(card, forceFaceDown);
    event.name = id.name;
    event.activeFace = id.activeFace;
    event.providerId = id.providerId;
    event.faceDown = id.faceDown;
    if (id.nameless) {
        event.facts.nameless = true;
        event.facts.nameKnown = false;
        event.facts.name.clear();
    }
}

void applyPublicIdentity(ZoneBatchCard &entry, const Server_Card *card, bool forceFaceDown)
{
    const CardPublicIdentity id = publicIdentityOf(card, forceFaceDown);
    entry.name = id.name;
    entry.activeFace = id.activeFace;
    entry.providerId = id.providerId;
    entry.faceDown = id.faceDown;
    entry.nameless = id.nameless;
}

void fillNameRefFromFacts(const rules::CardFacts &src, rules::CardFacts::NameRef &out)
{
    out.known = src.nameless || src.nameKnown;
    // SharesCMCWith reads the same reference set's mana values; each ref is filled once per facts build.
    out.manaValues.known = src.cmcKnown;
    if (src.cmcKnown && !out.manaValues.values.contains(src.cmc)) {
        out.manaValues.values.append(src.cmc);
    }
    if (!src.nameKnown) {
        return;
    }
    if (!out.names.contains(src.name)) {
        out.names.append(src.name);
    }
    if (src.nameBothHalves && src.name.contains(QLatin1String(" // "))) {
        for (const QString &t : rules::splitTrimmed(src.name, QStringLiteral(" // "), Qt::KeepEmptyParts)) {
            if (!t.isEmpty() && !out.names.contains(t)) {
                out.names.append(t);
            }
        }
    }
}

QString affectedZoneWordOf(const QString &zoneName)
{
    return rules::forgeWordOf(zoneName); // a sideboard and anything else no Continuous line names is empty
}

QList<Server_Card *> permanentsOf(const Server_Player *player)
{
    QList<Server_Card *> out;
    for (Server_Card *card : tableCardsOf(player)) {
        if (exists(card)) {
            out.append(card);
        }
    }
    return out;
}

QList<Permanent> permanentsInPlay(Server_Game *game, Scan scan)
{
    QList<Permanent> out;
    if (!game) {
        return out;
    }
    for (Server_Player *player : livePlayers(game)) {
        const QList<Server_Card *> cards = scan == Scan::Existing ? permanentsOf(player) : tableCardsOf(player);
        for (Server_Card *card : cards) {
            out.append({player, card});
        }
    }
    return out;
}

namespace
{
/// Set while a `SetName$` line's Affected$ is matched, as building those facts reads names again.
thread_local bool matchingNameStatic = false;

/// The latest `SetName$` static (CR 613.7: by its source's timestamp) that reaches the permanent @p card.
void readNameStatics(const rules::CardScriptLibrary &library,
                     Server_Game *game,
                     const Server_Card *card,
                     std::optional<QString> &latest,
                     quint64 &latestTimestamp)
{
    if (matchingNameStatic) {
        return;
    }
    const auto read = [&](const Server_Player *owner, const Server_Card *source, const rules::CardFace &face) {
        for (const rules::ScriptAbility &ability : liveStaticsOf(source, face)) {
            const rules::NameStatic line = rules::cachedNameStatic(face, ability);
            if (!line.supported) {
                continue;
            }
            const bool reaches =
                line.affectedDefined == QLatin1String("Self") ? source == card : source->getParentCard() == card;
            if (!reaches || source->getTimestamp() < latestTimestamp) {
                continue;
            }
            if (line.chosenName && source->getChosenName().isEmpty()) {
                continue; // nothing chosen yet: it keeps its name
            }
            if (line.hasAffected) {
                const rules::Match match = [&] {
                    const rules::ScopedValue<bool> naming(matchingNameStatic, true);
                    const rules::CardFacts facts = factsOf(library, card, card->getZone()->getPlayer() == owner,
                                                           source == card, source->getParentCard() == card, source);
                    return line.affected.matches(facts);
                }();
                if (match != rules::Match::Yes) {
                    continue;
                }
            }
            latest = line.chosenName ? source->getChosenName() : line.name;
            latestTimestamp = source->getTimestamp();
        }
    };
    if (BoardEvalCache *cache = activeEvalCache(game, library)) {
        ensureStaticIndex(*cache);
        for (const BoardEvalCache::StaticCardRef &ref : cache->nameStaticCards) {
            read(ref.player, ref.card, *ref.printedFace);
        }
        return;
    }
    for (const Server_Player *player : livePlayers(game)) {
        for (const Server_Card *source : permanentsOf(player)) {
            if (source->getFaceDown()) {
                continue;
            }
            if (const rules::CardFace *face = printedFaceOf(library, source)) {
                read(player, source, *face);
            }
        }
    }
}
} // namespace

QString nameInEffect(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card || card->getFaceDown()) {
        return {}; // CR 708.2: a face-down card has no name, so no effect gives it one either
    }
    const Server_CardZone *zone = card->getZone();
    Server_AbstractPlayer *player = zone ? zone->getPlayer() : nullptr;
    Server_Game *game = player ? player->getGame() : nullptr;
    // Only a permanent on a battlefield has the name an Animate gives it: the buff names it by (player, card id) there.
    if (game && zone->getName() == QLatin1String(ZoneNames::TABLE)) {
        const int playerId = player->getPlayerId();
        std::optional<QString> latest;
        quint64 latestTimestamp = 0;
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.targetPlayerId != playerId || buff.targetCardId != card->getId() || buff.newName.isEmpty()) {
                continue;
            }
            // CR 613.7: the latest name-setting effect wins.
            if (!latest || (buff.timestamp == 0 ? latestTimestamp == 0 : buff.timestamp >= latestTimestamp)) {
                latest = buff.newName;
                latestTimestamp = buff.timestamp;
            }
        }
        readNameStatics(library, game, card, latest, latestTimestamp);
        if (latest) {
            return *latest;
        }
    }
    // A copy exception (CR 707.9b) keeps its stated name; a copy with none stays unnamed here, as its name is not
    // tracked (getName() is the script key, not the copied name).
    return card->getCopyMods().newName;
}

QList<Server_Card *> tableCardsOf(const Server_Player *player)
{
    const Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
    return table ? table->getCards() : QList<Server_Card *>();
}

QStringList effectiveEnchantKeywords(const Server_Game *game,
                                     const Server_Card *aura,
                                     const rules::CardFace *face,
                                     const QStringList &planned)
{
    QStringList removed;
    QStringList added;
    if (game && aura && aura->getZone() && aura->getZone()->getPlayer()) {
        const int holderId = aura->getZone()->getPlayer()->getPlayerId();
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.targetPlayerId == holderId && buff.targetCardId == aura->getId()) {
                removed += buff.removeEnchantKeywords;
                added += buff.enchantKeywords;
            }
        }
    }
    for (const QString &entry : planned) {
        if (entry.startsWith(QLatin1Char('-'))) {
            removed.append(entry.mid(1));
        } else {
            added.append(entry);
        }
    }
    QStringList out;
    if (face) {
        for (const QString &keyword : face->keywords) {
            rules::AttachSpec::Enchant enchant;
            if (rules::AttachSpec::parseEnchant(keyword, enchant) && !removed.contains(keyword.trimmed())) {
                out.append(keyword);
            }
        }
    }
    return out + added;
}

QList<Server_Player *> livePlayers(Server_Game *game)
{
    if (BoardEvalCache *cache = activeEvalCache(game)) {
        if (!cache->players) {
            QList<Server_Player *> players;
            for (Server_AbstractPlayer *p : game->getPlayers()) {
                auto *player = dynamic_cast<Server_Player *>(p);
                if (player && !player->getConceded()) {
                    players.append(player);
                }
            }
            cache->players = std::move(players);
        }
        return *cache->players;
    }
    QList<Server_Player *> players;
    for (Server_AbstractPlayer *p : game->getPlayers()) {
        auto *player = dynamic_cast<Server_Player *>(p);
        if (player && !player->getConceded()) {
            players.append(player);
        }
    }
    return players;
}

QList<Server_Player *> livePlayers(const Server_Game *game)
{
    QList<Server_Player *> players;
    for (Server_AbstractPlayer *p : game->getPlayers()) {
        auto *player = dynamic_cast<Server_Player *>(p);
        if (player && !player->getConceded()) {
            players.append(player);
        }
    }
    return players;
}

bool hasMostLife(const Server_Game *game, const Server_Player *player)
{
    for (const Server_Player *other : livePlayers(game)) {
        if (other != player && other->getLifeTotal() > player->getLifeTotal()) {
            return false;
        }
    }
    return true;
}

QList<Server_Player *> liveOpponents(Server_Game *game, const Server_Player *player)
{
    QList<Server_Player *> found;
    for (Server_Player *p : livePlayers(game)) {
        if (p != player) {
            found.append(p);
        }
    }
    return found;
}

namespace
{
// The Ring emblem is a token with no Forge script of its own, so its face is built in. Its statics are
// the level 2-4 AddTrigger grants, read in this order; the SVars hold the level triggers and their chains, which the
// server resolves by the Ring's name like a granted trigger of any other card.
const char *const kRingScriptText =
    "Name:The Ring\n"
    "Types:Emblem\n"
    "S:Mode$ Continuous | Affected$ Creature.IsRingbearer | AddTrigger$ RingBearerAttacks\n"
    "SVar:RingBearerAttacks:Mode$ Attacks | ValidCard$ Card.Self | Execute$ RingLoot | TriggerDescription$ Whenever "
    "your Ring-bearer attacks, draw a card, then discard a card.\n"
    "SVar:RingLoot:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ RingDiscard\n"
    "SVar:RingDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ 1\n"
    "S:Mode$ Continuous | Affected$ Creature.IsRingbearer | AddTrigger$ RingBearerBlocked\n"
    "SVar:RingBearerBlocked:Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | Execute$ RingSacBlocker | "
    "TriggerDescription$ Whenever your Ring-bearer becomes blocked by a creature, that creature's controller "
    "sacrifices it.\n"
    "SVar:RingSacBlocker:DB$ Sacrifice | Defined$ TriggeredBlocker | SacValid$ Card\n"
    "S:Mode$ Continuous | Affected$ Creature.IsRingbearer | AddTrigger$ RingBearerDamage\n"
    "SVar:RingBearerDamage:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
    "Execute$ RingDrain | TriggerDescription$ Whenever your Ring-bearer deals combat damage to a player, each "
    "opponent loses 3 life.\n"
    "SVar:RingDrain:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 3\n";

enum RingLine
{
    RingLineLevel2 = 0,
    RingLineLevel3,
    RingLineLevel4
};

/// The Ring emblem's built-in script, made once.
const std::shared_ptr<const rules::CardScript> &ringEmblemScript()
{
    static const std::shared_ptr<const rules::CardScript> script =
        std::make_shared<const rules::CardScript>(rules::CardScript::parse(QString::fromLatin1(kRingScriptText)));
    return script;
}
} // namespace

const rules::CardFace &ringEmblemFace()
{
    return ringEmblemScript()->faces[0];
}

QList<const rules::ScriptAbility *> ringGrantLines(int level)
{
    QList<const rules::ScriptAbility *> lines;
    const rules::CardFace &face = ringEmblemFace();
    if (level >= 2) {
        lines.append(&face.statics[RingLineLevel2]);
    }
    if (level >= 3) {
        lines.append(&face.statics[RingLineLevel3]);
    }
    if (level >= 4) {
        lines.append(&face.statics[RingLineLevel4]);
    }
    return lines;
}

Server_Card *ringEmblemOf(const Server_Player *player)
{
    const Server_CardZone *command = player ? player->getZones().value(ZoneNames::COMMAND) : nullptr;
    for (Server_Card *card : command ? command->getCards() : QList<Server_Card *>()) {
        if (card && card->getName() == QLatin1String("The Ring") && card->getTokenScript().isEmpty()) {
            return card;
        }
    }
    return nullptr;
}

int ringLevelOf(const Server_Player *player)
{
    Server_Card *ring = ringEmblemOf(player);
    const int id = ring ? ring->counterIdForType(QStringLiteral("level")) : -1;
    return id >= 0 ? ring->getCounter(id) : 0;
}

namespace
{

/// A face built from another (prototype, granted ability, text box stripped), with a copy of the face it was built
/// from, which tells an edited face or another one at a reused address apart.
struct DerivedFace
{
    rules::CardFace source;
    rules::CardFace out;
};

/// The face with exchanged text boxes, with copies of both faces it was built from.
struct ExchangedFace
{
    rules::CardFace own;
    rules::CardFace received;
    rules::CardFace out;
};

/// The faces built from one library's faces. Their keys are that library's faces (or faces built from them), which
/// live as long as the library, so an entry is only dropped with the whole store. Callers keep the pointers this hands
/// out (a text box swap keeps one for the rest of the game), and a game never outlives its library.
struct DerivedFaceStore
{
    std::map<std::pair<const rules::CardFace *, QString>, DerivedFace> granted;
    /// Several per address: a face whose contents differ is another entry, not a replacement.
    std::unordered_multimap<const rules::CardFace *, DerivedFace> prototype;
    std::unordered_map<const rules::CardFace *, DerivedFace> stripped;
    std::map<std::pair<const rules::CardFace *, const rules::CardFace *>, ExchangedFace> exchanged;

    [[nodiscard]] std::size_t size() const
    {
        return granted.size() + prototype.size() + stripped.size() + exchanged.size();
    }
};

struct LibraryFaces
{
    std::weak_ptr<const void> lifetime;
    std::unique_ptr<DerivedFaceStore> store;
};

/// One store per library this thread has read, dropped once its library is gone: before, these faces were
/// kept in function-level thread_local maps for the life of the thread, whatever library they came from.
thread_local std::vector<LibraryFaces> t_derivedFaces;

void dropDeadLibraryFaces()
{
    std::erase_if(t_derivedFaces, [](const LibraryFaces &entry) { return entry.lifetime.expired(); });
}

DerivedFaceStore &derivedFacesOf(const rules::CardScriptLibrary &library)
{
    dropDeadLibraryFaces();
    const std::shared_ptr<const void> alive = library.lifetime().lock();
    for (LibraryFaces &entry : t_derivedFaces) {
        if (entry.lifetime.lock() == alive) {
            return *entry.store;
        }
    }
    t_derivedFaces.push_back({alive, std::make_unique<DerivedFaceStore>()});
    return *t_derivedFaces.back().store;
}

/// Drops the entries of @p map whose source script is gone, once the map has doubled since the last sweep. A caller
/// still holding the derived script keeps it alive through its own shared pointer.
template <typename Map, typename Dead> void sweepDeadSources(Map &map, std::size_t &nextSweep, Dead dead)
{
    constexpr std::size_t kFirstSweep = 64;
    if (map.size() < std::max(nextSweep, kFirstSweep)) {
        return;
    }
    std::erase_if(map, [&dead](const auto &entry) { return dead(entry.second); });
    nextSweep = map.size() * 2;
}

} // namespace

std::size_t derivedFaceCountForTest()
{
    dropDeadLibraryFaces();
    std::size_t count = 0;
    for (const LibraryFaces &entry : t_derivedFaces) {
        count += entry.store->size();
    }
    return count;
}

/// CR 702.103b: a card cast for its bestow cost is an Aura spell with enchant creature, and stays an
/// Aura while attached (702.103c). Its face is the printed one with Aura for Creature and `Enchant:Creature` added,
/// kept per script so the pointer stays valid. @p choice unchanged when the card isn't bestowed or has no such face.
FaceChoice bestowedFaceOf(const FaceChoice &choice, const Server_Card *card)
{
    if (!choice || CastPreviewOverlay::castModeOf(card) != CastMode::Bestow) {
        return choice;
    }
    const Server_CardZone *zone = card->getZone();
    if (!zone || (zone->getName() != ZoneNames::STACK && zone->getName() != ZoneNames::TABLE)) {
        return choice;
    }
    // The entry watches its source script without keeping it: once that script is gone its address can be another
    // script's, so an entry whose source expired is built again (and swept away later).
    using Derived = std::pair<std::weak_ptr<const rules::CardScript>, std::shared_ptr<const rules::CardScript>>;
    static thread_local std::map<std::pair<const void *, int>, Derived> cache;
    static thread_local std::size_t nextSweep = 0;
    const auto key = std::make_pair(static_cast<const void *>(choice.script.get()), choice.face);
    if (const auto it = cache.find(key); it != cache.end() && !it->second.first.expired()) {
        return {it->second.second, 0};
    }
    sweepDeadSources(cache, nextSweep, [](const Derived &entry) { return entry.first.expired(); });
    rules::CardFace face = choice.script->faces[choice.face];
    QStringList types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    types.removeAll(QStringLiteral("Creature"));
    // CR 205.3m: with the Creature type go its creature types.
    types.erase(std::remove_if(types.begin(), types.end(), rules::isCreatureTypeWord), types.end());
    if (!types.contains(QStringLiteral("Aura"))) {
        types.append(QStringLiteral("Aura"));
    }
    face.types = types.join(QLatin1Char(' '));
    face.keywords.append(QStringLiteral("Enchant:Creature"));
    face.specCache.parsed.reset();
    face.specCache.support.reset();
    auto script = std::make_shared<rules::CardScript>();
    script->faces.append(face);
    return {cache.insert_or_assign(key, Derived{choice.script, std::move(script)}).first->second.second, 0};
}

FaceChoice splicedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *spell, int index)
{
    FaceChoice choice;
    if (!spell || index < 0 || index >= spell->getSplicedCardNames().size()) {
        return choice;
    }
    const auto found = library.find(spell->getSplicedCardNames().at(index));
    if (found) {
        choice.script = found.script;
        choice.face = found.face;
    }
    return choice;
}

std::shared_ptr<const rules::CardScript> fusedScriptOf(const std::shared_ptr<const rules::CardScript> &script)
{
    if (!script || !script->isSplit()) {
        return nullptr;
    }
    // The entry watches its source script without keeping it, as bestowedFaceOf's does.
    using Derived = std::pair<std::weak_ptr<const rules::CardScript>, std::shared_ptr<const rules::CardScript>>;
    static thread_local std::map<const void *, Derived> fusedCache;
    static thread_local std::size_t nextSweep = 0;
    auto it = fusedCache.find(script.get());
    if (it != fusedCache.end() && it->second.first.expired()) {
        fusedCache.erase(it);
        it = fusedCache.end();
    }
    if (it == fusedCache.end()) {
        sweepDeadSources(fusedCache, nextSweep, [](const Derived &entry) { return entry.first.expired(); });
        std::shared_ptr<const rules::CardScript> fused;
        if (const std::optional<rules::CardFace> face = rules::fusedFaceOf(*script)) {
            auto made = std::make_shared<rules::CardScript>();
            made->faces.append(*face);
            fused = std::move(made);
        }
        it = fusedCache.emplace(script.get(), Derived{script, std::move(fused)}).first;
    }
    return it->second.second;
}

FaceChoice chooseFace(const rules::CardScriptLibrary &library, const Server_Card *card, const QString &faceName)
{
    BoardEvalCache *cache = faceName.isEmpty() ? activeEvalCache(library, card) : nullptr;
    if (cache) {
        if (const auto it = cache->defaultFaceChoices.constFind(card); it != cache->defaultFaceChoices.cend()) {
            return *it;
        }
    }
    auto store = [cache, card](FaceChoice choice) {
        if (cache) {
            cache->defaultFaceChoices.insert(card, choice);
        }
        return choice;
    };

    // A merged permanent's face is built from its components, never the host's own face. A named
    // face (a modal choice) is not supported on a merged permanent: it shows the merged face only.
    if (card->isMerged() && faceName.isEmpty()) {
        return store(mergedFaceOf(library, card));
    }

    // A token made from a script ("Treasure Token") is no cardsfolder card, so its own
    // script is its only source of abilities, as in printedFace(). A dungeon room's trigger is named
    // after the dungeon, also a token script.
    if (!card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty()) {
        if (auto script = library.findToken(card->getTokenScript())) {
            // A double-faced token script (an Incubator token) shows the face it was turned to.
            return store({script, qMax(0, script->faceIndex(CastPreviewOverlay::activeFaceOf(card)))});
        }
    }
    // The Ring emblem's face is built in (it is a token with no Forge script); its level triggers resolve
    // by this face, like a granted trigger's grantor.
    if (card->getName() == QLatin1String("The Ring") && card->getTokenScript().isEmpty() &&
        card->getCopyOf().isEmpty() && card->getManualTypes().isEmpty()) {
        return store({ringEmblemScript(), 0});
    }
    const auto lookup = library.find(card->getName());
    if (!lookup) {
        return store({});
    }
    // CR 702.102: a split card with Fuse cast from hand as the whole card ("A // B") is both halves at once.
    // The names are client-supplied: only the card's own full name counts, and only from hand. A spell copy or an
    // offered token on the stack keeps the fused face (CR 707.10) and is named by its active face alone.
    if (lookup.script->isSplit()) {
        const QString whole = lookup.script->cockatriceName();
        const Server_CardZone *zone = card->getZone();
        const QString cardActiveFace = CastPreviewOverlay::activeFaceOf(card);
        const bool activeWhole = cardActiveFace.compare(whole, Qt::CaseInsensitive) == 0;
        const bool wholeNamed = faceName.compare(whole, Qt::CaseInsensitive) == 0 || activeWhole;
        const bool fromHand = zone && ((zone->getName() == ZoneNames::STACK &&
                                        (CastPreviewOverlay::castFromZoneOf(card) == QLatin1String(ZoneNames::HAND) ||
                                         (activeWhole && (card->getDestroyOnZoneChange() || card->isOfferedTrigger() ||
                                                          card->isOfferedAbility())))) ||
                                       (zone->getName() == ZoneNames::HAND && (!faceName.isEmpty() || activeWhole)));
        if (wholeNamed && fromHand) {
            if (const auto fused = fusedScriptOf(lookup.script)) {
                return store({fused, 0});
            }
        }
    }
    // The names are client-supplied: only one that is a face of this very script counts.
    for (const QString &name : {faceName, CastPreviewOverlay::activeFaceOf(card)}) {
        if (!name.isEmpty()) {
            if (const int index = lookup.script->faceIndex(name); index >= 0) {
                // A land is played, never cast: on the stack a land face is a stale or wrong face, so the spell is
                // the card's front face (a modal card's land back must not make the spell resolve as a permanent).
                const Server_CardZone *zone = card->getZone();
                if (zone && zone->getName() == ZoneNames::STACK &&
                    lookup.script->faces[index].types.split(' ').contains("Land") && lookup.script->faces.size() > 1) {
                    continue;
                }
                return store(bestowedFaceOf({lookup.script, index}, card));
            }
        }
    }
    return store(bestowedFaceOf({lookup.script, lookup.face}, card));
}

FaceChoice mergedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *host, QString *reason)
{
    if (!host || !host->isMerged()) {
        return {};
    }
    QList<const rules::CardFace *> faces;
    QList<std::shared_ptr<const rules::CardScript>> sources;
    QString key;
    for (int i = 0; i <= host->getMergedCards().size(); ++i) {
        const Server_Card *component = host->mergedComponent(i);
        if (!component) {
            return {};
        }
        const auto lookup = library.find(component->getName());
        if (!lookup) {
            if (reason) {
                *reason = QStringLiteral("%1 has no script").arg(component->getName());
            }
            return {};
        }
        faces.append(&lookup.script->faces[lookup.face]);
        sources.append(lookup.script);
        // The script's address tells two libraries (or a reloaded one) apart. The entry watches the scripts without
        // keeping them: a hit needs every one of them still alive, so a script at a freed one's address is never
        // shown with the old face.
        key += QString::number(quintptr(lookup.script.get()), 16) + QLatin1Char(':') + QString::number(lookup.face) +
               QLatin1Char('|');
    }
    const int top = qBound(0, host->getMergedTop(), int(faces.size()) - 1);
    key += QString::number(top);

    // Callers keep the returned script (a FaceChoice holds it), so dropping an entry whose sources are gone is safe.
    struct Entry
    {
        QList<std::weak_ptr<const rules::CardScript>> sources;
        std::shared_ptr<const rules::CardScript> merged;
    };
    const auto anySourceGone = [](const Entry &entry) {
        return std::any_of(entry.sources.cbegin(), entry.sources.cend(),
                           [](const std::weak_ptr<const rules::CardScript> &source) { return source.expired(); });
    };
    static thread_local std::map<QString, Entry> cache;
    static thread_local std::size_t nextSweep = 0;
    if (const auto it = cache.find(key); it != cache.end() && !anySourceGone(it->second)) {
        return {it->second.merged, 0};
    }
    sweepDeadSources(cache, nextSweep, anySourceGone);

    rules::CardFace merged = *faces[top];
    merged.keywords.clear();
    merged.abilities.clear();
    merged.triggers.clear();
    merged.statics.clear();
    merged.replacements.clear();
    merged.svars.clear();
    merged.unknownKeys.clear();
    for (const rules::CardFace *face : faces) {
        for (const QString &keyword : face->keywords) {
            if (!merged.keywords.contains(keyword)) {
                merged.keywords.append(keyword);
            }
        }
        // Repeated triggers and abilities stay: both components' lines happen.
        merged.abilities.append(face->abilities);
        merged.triggers.append(face->triggers);
        merged.statics.append(face->statics);
        merged.replacements.append(face->replacements);
        for (auto it = face->svars.cbegin(); it != face->svars.cend(); ++it) {
            const auto found = merged.svars.constFind(it.key());
            if (found != merged.svars.constEnd() && *found != it.value()) {
                if (reason) {
                    *reason = QStringLiteral("both use SVar %1 for different values").arg(it.key());
                }
                return {};
            }
            merged.svars.insert(it.key(), it.value());
        }
        merged.unknownKeys.append(face->unknownKeys);
    }
    merged.specCache.parsed.reset();
    merged.specCache.support.reset();

    auto script = std::make_shared<rules::CardScript>();
    script->faces.append(merged);
    QList<std::weak_ptr<const rules::CardScript>> watched;
    for (const std::shared_ptr<const rules::CardScript> &source : std::as_const(sources)) {
        watched.append(source);
    }
    return {cache.insert_or_assign(key, Entry{std::move(watched), std::move(script)}).first->second.merged, 0};
}

static bool mutateLeavingFlag = true; // CR 730.3: Server_AbstractPlayer::processMoveCard splits the components

bool mutateLeavingSupported()
{
    return mutateLeavingFlag;
}

void setMutateLeavingSupportedForTest(bool supported)
{
    mutateLeavingFlag = supported;
}

QString mergeBlock(const rules::CardScriptLibrary &library, const Server_Card *host, const Server_Card *spell)
{
    if (!host || !spell) {
        return QStringLiteral("no card");
    }
    if (host == spell) {
        return QStringLiteral("the same card");
    }
    for (const Server_Card *merged : host->getMergedCards()) {
        if (merged == spell) {
            return QStringLiteral("the same card");
        }
    }
    if (host->getDestroyOnZoneChange()) {
        return QStringLiteral("a token can't be mutated");
    }
    if (!host->getCopyOf().isEmpty()) {
        return QStringLiteral("a copy can't be mutated");
    }
    if (host->getFaceDown()) {
        return QStringLiteral("a face-down permanent can't be mutated");
    }
    if (!host->getActiveFace().isEmpty()) {
        return QStringLiteral("a permanent showing another face can't be mutated");
    }
    if (!spell->getCopyOf().isEmpty()) {
        return QStringLiteral("a copied spell can't mutate");
    }
    if (spell->isMerged() || spell->getDestroyOnZoneChange()) {
        return QStringLiteral("a merged or token card can't be the mutating card");
    }
    if (!CastPreviewOverlay::activeFaceOf(spell).isEmpty()) {
        return QStringLiteral("a card showing another face can't mutate");
    }
    const auto spellLookup = library.find(spell->getName());
    if (!spellLookup) {
        return QStringLiteral("%1 has no script").arg(spell->getName());
    }
    if (spellLookup.script->alternateMode == QLatin1String("DoubleFaced")) {
        return QStringLiteral("a transforming card can't mutate");
    }
    // Two components with one name would share every count kept by line index.
    for (int i = 0; i <= host->getMergedCards().size(); ++i) {
        const Server_Card *component = host->mergedComponent(i);
        if (component && library.realName(component->getName()) == library.realName(spell->getName())) {
            return QStringLiteral("two cards of the same name can't be merged");
        }
    }
    const FaceChoice hostFace = chooseFace(library, host);
    if (!hostFace) {
        QString reason;
        mergedFaceOf(library, host, &reason);
        return reason.isEmpty() ? QStringLiteral("the host has no face") : reason;
    }
    const rules::CardFace &hostPrinted = hostFace.script->faces[hostFace.face];
    const rules::CardFace &spellPrinted = spellLookup.script->faces[spellLookup.face];
    for (auto it = spellPrinted.svars.cbegin(); it != spellPrinted.svars.cend(); ++it) {
        const auto found = hostPrinted.svars.constFind(it.key());
        if (found != hostPrinted.svars.constEnd() && *found != it.value()) {
            return QStringLiteral("both use SVar %1 for different values").arg(it.key());
        }
    }
    return {};
}

bool mergeCardInto(Server_Game *game,
                   const rules::CardScriptLibrary &library,
                   Server_Card *host,
                   Server_Card *spell,
                   bool over,
                   QString *reason)
{
    const QString why = mergeBlock(library, host, spell);
    if (!why.isEmpty()) {
        if (reason) {
            *reason = why;
        }
        return false;
    }
    if (Server_CardZone *zone = spell->getZone()) {
        zone->removeCard(spell);
    }
    spell->resetState();
    host->appendMergedCard(spell);
    if (over) {
        host->setMergedTop(host->getMergedCards().size());
    }
    QStringList names;
    names.append(host->getName());
    for (const Server_Card *component : host->getMergedCards()) {
        names.append(component->getName());
    }
    const QString topName = names.value(host->getMergedTop());
    QStringList under;
    for (int i = 0; i < names.size(); ++i) {
        if (i != host->getMergedTop()) {
            under.append(names[i]);
        }
    }
    host->setAnnotation(QStringLiteral("Mutated: %1 over %2").arg(topName, under.join(QStringLiteral(", "))));
    if (game) {
        game->noteCardEvent(rules::TriggerSpec::Event::Mutates, host);
        invalidateActiveEvalCache(game);
    }
    return true;
}

namespace
{

/// The owner of @p card for `sharesOwnerWith TriggeredCard`: its zone's player when it sits in an owner's
/// zone (graveyard, hand, library, exile), the recorded owner on the battlefield; -1 when neither is read.
int ownerIdOfCard(const Server_Card *card)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return -1;
    }
    const Server_CardZone *zone = card->getZone();
    if (zone->getName() == QLatin1String(ZoneNames::TABLE)) {
        return card->getOwnerPlayerId();
    }
    if (zone->getName() == QLatin1String(ZoneNames::STACK)) {
        return -1;
    }
    return zone->getPlayer()->getPlayerId();
}

/// Whether @p kept, a copy of a face, is still what @p now says. A cache keyed by a face's address asks this on a hit,
/// as another face may be at that address by now, or the face may have been edited. Every field counts
/// (rules::sameFaceContent), `SPECIALIZE:` included.
bool sameFace(const rules::CardFace &kept, const rules::CardFace &now)
{
    return rules::sameFaceContent(kept, now);
}

/// GainThisAbility$: @p copied with the host's activated ability line added ("except it has this ability"). One face
/// per (copied face, line), kept so the pointer stays valid like the library's own faces. The key is the library
/// face's address; sameFace catches another face at the same address, and then the entry is rebuilt in place (std::map
/// nodes are stable, so the address a caller holds stays valid and now reads the fresh face).
const rules::CardFace *
withGrantedAbility(const rules::CardScriptLibrary &library, const rules::CardFace *copied, const QString &line)
{
    using Entry = DerivedFace;
    auto &cache = derivedFacesOf(library).granted;
    const auto key = std::make_pair(copied, line);
    if (const auto it = cache.find(key); it != cache.end() && sameFace(it->second.source, *copied)) {
        return &it->second.out;
    }
    // @p line holds one granted item per line: an ability (`AB$ ...`), a trigger (`T:Mode$ ...`) or an SVar
    // (`SVar:<name>:<text>`, Clone's AddSVars$ for the triggered form of GainThisAbility$).
    const QStringList items = line.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    // `Without:<svar>` (DoesntHaveThisAbility$): the copy lacks the triggers that run <svar> and the abilities that
    // chain into it. `Loyalty:<n>` (SetLoyalty$): the copy's starting loyalty.
    QStringList without;
    QString loyalty;
    for (const QString &item : items) {
        if (item.startsWith(QLatin1String("Without:"))) {
            without.append(item.mid(8).trimmed());
        } else if (item.startsWith(QLatin1String("Loyalty:"))) {
            loyalty = item.mid(8).trimmed();
        }
    }
    const auto runsRemoved = [&without](const rules::ScriptAbility &ability, const char *key) {
        return without.contains(rules::RulesSupportLinkSpec(ability).named(QLatin1String(key)).trimmed());
    };
    rules::CardFace merged = *copied;
    if (!without.isEmpty()) {
        merged.triggers.erase(std::remove_if(merged.triggers.begin(), merged.triggers.end(),
                                             [&](const rules::ScriptAbility &t) { return runsRemoved(t, "Execute"); }),
                              merged.triggers.end());
        merged.abilities.erase(
            std::remove_if(merged.abilities.begin(), merged.abilities.end(),
                           [&](const rules::ScriptAbility &a) { return runsRemoved(a, "SubAbility"); }),
            merged.abilities.end());
    }
    if (!loyalty.isEmpty()) {
        merged.loyalty = loyalty;
    }
    // A granted SVar whose name the copied card already uses (`X`) must not overwrite the card's own: it is renamed,
    // with every word-bounded use in the granted lines, so each side reads its own value.
    QMap<QString, QString> renamed;
    for (const QString &item : items) {
        if (item.startsWith(QLatin1String("SVar:"))) {
            const int colon = item.indexOf(QLatin1Char(':'), 5);
            const QString svarName = colon > 5 ? item.mid(5, colon - 5) : QString();
            if (!svarName.isEmpty() && copied->svars.contains(svarName) &&
                copied->svars.value(svarName) != item.mid(colon + 1)) {
                renamed.insert(svarName, QStringLiteral("Granted_") + svarName);
            }
        }
    }
    auto rename = [&renamed](QString text) {
        for (auto r = renamed.cbegin(); r != renamed.cend(); ++r) {
            text.replace(QRegularExpression(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(r.key()))),
                         r.value());
        }
        return text;
    };
    for (QString item : items) {
        if (item.startsWith(QLatin1String("Without:")) || item.startsWith(QLatin1String("Loyalty:")) ||
            item.startsWith(QLatin1String("From:"))) { // the card an added trigger comes from (grantedTriggersOf)
            continue;
        }
        if (!renamed.isEmpty() && !item.startsWith(QLatin1String("SVar:"))) {
            // `Cost$ X` is the cost parser's own X (paid), not an SVar reference: leave Cost$ parameters alone.
            QStringList parts = item.split(QLatin1Char('|'));
            for (QString &part : parts) {
                if (!part.trimmed().startsWith(QLatin1String("Cost$"))) {
                    part = rename(part);
                }
            }
            item = parts.join(QLatin1Char('|'));
        } else if (!renamed.isEmpty()) {
            const int colon = item.indexOf(QLatin1Char(':'), 5);
            if (colon > 5) {
                item = QStringLiteral("SVar:") + rename(item.mid(5, colon - 5)) + QLatin1Char(':') +
                       rename(item.mid(colon + 1));
            }
        }
        if (item.startsWith(QLatin1String("T:"))) {
            merged.triggers.append(rules::ScriptAbility::parse(item.mid(2)));
        } else if (item.startsWith(QLatin1String("S:"))) {
            merged.statics.append(rules::ScriptAbility::parse(item.mid(2)));
        } else if (item.startsWith(QLatin1String("SVar:"))) {
            const int colon = item.indexOf(QLatin1Char(':'), 5);
            if (colon > 5) {
                merged.svars.insert(item.mid(5, colon - 5), item.mid(colon + 1));
            }
        } else {
            merged.abilities.append(rules::ScriptAbility::parse(item));
        }
    }
    merged.specCache.parsed.reset();
    merged.specCache.support.reset();
    return &cache.insert_or_assign(key, Entry{*copied, std::move(merged)}).first->second.out;
}

} // namespace

namespace
{

/// The face @p printed has when it is cast for its `Prototype:<cost>:<P>:<T>` keyword: that mana cost (its colour and
/// mana value follow), that P/T, and its own colour indicator dropped. A face with no such keyword is returned as is.
const rules::CardFace *prototypeFaceFor(const rules::CardScriptLibrary &library, const rules::CardFace *printed)
{
    QStringList fields;
    for (const QString &keyword : printed->keywords) {
        if (keyword.startsWith(QLatin1String("Prototype:"))) {
            fields = keyword.split(QLatin1Char(':'));
            break;
        }
    }
    if (fields.size() != 4) {
        return printed;
    }
    auto &cache = derivedFacesOf(library).prototype;
    const auto [first, last] = cache.equal_range(printed);
    for (auto it = first; it != last; ++it) {
        if (sameFace(it->second.source, *printed)) {
            return &it->second.out;
        }
    }
    DerivedFace entry{*printed, *printed};
    entry.out.manaCost = fields.at(1).trimmed();
    entry.out.pt = QStringLiteral("%1/%2").arg(fields.at(2).trimmed(), fields.at(3).trimmed());
    entry.out.colors.clear();
    return &cache.emplace(printed, std::move(entry))->second.out;
}

/// The face a copy of @p copyOf with @p mods has: the copied card's, or the token script's face when a token was copied
/// (CR 707.2), with the ability the copy was given. Null when the library has no script for it.
const rules::CardFace *copiedFace(const rules::CardScriptLibrary &library,
                                  const QString &copyOf,
                                  const CardRulesState::CopyMods &mods,
                                  bool prototyped)
{
    const rules::CardFace *copied = nullptr;
    if (!mods.copyTokenScript.isEmpty()) {
        const auto token = library.findToken(mods.copyTokenScript);
        copied = token ? &token->faces[qMax(0, token->faceIndex(mods.copyFace))] : nullptr;
    } else if (const auto lookup = library.find(copyOf)) {
        copied = &lookup.script->faces[lookup.face];
    }
    if (!copied) {
        return nullptr;
    }
    if (prototyped) {
        copied = prototypeFaceFor(library, copied);
    }
    return mods.grantedAbility.isEmpty() ? copied : withGrantedAbility(library, copied, mods.grantedAbility);
}

} // namespace

const rules::CardFace *faceOfCopyOrigin(const rules::CardScriptLibrary &library, const CopyOrigin &origin)
{
    return copiedFace(library, origin.copyOf, origin.mods, false);
}

const rules::CardFace *prototypeFaceForTest(const rules::CardScriptLibrary &library, const rules::CardFace *printed)
{
    return prototypeFaceFor(library, printed);
}

void applyTokenChosenFacts(const QString &tokenTypes, const QString &color, rules::CardFacts &facts)
{
    const QStringList types = tokenTypes.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (!types.isEmpty()) {
        facts.typesKnown = true;
        facts.types = types;
    }
    const QString letter = color.trimmed().toLower();
    const QString name = letter.size() == 1 ? rules::wubrgNameForLetter(letter.at(0).toUpper()) : QString();
    if (!name.isEmpty()) {
        facts.colorsKnown = true;
        facts.colors = {name};
    }
}

const rules::CardFace *printedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card || card->isOfferedTrigger()) {
        return nullptr; // an offer is a prompt, not a permanent: statics and selectors never count it
    }
    BoardEvalCache *cache = activeEvalCache(library, card);
    if (cache) {
        if (const auto it = cache->printedFaces.constFind(card); it != cache->printedFaces.cend()) {
            return *it;
        }
    }
    auto store = [cache, card](const rules::CardFace *face) {
        if (cache) {
            cache->printedFaces.insert(card, face);
        }
        return face;
    };

    if (!card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty()) {
        const auto token = library.findToken(card->getTokenScript());
        return store(token ? &token->faces[qMax(0, token->faceIndex(CastPreviewOverlay::activeFaceOf(card)))]
                           : nullptr);
    }
    if (!card->getCopyOf().isEmpty()) {
        // A copy has the copied card's characteristics. A copied card with no script leaves it unknown; the
        // printed face of a Clone is never read in its place. A copy of a token script reads that token script's face
        // (CR 707.2: a token's copiable values come from its token script).
        // A copy of a prototyped spell is prototyped too (CR 707.10, 718.3b): its copiable values are the prototype's.
        // Only a token made by copying the spell carries the flag that way; a permanent that entered as a copy of
        // something has its own cast state, which says nothing about what it copied.
        return store(
            copiedFace(library, card->getCopyOf(), card->getCopyMods(),
                       CastPreviewOverlay::castModeOf(card) == CastMode::Prototype && card->getDestroyOnZoneChange()));
    }
    if (!card->getManualTypes().isEmpty()) {
        return store(nullptr); // manual token with explicit/agreed types, never falls through to a cardsfolder card
    }
    const FaceChoice choice = chooseFace(library, card);
    if (!choice) {
        return store(nullptr);
    }
    const rules::CardFace *chosen = &choice.script->faces[choice.face];
    // CR 718.3b: a prototyped spell or permanent has the prototype's mana cost, colour and P/T as its
    // copiable values; everything else is the printed face.
    return store(CastPreviewOverlay::castModeOf(card) == CastMode::Prototype ? prototypeFaceFor(library, chosen)
                                                                             : chosen);
}

bool hasType(const rules::CardFace *face, const QString &type)
{
    return face && face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(type);
}

bool isCreature(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card) {
        return false;
    }
    // What the card is publicly: a face-down permanent or spell is a nameless 2/2 creature (CR 708.2).
    const rules::CardFacts facts = factsOf(library, card, false);
    if (facts.typesKnown) {
        return facts.types.contains(QStringLiteral("Creature"));
    }
    if (publicIdentityOf(card).faceDown) {
        return false; // face down outside the battlefield or stack: its hidden types are not public
    }
    const rules::CardFace *face = printedFaceOf(library, card);
    return face ? hasType(face, QStringLiteral("Creature")) : !card->getPT().isEmpty();
}

int loyaltyCountersOn(const Server_Card *card)
{
    int sum = 0;
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        const QString type = card->getCounterType(it.key());
        if (type == QLatin1String("loyalty") || type == QLatin1String("defense")) {
            sum += it.value();
        }
    }
    return sum;
}

QString damageCounterKind(const rules::CardScriptLibrary &library, const Server_Card *target, bool &known)
{
    known = false;
    if (!target) {
        return {};
    }
    const rules::CardFacts facts = factsOf(library, target, false);
    if (!facts.typesKnown && facts.types.isEmpty()) {
        return {};
    }
    const bool walker = facts.types.contains(QStringLiteral("Planeswalker"));
    const bool battle = facts.types.contains(QStringLiteral("Battle"));
    if (!walker && !battle) {
        known = true;
        return {};
    }
    if (facts.types.contains(QStringLiteral("Creature")) || (walker && battle)) {
        return {};
    }
    known = true;
    return walker ? QStringLiteral("loyalty") : QStringLiteral("defense");
}

bool loyaltyCounterOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &counterId)
{
    // A face-down permanent is a 2/2 creature with no other characteristics (CR 708.2), so it is neither a
    // planeswalker nor a battle; damage to it is creature damage (CR 120.3e) whatever counters it carries.
    if (card->getFaceDown()) {
        return false;
    }
    bool known = false;
    const QString wanted = damageCounterKind(library, card, known);
    if (wanted.isEmpty()) {
        return false;
    }
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        if (card->getCounterType(it.key()) == wanted) {
            counterId = it.key();
            return true;
        }
    }
    // A client that sets counters by plain id leaves them unnamed: its one counter on the permanent is the loyalty
    // or defense counter.
    if (card->getCounters().size() == 1 && card->getCounterType(card->getCounters().cbegin().key()).isEmpty()) {
        counterId = card->getCounters().cbegin().key();
        return true;
    }
    return false;
}

bool isPermanentFace(const rules::CardFace &face)
{
    const QStringList types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (types.contains(QLatin1String("Instant")) || types.contains(QLatin1String("Sorcery"))) {
        return false;
    }
    for (const char *type : {"Creature", "Artifact", "Enchantment", "Planeswalker", "Battle", "Land"}) {
        if (types.contains(QLatin1String(type))) {
            return true;
        }
    }
    return false;
}

bool cantRegenerate(const rules::ScriptAbility &link)
{
    const rules::RulesSupportLinkSpec linkSpec{link};
    return linkSpec.noRegen().trimmed() == QLatin1String("True");
}

bool isIndestructible(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    // Printed, granted and keyword-counter indestructible alike.
    return combatKeywordsOf(library, card).contains(QStringLiteral("Indestructible"));
}

int playerCounterIdByName(const Server_Player *p, const QString &name)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (rules::playerCounterKey(counter->getName()) == rules::playerCounterKey(name)) {
            return counter->getId();
        }
    }
    return -1;
}

Server_Card *tableCard(Server_Game *game, int playerId, int cardId)
{
    auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(playerId, nullptr));
    Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
    Server_Card *card = table ? table->getCard(cardId) : nullptr;
    // PHASING: a phased-out permanent is treated as though it doesn't exist (CR 702.26b).
    return onBattlefield(card) ? card : nullptr;
}

namespace
{

const rules::CardFace *strippedFaceFor(const rules::CardScriptLibrary &library, const rules::CardFace *printed)
{
    auto &cache = derivedFacesOf(library).stripped;
    auto it = cache.find(printed);
    if (it == cache.end()) {
        it = cache.emplace(printed, DerivedFace{}).first;
    } else if (sameFace(it->second.source, *printed)) {
        return &it->second.out;
    }
    // Rebuilt in place, so a pointer handed out earlier stays valid and reads the fresh face.
    DerivedFace &entry = it->second;
    entry.source = *printed;
    entry.out = *printed;
    entry.out.keywords.clear();
    entry.out.abilities.clear();
    entry.out.triggers.clear();
    entry.out.statics.clear();
    entry.out.replacements.clear();
    return &entry.out;
}

bool hasReadableStrippedCda(const rules::CardFace &printed)
{
    bool anyReadable = false;
    for (const rules::ScriptAbility &ability : printed.statics) {
        const rules::PtStatic pt = rules::cachedPtStatic(printed, ability);
        if (pt.kind == rules::PtStatic::Cda) {
            anyReadable = true;
        } else if (pt.kind != rules::PtStatic::None && pt.defining) {
            return false; // an unreadable defining static keeps the card manual
        }
    }
    return anyReadable;
}

} // namespace

const rules::CardFace *strippedFaceForTest(const rules::CardScriptLibrary &library, const rules::CardFace *printed)
{
    return strippedFaceFor(library, printed);
}

namespace
{

/// Whether the object with @p serial is a permanent on some battlefield now, as the same object (zone-change count
/// @p zoneChanges). Found by serial: a change of controller changes its table slot, not the object. Only cards on a
/// table are dereferenced, never a recorded one (a token partner may be deleted by now).
bool tableObjectLive(Server_Game *game, quintptr serial, int zoneChanges)
{
    if (!serial) {
        return false;
    }
    for (const Server_Player *player : livePlayers(game)) { // a conceded player's permanents are gone
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (const Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
            if (c->getSerial() == serial) {
                return c->getZoneChanges() == zoneChanges;
            }
        }
    }
    return false;
}

/// The printed face whose text box @p card reads because of a live exchange, or nullptr. A swap
/// tied to a source (`Duration$ AsLongAsInPlay`) holds while that source stays on the battlefield, whatever happens
/// to the partner; one with no source holds while both permanents stay.
const rules::CardFace *swappedTextBoxOf(Server_Game *game, const Server_Card *card)
{
    const QList<TextBoxSwap> &swaps = game->textBoxSwaps();
    for (int i = swaps.size() - 1; i >= 0; --i) {
        const TextBoxSwap &swap = swaps[i];
        const bool isA = swap.serialA == card->getSerial() && swap.zoneChangesA == card->getZoneChanges();
        const bool isB = swap.serialB == card->getSerial() && swap.zoneChangesB == card->getZoneChanges();
        if (!isA && !isB) {
            continue;
        }
        if (swap.sourceSerial && !tableObjectLive(game, swap.sourceSerial, swap.sourceZoneChanges)) {
            continue;
        }
        if (swap.endsWithEither && (!tableObjectLive(game, swap.serialA, swap.zoneChangesA) ||
                                    !tableObjectLive(game, swap.serialB, swap.zoneChangesB))) {
            continue;
        }
        return isA ? swap.facesForA : swap.facesForB;
    }
    return nullptr;
}

/// @p own with the text box of @p received: keywords, abilities, triggers, statics, replacements and the SVars they
/// use come from @p received; name, types, cost, colour, loyalty and printed power/toughness stay @p own's.
const rules::CardFace *
exchangedFaceFor(const rules::CardScriptLibrary &library, const rules::CardFace *own, const rules::CardFace *received)
{
    auto &cache = derivedFacesOf(library).exchanged;
    auto it = cache.find({own, received});
    if (it == cache.end()) {
        it = cache.emplace(std::make_pair(own, received), ExchangedFace{}).first;
    } else if (sameFace(it->second.own, *own) && sameFace(it->second.received, *received)) {
        return &it->second.out;
    }
    // Rebuilt in place, so a pointer handed out earlier stays valid and reads the fresh face.
    ExchangedFace &entry = it->second;
    entry.own = *own;
    entry.received = *received;
    rules::CardFace &face = entry.out;
    face = *own;
    face.keywords = received->keywords;
    face.abilities = received->abilities;
    face.triggers = received->triggers;
    face.statics = received->statics;
    face.replacements = received->replacements;
    for (auto sv = received->svars.constBegin(); sv != received->svars.constEnd(); ++sv) {
        face.svars.insert(sv.key(), sv.value());
    }
    return &face;
}

} // namespace

const rules::CardFace *exchangedFaceForTest(const rules::CardScriptLibrary &library,
                                            const rules::CardFace *own,
                                            const rules::CardFace *received)
{
    return exchangedFaceFor(library, own, received);
}

const rules::CardFace *swappedTextBoxFaceOf(Server_Game *game, const Server_Card *card)
{
    return game && card && !game->textBoxSwaps().isEmpty() ? swappedTextBoxOf(game, card) : nullptr;
}

const rules::CardFace *departedSwappedTextBoxFaceOf(Server_Game *game,
                                                    quintptr cardKey,
                                                    int zoneChangesThen,
                                                    const QList<std::pair<quintptr, int>> &sameEvent)
{
    if (!game || !cardKey || zoneChangesThen < 0) {
        return nullptr;
    }
    // Objects are compared by stored serial and zone-change count only: a departed token may already be
    // deleted, so nothing the swap recorded is dereferenced.
    const QList<TextBoxSwap> &swaps = game->textBoxSwaps();
    for (int i = swaps.size() - 1; i >= 0; --i) {
        const TextBoxSwap &swap = swaps[i];
        const bool isA = swap.serialA == cardKey && swap.zoneChangesA == zoneChangesThen;
        const bool isB = swap.serialB == cardKey && swap.zoneChangesB == zoneChangesThen;
        if (!isA && !isB) {
            continue;
        }
        // The source or partner counted when the card left only if it was on the battlefield still, or left in this
        // very event (they die together): a batch entry at exactly the count the swap saw. An earlier departure,
        // from a previous command, does not count.
        const auto stillThere = [&](quintptr serial, int zoneChanges) {
            if (tableObjectLive(game, serial, zoneChanges)) {
                return true;
            }
            return serial != 0 && sameEvent.contains({serial, zoneChanges});
        };
        if (swap.sourceSerial && swap.sourceSerial != cardKey &&
            !stillThere(swap.sourceSerial, swap.sourceZoneChanges)) {
            continue;
        }
        if (swap.endsWithEither &&
            !stillThere(isA ? swap.serialB : swap.serialA, isA ? swap.zoneChangesB : swap.zoneChangesA)) {
            continue;
        }
        return isA ? swap.facesForA : swap.facesForB;
    }
    return nullptr;
}

const rules::CardFace *textBoxFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *printed = printedFaceOf(library, card);
    if (!printed || card->getFaceDown()) {
        return printed;
    }
    const Server_CardZone *zone = card->getZone();
    if (!zone || zone->getName() != ZoneNames::TABLE || !zone->getPlayer()) {
        return printed;
    }
    Server_Game *game = zone->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects() || game->textBoxSwaps().isEmpty()) {
        return printed;
    }
    if (const rules::CardFace *received = swappedTextBoxOf(game, card)) {
        return exchangedFaceFor(library, printed, received);
    }
    return printed;
}

const rules::CardFace *faceOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *printed = printedFaceOf(library, card);
    if (!printed || card->getFaceDown()) {
        return printed;
    }
    const Server_CardZone *zone = card->getZone();
    // The battlefield and a graveyard (AffectedZone$ Graveyard removals) are the zones a card can lose abilities in.
    if (!zone || (zone->getName() != ZoneNames::TABLE && zone->getName() != ZoneNames::GRAVE) || !zone->getPlayer() ||
        !exists(card)) {
        return printed;
    }
    Server_Game *game = zone->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return printed;
    }
    if (abilityLossOf(game, library, card).kind == AbilityLossKind::Lost) {
        return strippedFaceFor(library, printed);
    }
    if (!game->textBoxSwaps().isEmpty()) {
        if (const rules::CardFace *received = swappedTextBoxOf(game, card)) {
            return exchangedFaceFor(library, printed, received);
        }
    }
    return printed;
}

std::shared_ptr<const rules::CardScript> splitAwayFromStack(const rules::CardScriptLibrary &library,
                                                            const Server_Card *card)
{
    if (card->isOfferedTrigger() || !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty()) {
        return nullptr;
    }
    const Server_CardZone *zone = card->getZone();
    if (!zone || zone->getName() == ZoneNames::STACK || zone->getName() == ZoneNames::TABLE) {
        return nullptr; // on the stack one half is cast; a Room on the battlefield has its own rules
    }
    const auto lookup = library.find(card->getName());
    return lookup && lookup.face < 0 && lookup.script->isSplit() ? lookup.script : nullptr;
}

namespace
{
thread_local bool grantingTypes = false; ///< a grant's own selector is being matched: it sees printed types only

/// Creature types belong to creatures and Kindred cards (CR 205.3m).
bool hasCreatureTypes(const QStringList &types)
{
    return types.contains(QLatin1String("Creature")) || types.contains(QLatin1String("Kindred")) ||
           types.contains(QLatin1String("Tribal"));
}

/// The grants over @p facts: the types, and Changeling, which a grant of every creature type gives and a removal of
/// the creature types ends.
void applyTypeGrantsTo(rules::CardFacts &facts, const QList<TypeGrantStep> &steps)
{
    applyTypeGrants(facts.types, steps);
    facts.changeling = changelingAfter(facts.types, facts.changeling, steps);
}
} // namespace

bool changelingAfter(const QStringList &types, bool changeling, const QList<TypeGrantStep> &steps)
{
    bool everyCreatureType = false;
    for (const TypeGrantStep &step : steps) {
        if (step.allCreatureTypes) {
            everyCreatureType = true;
        }
        if (step.removal.creatureTypes || (step.removal.touchesCardTypes() && !hasCreatureTypes(types))) {
            changeling = false;
            everyCreatureType = false;
        }
    }
    // A permanent that is no creature has no creature types at all (CR 205.3m), so the grant gives nothing.
    if (everyCreatureType && hasCreatureTypes(types)) {
        changeling = true;
    }
    return changeling;
}

rules::TypeGrant
typeGrantOf(const rules::ScriptAbility &ability, const QMap<QString, QString> &svars, bool *removesLandTypes)
{
    rules::TypeGrant grant = rules::TypeGrant::parse(ability, svars);
    bool remove = false;
    if (grant.present && rules::TypeGrant::removesLandTypesOf(ability) &&
        grant.unsupported.contains(QStringLiteral("param:Continuous.RemoveLandTypes"))) {
        rules::settle(grant.unsupported,
                      rules::RefusalReason::param(QStringLiteral("Continuous"), QStringLiteral("RemoveLandTypes")));
        remove = true;
    }
    if (removesLandTypes) {
        *removesLandTypes = remove && grant.supported();
    }
    return grant;
}

rules::TypeGrant typeGrantOf(const rules::CardFace &face, const rules::ScriptAbility &ability, bool *removesLandTypes)
{
    rules::TypeGrant grant = rules::cachedTypeGrant(face, ability);
    bool remove = false;
    if (grant.present && rules::TypeGrant::removesLandTypesOf(ability) &&
        grant.unsupported.contains(QStringLiteral("param:Continuous.RemoveLandTypes"))) {
        rules::settle(grant.unsupported,
                      rules::RefusalReason::param(QStringLiteral("Continuous"), QStringLiteral("RemoveLandTypes")));
        remove = true;
    }
    if (removesLandTypes) {
        *removesLandTypes = remove && grant.supported();
    }
    return grant;
}

void applyTypeGrants(QStringList &types, const QList<TypeGrantStep> &steps, bool *losesAbilities)
{
    static const QStringList basicTypes = {QStringLiteral("Plains"), QStringLiteral("Island"), QStringLiteral("Swamp"),
                                           QStringLiteral("Mountain"), QStringLiteral("Forest")};
    if (losesAbilities) {
        *losesAbilities = false;
    }
    // subtypeOwner knows no planeswalker types: on a planeswalker that is no creature, the subtypes it takes for
    // creature types are those (Kaito). Read before any step changes the card types.
    QStringList planeswalkerTypes;
    if (types.contains(QLatin1String("Planeswalker")) && !hasCreatureTypes(types)) {
        for (const QString &type : types) {
            if (!rules::isCardTypeWord(type) && rules::subtypeOwner(type) == QLatin1String("Creature")) {
                planeswalkerTypes.append(type);
            }
        }
    }
    for (const TypeGrantStep &step : steps) {
        if (step.removal.any()) {
            step.removal.apply(types, step.types, planeswalkerTypes);
            if (!step.removesLand) {
                continue;
            }
        }
        if (step.removesLand) {
            // CR 305.7: "is a [basic land type]" replaces the land subtypes; an earlier grant's are cleared with them.
            rules::applyTypeChange(types, false, false, false, step.types, true);
            for (const QString &type : step.types) {
                if (losesAbilities && basicTypes.contains(type)) {
                    *losesAbilities = true;
                }
            }
            continue;
        }
        for (const QString &type : step.types) {
            if (!types.contains(type)) {
                types.append(type);
            }
        }
    }
}

QStringList grantedTypesOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QStringList granted;
    for (const TypeGrantStep &step : typeGrantsOf(library, card)) {
        for (const QString &type : step.types) {
            if (!granted.contains(type)) {
                granted.append(type);
            }
        }
    }
    return granted;
}

bool losesIntrinsicAbilities(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QStringList types;
    bool loses = false;
    applyTypeGrants(types, typeGrantsOf(library, card), &loses);
    return loses;
}

QList<TypeGrantStep> typeGrantsOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QList<TypeGrantStep> granted;
    const Server_CardZone *zone = card->getZone();
    const QString zoneWord = zone ? affectedZoneWordOf(zone->getName()) : QString();
    // A card off the battlefield is still judged, for a line whose AffectedZone$ names its zone (`All` or a
    // list); a line that does not name it changes nothing there.
    if (grantingTypes || card->getFaceDown() || !zone || zoneWord.isEmpty() || !zone->getPlayer() ||
        !zone->getPlayer()->getGame()) {
        return granted;
    }
    const bool onTable = zone->getName() == ZoneNames::TABLE;
    Server_Game *game = zone->getPlayer()->getGame();
    BoardEvalCache *cache = CastPreviewOverlay::isOverlaid(card) ? nullptr : activeEvalCache(game, library);
    // Level 1 makes the Ring-bearer legendary, a layer 4 add read like a static's `AddType$`. It is
    // appended after every walk (and after a cached result), so it never feeds the selectors of the grants themselves.
    auto *ringHolder = qobject_cast<Server_Player *>(zone->getPlayer());
    const bool ringLegendary = onTable && card->isRingBearer() && ringHolder && ringLevelOf(ringHolder) >= 1;
    auto withRing = [ringLegendary](QList<TypeGrantStep> steps) {
        if (ringLegendary) {
            steps.append({QStringList{QStringLiteral("Legendary")}, false, {}, false});
        }
        return steps;
    };
    // An off-battlefield card's result depends on its zone, which the per-card cache key does not carry: only the
    // battlefield result is cached (the base facts of the card are cached by buildFacts anyway).
    const bool canCacheResult = cache && onTable && !abilityLossWalkActive() && !CastPreviewOverlay::isOverlaid(card);
    WalkCache<QList<TypeGrantStep>> *typeCache = canCacheResult ? &cache->typeGrants : nullptr;
    const FactsKey key = factsKey(card);
    const WalkReads reads;
    // A kept answer is read before the effect and command-zone sources are collected, so a hit costs neither.
    if (typeCache) {
        ensureStaticIndex(*cache);
        if (const QList<TypeGrantStep> *kept = typeCache->find(key)) {
            return withRing(*kept);
        }
    }
    // The active effects whose static line changes types (an Effect's `AddType$`).
    QList<EffectStaticSource> effectTypeSources = effectStaticSources(game, library);
    effectTypeSources.removeIf([](const EffectStaticSource &e) { return !rules::changesTypes(e.ability); });
    // The command zone is not part of the static index, so its type-grant lines are collected here;
    // a vanguard, plane or commander static (Karn: "Each noncreature artifact you control is an artifact creature
    // ...") changes types like a battlefield one, and the line's zone list still decides where it applies.
    struct CommandSource
    {
        const Server_Player *player;
        const Server_Card *card;
        const rules::CardFace *face;
        const rules::ScriptAbility *ability;
    };
    QList<CommandSource> commandSources;
    for (const Server_Player *player : livePlayers(game)) {
        const Server_CardZone *command = player->getZones().value(ZoneNames::COMMAND, nullptr);
        if (!command) {
            continue;
        }
        for (const Server_Card *source : command->getCards()) {
            if (source->getFaceDown() || !exists(source)) {
                continue;
            }
            const rules::CardFace *face = textBoxFaceOf(library, source);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (ability.api == QLatin1String("Continuous") && rules::TypeGrant::isOn(ability) &&
                    rules::RulesSupportLinkSpec(ability).hasEffectZone() &&
                    rules::effectZoneNames(ability, QStringLiteral("Command"))) {
                    commandSources.append({player, source, face, &ability});
                }
            }
        }
    }
    // A card off the battlefield is not in the static index; its own characteristic-defining
    // type grant that excludes a zone (Grist, the Hunger Tide) is read from the card itself.
    QList<const rules::ScriptAbility *> selfCdaLines;
    const rules::CardFace *selfFace = nullptr;
    if (!onTable) {
        selfFace = textBoxFaceOf(library, card);
    }
    if (selfFace) {
        for (const rules::ScriptAbility &ability : selfFace->statics) {
            if (ability.api == QLatin1String("Continuous") && rules::TypeGrant::isOn(ability) &&
                rules::RulesSupportLinkSpec(ability).hasExcludeZone() &&
                rules::RulesSupportLinkSpec(ability).characteristicDefining().trimmed() == QLatin1String("True")) {
                selfCdaLines.append(&ability);
            }
        }
    }
    if (cache) {
        ensureStaticIndex(*cache);
        if (cache->typeGrantCards.isEmpty() && effectTypeSources.isEmpty() && commandSources.isEmpty() &&
            selfCdaLines.isEmpty()) {
            return withRing(granted);
        }
    }
    const KeepableRead keepable;
    std::optional<rules::ScopedValue<bool>> granting(std::in_place, grantingTypes, true);
    // @p effect is set when the line is an Effect's static (read from the card that made it).
    auto visitAbility = [&](const Server_Player *player, const Server_Card *source, const rules::CardFace *face,
                            const rules::ScriptAbility &ability, const EffectStaticSource *effect) {
        {
            if (ability.api != QLatin1String("Continuous") || !rules::TypeGrant::isOn(ability)) {
                return;
            }
            const QString affectedDef = rules::RulesSupportLinkSpec(ability).affectedDefined().trimmed();
            if (effect && !affectedDef.isEmpty()) {
                return; // the parser keeps these manual; defensive
            }
            if (affectedDef == QLatin1String("Self") && source != card) {
                return;
            }
            if ((affectedDef == QLatin1String("Enchanted") || affectedDef == QLatin1String("Equipped")) &&
                source->getParentCard() != card) {
                return;
            }
            bool removesLand = false;
            // Off the battlefield the line is read for any zone it names (the cached parse only keeps battlefield
            // lines); on it the cached parse is exactly the grant the other readers see.
            const rules::TypeGrant grant = onTable ? (effect ? typeGrantOf(ability, face->svars, &removesLand)
                                                             : typeGrantOf(*face, ability, &removesLand))
                                                   : rules::TypeGrant::parse(ability, face->svars, true);
            // A pure RemoveLandTypes$ line has no types of its own: the removal flag is what the server applies.
            if ((!grant.supported() && !removesLand) || !grant.zones.names(zoneWord)) {
                return;
            }
            // `Station$ N` grants only while the source has N or more charge counters.
            if (grant.station > 0 &&
                source->getCounter(source->counterIdForType(QStringLiteral("CHARGE"))) < grant.station) {
                return;
            }
            const bool needKeywords = !grant.affected.keywordsRead().isEmpty();
            rules::CardFacts facts = factsOf(library, card, zone->getPlayer() == player, source == card,
                                             source->getParentCard() == card, source, needKeywords);
            if (!onTable) {
                // A card outside the battlefield is not a permanent (unless it has a permanent type on the stack),
                // and only a graveyard / hand / library / exile / command card belongs to its owner.
                facts.offBattlefield = true;
                if (zone->getName() != ZoneNames::STACK) {
                    facts.ownerKnown = true;
                    facts.youOwn = zone->getPlayer() == player;
                }
            }
            // A selector sees the types the grants before this one gave (Conversion's `Affected$ Mountain` meets
            // a land an earlier grant made a Mountain). Later grants stay hidden, so the read cannot cycle.
            if (effect) {
                markRemembered(facts, *effect, card);
            }
            applyTypeGrantsTo(facts, granted);
            if (grant.affected.matches(facts) != rules::Match::Yes) {
                return;
            }
            // Read on every call, after the selector so only affected cards pay for a board. A gate that fails or
            // can't be decided grants nothing. It sees printed types only (grantingTypes is set).
            if (grant.condition.conditional) {
                const QList<Server_Player *> players = livePlayers(game);
                const Server_Card *boardSource = conditionNeedsSource(grant.condition, face->svars) ? source : nullptr;
                const bool boardKeywords = conditionReadsKeywords(grant.condition, face->svars);
                const std::shared_ptr<const rules::BoardView> board = buildBoardShared(
                    players, library, player, boardSource, anyTypeChangingStatic(players, library), boardKeywords);
                if (grant.condition.evaluate(grant.condition.measure(*board, face->svars)) != rules::Match::Yes) {
                    return;
                }
            }
            QStringList types = grant.types;
            if (grant.allNonBasicLandTypes) {
                // AllNonBasicLandType: every land subtype but the five basics (the library knows them).
                static const QStringList basics = {QStringLiteral("Plains"), QStringLiteral("Island"),
                                                   QStringLiteral("Swamp"), QStringLiteral("Mountain"),
                                                   QStringLiteral("Forest")};
                for (const QString &landType : library.landTypes()) {
                    if (!basics.contains(landType) && !types.contains(landType)) {
                        types.append(landType);
                    }
                }
            }
            // Only a subtype is added; a chosen card type would change what the card-type tests see.
            static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                                  "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
            if (grant.chosenType && !source->getChosenType().isEmpty() &&
                !cardTypes.contains(source->getChosenType())) {
                types.append(source->getChosenType());
            } else if (grant.chosenType && grant.removal.any()) {
                return; // nothing chosen to become yet: it keeps its types
            }
            granted.append({types, removesLand, grant.removal, grant.allCreatureTypes});
        }
    };
    auto visitSource = [&](const Server_Player *player, const Server_Card *source, const rules::CardFace *face) {
        for (const rules::ScriptAbility &ability : face->statics) {
            visitAbility(player, source, face, ability, nullptr);
        }
    };
    // Layer 4a: characteristic-defining lines apply before every other type change (CR 613.3).
    for (const rules::ScriptAbility *line : selfCdaLines) {
        visitAbility(qobject_cast<const Server_Player *>(zone->getPlayer()), card, selfFace, *line, nullptr);
    }
    if (cache) {
        for (const BoardEvalCache::StaticCardRef &ref : cache->typeGrantCards) {
            visitSource(ref.player, ref.card, ref.printedFace);
        }
    } else {
        for (const Server_Player *player : livePlayers(game)) {
            const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
            if (!table) {
                continue;
            }
            for (const Server_Card *source : table->getCards()) {
                const rules::CardFace *face =
                    (source->getFaceDown() || !exists(source)) ? nullptr : textBoxFaceOf(library, source);
                if (face) {
                    visitSource(player, source, face);
                }
            }
        }
    }
    for (const CommandSource &commandSource : commandSources) {
        visitAbility(commandSource.player, commandSource.card, commandSource.face, *commandSource.ability, nullptr);
    }
    for (const EffectStaticSource &effect : effectTypeSources) {
        if (effect.controller && effect.card && effect.face) {
            visitAbility(effect.controller, effect.card, effect.face, effect.ability, &effect);
        }
    }
    granting.reset();
    // A grant judged halfway, or from greatestPower's board with a board comparison left out, is not kept.
    if (typeCache && keepable.keep()) {
        typeCache->insert(key, granted, reads.bits());
    }
    return withRing(granted);
}

namespace
{
bool resolveColorSpec(bool all, bool chosen, const QStringList &colors, const Server_Card *source, QStringList &out)
{
    if (all) {
        out = rules::wubrgNames();
        return true;
    }
    if (chosen) {
        const QString raw = source ? source->getChosenColor().trimmed() : QString();
        if (raw.isEmpty()) {
            return false; // no colour chosen yet: nothing to set
        }
        QStringList parsed;
        for (const QString &name : rules::splitTrimmed(raw, QLatin1Char(','))) {
            if (name.isEmpty()) {
                continue;
            }
            const QString norm = name.left(1).toUpper() + name.mid(1).toLower();
            if (!parsed.contains(norm)) {
                parsed.append(norm);
            }
        }
        if (parsed.isEmpty()) {
            return false;
        }
        out = std::move(parsed);
        return true;
    }
    out = colors;
    return true;
}

bool resolveStaticColors(const rules::ColorStatic &color, const Server_Card *source, QStringList &out)
{
    return resolveColorSpec(color.all, color.chosen, color.colors, source, out);
}

void fillGateBoardStats(rules::BoardView &board, const QList<Server_Player *> &players, const Server_Player *controller)
{
    if (controller) {
        if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
            board.yourLife = life->getCount();
        }
    }
    board.playerCount = static_cast<int>(players.size());
    board.opponentCount =
        static_cast<int>(players.size()) - (players.contains(const_cast<Server_Player *>(controller)) ? 1 : 0);
}

/// Layer 5. Applies CR 613.3a characteristic-defining `SetColor$` abilities first, then non-CDA
/// `SetColor$` / standalone `AddColor$` statics and `Animate` color buffs ordered by layer timestamps (CR 613.7);
/// ties or missing stamps stay manual (`colorsKnown = false`) when results differ. A line applies only in the zones
/// its `AffectedZone$` names (Battlefield by default): `All` reaches cards in every zone, read on the card's facts.
void applyColorStatics(const rules::CardScriptLibrary &library, const Server_Card *card, rules::CardFacts &facts)
{
    const Server_CardZone *zone = card->getZone();
    const QString zoneWord = zone ? affectedZoneWordOf(zone->getName()) : QString();
    if (grantingTypes || card->getFaceDown() || !zone || zoneWord.isEmpty() || !zone->getPlayer() ||
        !zone->getPlayer()->getGame()) {
        return;
    }
    const bool onTable = zone->getName() == ZoneNames::TABLE;
    Server_Game *game = zone->getPlayer()->getGame();
    const int playerId = zone->getPlayer()->getPlayerId();
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache) {
        ensureStaticIndex(*cache);
    }
    std::optional<rules::ScopedValue<bool>> granting(std::in_place, grantingTypes, true);
    const QList<Server_Player *> players = livePlayers(game);
    std::optional<bool> typesMutable;
    auto isTypesMutable = [&]() {
        if (!typesMutable) {
            typesMutable = anyTypeChangingStatic(players, library);
        }
        return *typesMutable;
    };

    // Layer 5a (CR 613.3a): card's own characteristic-defining SetColor$ abilities apply before other layer 5 effects.
    if (const rules::CardFace *ownFace = printedFaceOf(library, card)) {
        std::optional<rules::BoardView> ownBoard;
        bool hasCda = false;
        bool cdaConflict = false;
        QStringList firstCda;
        for (const rules::ScriptAbility &ability : ownFace->statics) {
            if (ability.api != QLatin1String("Continuous") || !rules::RulesSupportLinkSpec(ability).hasSetColor()) {
                continue;
            }
            const rules::ColorStatic color = rules::cachedColorStatic(*ownFace, ability);
            if (!color.supported() || !(color.defining || (color.selfAllZones && !onTable)) ||
                (!onTable && color.cdaBattlefieldOnly)) {
                continue; // a CDA restricted to the battlefield does not apply in another zone
            }
            if (color.condition.conditional) {
                if (!ownBoard) {
                    ownBoard = buildBoard(players, library, qobject_cast<Server_Player *>(zone->getPlayer()), card,
                                          isTypesMutable());
                    fillGateBoardStats(*ownBoard, players, qobject_cast<Server_Player *>(zone->getPlayer()));
                }
                const rules::Match gate = color.condition.evaluate(color.condition.measure(*ownBoard, ownFace->svars));
                if (gate == rules::Match::No) {
                    continue;
                }
                if (gate == rules::Match::Unknown) {
                    cdaConflict = true;
                    continue;
                }
            }
            QStringList cdaColors;
            if (resolveStaticColors(color, card, cdaColors)) {
                if (!hasCda) {
                    hasCda = true;
                    firstCda = std::move(cdaColors);
                } else if (canonicalColors(firstCda) != canonicalColors(cdaColors)) {
                    cdaConflict = true;
                }
            }
        }
        if (cdaConflict) {
            facts.colorsKnown = false;
        } else if (hasCda) {
            facts.colors = std::move(firstCda);
            facts.colorsKnown = true;
        }
    }

    // Layer 5b (CR 613.7): non-CDA SetColor$ / AddColor$ statics (permanents and EffectStatics) and EOT Animate color
    // changes ordered by timestamp.
    if (cache && cache->colorStaticCards.isEmpty() && !cache->anyColorEffectOrBuff) {
        return;
    }
    struct Layer5Effect
    {
        quint64 timestamp = 0;
        bool overwrite = true;
        QStringList colors;
    };
    QList<Layer5Effect> effects;
    bool hasUnknown = false;
    bool unknownMissingStamp = false;
    quint64 maxUnknownTs = 0;
    auto noteUnknown = [&](quint64 ts) {
        hasUnknown = true;
        if (ts == 0) {
            unknownMissingStamp = true;
        } else if (ts > maxUnknownTs) {
            maxUnknownTs = ts;
        }
    };

    auto evalLine = [&](const Server_Player *owner, const Server_Card *source, const rules::CardFace *face,
                        const rules::ScriptAbility &ability, const EffectStaticSource *effect, quint64 timestamp,
                        std::optional<rules::BoardView> &board) {
        if (ability.api != QLatin1String("Continuous")) {
            return;
        }
        bool isSet = false;
        bool isAdd = false;
        rules::ColorStatic setColor;
        rules::AddColorStatic addColor;
        if (rules::RulesSupportLinkSpec(ability).hasSetColor()) {
            setColor = rules::cachedColorStatic(*face, ability);
            if (!setColor.supported() || setColor.defining || !setColor.zones.names(zoneWord)) {
                return;
            }
            if (!effect && !rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                return; // A printed `EffectZone$ Command` line does nothing from the battlefield
            }
            isSet = true;
        } else if (rules::RulesSupportLinkSpec(ability).hasAddColor()) {
            addColor = rules::cachedAddColorStatic(*face, ability);
            if (!addColor.supported || !addColor.zones.names(zoneWord)) {
                return;
            }
            isAdd = true;
        } else {
            return;
        }
        rules::CardFacts printed = factsOf(library, card, zone->getPlayer() == owner, source == card,
                                           source && source->getParentCard() == card, source);
        if (effect) {
            markRemembered(printed, *effect, card);
        }
        const rules::ValidSelector &affected = isSet ? setColor.affected : addColor.affected;
        const rules::Match match = affected.matches(printed);
        if (match == rules::Match::No) {
            return;
        }
        if (match != rules::Match::Yes) {
            noteUnknown(timestamp);
            return;
        }
        const rules::StaticCondition &cond = isSet ? setColor.condition : addColor.condition;
        if (cond.conditional) {
            if (!board) {
                board = buildBoard(players, library, owner, source, isTypesMutable());
                fillGateBoardStats(*board, players, owner);
            }
            const rules::Match gate = cond.evaluate(cond.measure(*board, face->svars));
            if (gate == rules::Match::No) {
                return;
            }
            if (gate != rules::Match::Yes) {
                noteUnknown(timestamp);
                return;
            }
        }
        QStringList resolved;
        const bool ok = isSet ? resolveStaticColors(setColor, source, resolved)
                              : resolveColorSpec(addColor.all, addColor.chosen, addColor.colors, source, resolved);
        if (ok) {
            effects.append({timestamp, isSet, std::move(resolved)});
        }
    };

    if (cache) {
        for (const BoardEvalCache::StaticCardRef &ref : cache->colorStaticCards) {
            std::optional<rules::BoardView> board;
            for (const rules::ScriptAbility &ability : liveStaticsOf(ref.card, *ref.printedFace)) {
                evalLine(ref.player, ref.card, ref.printedFace, ability, nullptr, ref.card->getTimestamp(), board);
            }
        }
    } else {
        for (const Server_Player *player : players) {
            const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
            if (!table) {
                continue;
            }
            for (const Server_Card *source : table->getCards()) {
                const rules::CardFace *face =
                    (source->getFaceDown() || !exists(source)) ? nullptr : textBoxFaceOf(library, source);
                if (!face) {
                    continue;
                }
                std::optional<rules::BoardView> board;
                for (const rules::ScriptAbility &ability : liveStaticsOf(source, *face)) {
                    evalLine(player, source, face, ability, nullptr, source->getTimestamp(), board);
                }
            }
        }
    }
    for (const EffectStaticSource &effect : effectStaticSources(game, library)) {
        std::optional<rules::BoardView> board;
        evalLine(effect.controller, effect.card, effect.face, effect.ability, &effect, effect.timestamp, board);
    }
    if (onTable || zone->getName() == ZoneNames::STACK) {
        // An until-end-of-turn colour change is a buff. A "target spell or permanent becomes red" lace changes a
        // spell's colour on the stack too; the buff is keyed by card, so it is read wherever the card is.
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.changesColors && buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
                effects.append({buff.timestamp, buff.overwriteColors, buff.colors});
            }
        }
    }

    granting.reset();

    if (effects.isEmpty()) {
        if (hasUnknown) {
            facts.colorsKnown = false;
        }
        return;
    }

    bool anyOverwrite = false;
    bool anyMissingStamp = false;
    bool allOverwritesEqual = true;
    QStringList firstOverwriteCanon;
    bool sawOverwrite = false;
    for (const Layer5Effect &e : effects) {
        if (e.timestamp == 0) {
            anyMissingStamp = true;
        }
        if (e.overwrite) {
            anyOverwrite = true;
            const QStringList canon = canonicalColors(e.colors);
            if (!sawOverwrite) {
                sawOverwrite = true;
                firstOverwriteCanon = canon;
            } else if (canon != firstOverwriteCanon) {
                allOverwritesEqual = false;
            }
        }
    }

    if (!anyOverwrite) {
        // Pure additions commute regardless of timestamp.
        for (const Layer5Effect &e : effects) {
            for (const QString &color : e.colors) {
                if (!facts.colors.contains(color)) {
                    facts.colors.append(color);
                }
            }
        }
        if (hasUnknown) {
            facts.colorsKnown = false;
        }
        return;
    }

    if (anyMissingStamp) {
        // Missing timestamps stay manual whenever ordering could change the outcome.
        if (effects.size() == 1 && !hasUnknown) {
            facts.colors = effects.first().colors;
            facts.colorsKnown = true;
        } else if (effects.size() > 1 && allOverwritesEqual && !hasUnknown) {
            bool allAddsInSet = true;
            for (const Layer5Effect &e : effects) {
                if (!e.overwrite) {
                    for (const QString &c : e.colors) {
                        if (!firstOverwriteCanon.contains(c)) {
                            allAddsInSet = false;
                            break;
                        }
                    }
                }
            }
            if (allAddsInSet) {
                for (const Layer5Effect &e : effects) {
                    if (e.overwrite) {
                        facts.colors = e.colors;
                        break;
                    }
                }
                facts.colorsKnown = true;
            } else {
                facts.colorsKnown = false;
            }
        } else {
            facts.colorsKnown = false;
        }
        return;
    }

    std::stable_sort(effects.begin(), effects.end(),
                     [](const Layer5Effect &a, const Layer5Effect &b) { return a.timestamp < b.timestamp; });

    QStringList curColors = facts.colors;
    bool curKnown = facts.colorsKnown;
    quint64 lastResolvedOverwriteTs = 0;
    for (qsizetype i = 0; i < effects.size();) {
        const quint64 ts = effects[i].timestamp;
        qsizetype j = i + 1;
        while (j < effects.size() && effects[j].timestamp == ts) {
            ++j;
        }
        bool hasGroupOverwrite = false;
        bool overwritesMatch = true;
        QStringList groupCanon;
        const QStringList *groupOverwriteColors = nullptr;
        for (qsizetype k = i; k < j; ++k) {
            if (!effects[k].overwrite) {
                continue;
            }
            const QStringList canon = canonicalColors(effects[k].colors);
            if (!hasGroupOverwrite) {
                hasGroupOverwrite = true;
                groupCanon = canon;
                groupOverwriteColors = &effects[k].colors;
            } else if (canon != groupCanon) {
                overwritesMatch = false;
            }
        }
        if (!hasGroupOverwrite) {
            for (qsizetype k = i; k < j; ++k) {
                for (const QString &color : effects[k].colors) {
                    if (!curColors.contains(color)) {
                        curColors.append(color);
                    }
                }
            }
        } else if (!overwritesMatch) {
            curKnown = false;
        } else {
            bool addsSubset = true;
            for (qsizetype k = i; k < j && addsSubset; ++k) {
                if (effects[k].overwrite) {
                    continue;
                }
                for (const QString &color : effects[k].colors) {
                    if (!groupCanon.contains(color)) {
                        addsSubset = false;
                        break;
                    }
                }
            }
            if (addsSubset) {
                curColors = *groupOverwriteColors;
                curKnown = true;
                lastResolvedOverwriteTs = ts;
            } else {
                curKnown = false;
            }
        }
        i = j;
    }

    if (hasUnknown &&
        (unknownMissingStamp || maxUnknownTs >= lastResolvedOverwriteTs || lastResolvedOverwriteTs == 0)) {
        curKnown = false;
    }
    facts.colorsKnown = curKnown;
    if (curKnown) {
        facts.colors = std::move(curColors);
    }
}

/// CR 604.3 characteristic-defining `SetColor$` ability applying in off-battlefield zones.
void applySelfColorCdas(const rules::CardScriptLibrary &library,
                        const Server_Card *card,
                        QStringList &colors,
                        bool &colorsKnown)
{
    const Server_CardZone *zone = card->getZone();
    if (grantingTypes || card->getFaceDown() || (zone && zone->getName() == ZoneNames::TABLE)) {
        return;
    }
    const rules::CardFace *face = printedFaceOf(library, card);
    if (!face) {
        return;
    }
    const rules::ScopedValue<bool> granting(grantingTypes, true);
    for (const rules::ScriptAbility &ability : face->statics) {
        if (ability.api != QLatin1String("Continuous") || !rules::RulesSupportLinkSpec(ability).hasSetColor()) {
            continue;
        }
        const rules::ColorStatic color = rules::cachedColorStatic(*face, ability);
        if (!color.supported() || !(color.defining || color.selfAllZones) || color.cdaBattlefieldOnly) {
            continue;
        }
        if (color.condition.conditional) {
            Server_Player *player = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            Server_Game *game = player ? player->getGame() : nullptr;
            if (!game) {
                continue;
            }
            const QList<Server_Player *> players = livePlayers(game);
            const std::shared_ptr<const rules::BoardView> boardShared =
                buildBoardShared(players, library, player, card, anyTypeChangingStatic(players, library));
            const rules::BoardView &board = *boardShared;
            if (color.condition.evaluate(color.condition.measure(board, face->svars)) != rules::Match::Yes) {
                continue;
            }
        }
        if (resolveStaticColors(color, card, colors)) {
            colorsKnown = true;
        }
    }
}
} // namespace

QStringList canonicalColors(QStringList colors)
{
    colors.removeDuplicates();
    std::sort(colors.begin(), colors.end());
    return colors;
}

/// Copies @p source's block relations onto @p token, the ability being put on the stack, before
/// its cost is paid. The target check and the resolve read them back through fillCombatRelations when the cost has
/// sacrificed the source. Blocks still being chosen are not copied (nothing is settled yet).
void snapshotCombatRelations(Server_Card *token, const Server_Card *source, Server_Game *game)
{
    if (!token || !source || !game) {
        return;
    }
    const CombatState &combat = game->getCombat();
    if (!combat.getAttacks().isEmpty() && !combat.getBlockersConfirmed()) {
        return;
    }
    // A pair names a card by (player id, card id); the card itself is looked up on its battlefield to keep its
    // zoneChanges, so the reader can tell it from a later object with the same id.
    auto cardAt = [game](int playerId, int cardId) -> Server_Card * {
        const Server_AbstractPlayer *owner = game->getPlayer(playerId);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
        return table ? table->getCard(cardId) : nullptr;
    };
    auto refOf = [](const Server_Card *c) {
        CombatBlockSnapshot::CardRef ref;
        if (c && c->getZone() && c->getZone()->getPlayer()) {
            ref.playerId = c->getZone()->getPlayer()->getPlayerId();
            ref.cardId = c->getId();
            ref.zoneChanges = c->getZoneChanges();
        }
        return ref;
    };
    CombatBlockSnapshot snapshot;
    snapshot.source = refOf(source);
    const QPair<int, int> sourceKey = qMakePair(snapshot.source.playerId, snapshot.source.cardId);
    for (const CombatAttack &attack : combat.getAttacks()) {
        if (attack.attackerPlayerId == sourceKey.first && attack.attackerCardId == sourceKey.second) {
            for (const QPair<int, int> &blocker : attack.blockers) {
                if (const Server_Card *c = cardAt(blocker.first, blocker.second)) {
                    snapshot.blockersOfSource.append(refOf(c));
                }
            }
        }
        if (attack.blockers.contains(sourceKey)) {
            if (const Server_Card *c = cardAt(attack.attackerPlayerId, attack.attackerCardId)) {
                snapshot.blockedBySource.append(refOf(c));
            }
        }
    }
    token->setCombatBlockSnapshot(snapshot);
}

namespace
{
void fillBlockPartnerFacts(rules::CardFacts &facts,
                           const Server_Card *card,
                           const Server_Card *source,
                           const CombatState &combat);
} // namespace

/// COMBAT-SELECTOR-PROPS: fills `blockingSource`, `blockedBySource` and `blockingTriggeredAttacker` on @p facts, the
/// facts of battlefield card @p card. Each stays unknown unless the reference it reads is a permanent on a battlefield
/// (a source that died or left combat has no entry to read) and the blocks are settled. @p triggerAttacker is the
/// attacker of an offered attack or block trigger, null for any other resolve.
void fillCombatRelations(rules::CardFacts &facts,
                         const Server_Card *card,
                         const Server_Card *source,
                         const Server_Card *triggerAttacker,
                         const CombatState &combat,
                         const Server_Player *you,
                         const QList<Server_Card *> *remembered,
                         const CombatBlockSnapshot *snapshot)
{
    auto onBattlefield = [](const Server_Card *c) {
        return serverrules::onBattlefield(c) && c->getZone()->getPlayer();
    };
    auto keyOf = [](const Server_Card *c) { return qMakePair(c->getZone()->getPlayer()->getPlayerId(), c->getId()); };
    if (!onBattlefield(card)) {
        return;
    }
    // `attackingYou`: the attack is aimed at "you" or at a planeswalker/battle you control (the defender player of an
    // attack on a permanent is its controller). Attackers are declared before blockers, so this is readable early.
    const Server_AbstractPlayer *youPlayer =
        you ? static_cast<const Server_AbstractPlayer *>(you)
            : (source && source->getZone() ? source->getZone()->getPlayer() : nullptr); // the resolving controller
    if (youPlayer) {
        const CombatAttack *attack = combat.findAttack(keyOf(card).first, keyOf(card).second);
        bool attackingYou = attack && attack->defenderPlayerId == youPlayer->getPlayerId();
        bool attackingYouKnown = true;
        // `attackedYouThisTurn` from the turn history's attack record (the key factsOf reads too).
        if (Server_Game *game = youPlayer->getGame(); game && game->getTurnHistory()) {
            const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
            const QSet<int> attacked =
                history->attackedPlayersBySource.value(qMakePair(card->getSerial(), card->getZoneChanges()));
            facts.combat.attackedYouThisTurnKnown = true;
            facts.combat.attackedYouThisTurn = attacked.contains(youPlayer->getPlayerId());
            // An attacker removed from combat is no longer in the live state, but the turn
            // history kept the declaration (`attackingYouOrYourPWLKI`). A truncated history may have lost it:
            // refuse rather than answer No.
            facts.attackingYouLkiKnown = !history->attackersTruncated || !attacked.isEmpty();
            facts.attackingYouLki = attacked.contains(youPlayer->getPlayerId());
        }
        facts.attackingYouKnown = attackingYouKnown;
        facts.attackingYou = attackingYou;
        facts.attackingYourPermanent = attackingYou && attack->defenderCardId >= 0;
    }
    // `dealtDamageToYouThisTurn`: the turn history's damage events name the source object and the damaged player.
    // A truncated history may have lost events, so it answers only where a hit was already found.
    if (youPlayer) {
        if (Server_Game *game = youPlayer->getGame(); game && game->getTurnHistory()) {
            const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
            const auto cardKey = qMakePair(card->getSerial(), card->getZoneChanges());
            bool dealt = false;
            bool dealtOpp = false;
            bool dealtCombatYou = false;
            for (const rules::TurnDamageEvent &event : history->damageEvents) {
                if (event.amount <= 0 || event.source != cardKey || event.recipientPlayerId < 0) {
                    continue;
                }
                if (event.combat && event.recipientPlayerId == youPlayer->getPlayerId()) {
                    dealtCombatYou = true;
                }
                if (event.recipientPlayerId == youPlayer->getPlayerId()) {
                    dealt = true;
                } else {
                    dealtOpp = true;
                }
            }
            if (dealtOpp || !history->damageTruncated) {
                facts.dealtDamageToOppKnown = true;
                facts.dealtDamageToOpp = dealtOpp;
            }
            if (dealt || !history->damageTruncated) {
                facts.dealtDamageToYouKnown = true;
                facts.dealtDamageToYou = dealt;
            }
            if (dealtCombatYou || !history->damageTruncated) {
                facts.dealtCombatDamageToYouKnown = true;
                facts.dealtCombatDamageToYouThisTurn = dealtCombatYou;
            }
        }
    }
    // `attackingSame`: attackers are declared before blockers, so this is readable early. A creature that isn't
    // attacking attacks nothing the source does; a source with no attack leaves nothing to compare with.
    {
        const CombatAttack *cardAttack = combat.findAttack(keyOf(card).first, keyOf(card).second);
        const CombatAttack *sourceAttack =
            onBattlefield(source) ? combat.findAttack(keyOf(source).first, keyOf(source).second) : nullptr;
        facts.combat.attackingSameKnown = !cardAttack || sourceAttack;
        facts.combat.attackingSame = cardAttack && sourceAttack &&
                                     cardAttack->defenderPlayerId == sourceAttack->defenderPlayerId &&
                                     cardAttack->defenderCardId == sourceAttack->defenderCardId;
    }
    if (!combat.getBlockersConfirmed() && !combat.getAttacks().isEmpty()) {
        return; // blockers are still being chosen
    }
    fillBlockPartnerFacts(facts, card, source, combat);
    if (onBattlefield(source)) {
        const CombatAttack *sourceAttack = combat.findAttack(keyOf(source).first, keyOf(source).second);
        facts.blockingSourceKnown = true;
        facts.blockingSource = sourceAttack && sourceAttack->blockers.contains(keyOf(card));
        const CombatAttack *cardAttack = combat.findAttack(keyOf(card).first, keyOf(card).second);
        facts.blockedBySourceKnown = true;
        facts.blockedBySource = cardAttack && cardAttack->blockers.contains(keyOf(source));
    } else if (snapshot) {
        // A cost sacrificed the source, so it has no combat entry to read any more; the pairs
        // copied onto the ability when it was activated answer instead. A pair names the card by player and id, so
        // the card's zoneChanges must still be the one recorded: a card that left and came back is a new object,
        // not the one that blocked.
        const auto matchesRef = [](const CombatBlockSnapshot::CardRef &ref, const Server_Card *c) {
            return c && c->getZone() && c->getZone()->getPlayer() &&
                   ref.playerId == c->getZone()->getPlayer()->getPlayerId() && ref.cardId == c->getId() &&
                   ref.zoneChanges == c->getZoneChanges();
        };
        facts.blockingSourceKnown = true;
        for (const CombatBlockSnapshot::CardRef &ref : snapshot->blockersOfSource) {
            facts.blockingSource = facts.blockingSource || matchesRef(ref, card);
        }
        facts.blockedBySourceKnown = true;
        for (const CombatBlockSnapshot::CardRef &ref : snapshot->blockedBySource) {
            facts.blockedBySource = facts.blockedBySource || matchesRef(ref, card);
        }
    }
    // `blockedThisTurn` reads the turn history's block record (buildFacts) and, while the combat is live, its
    // blockers. OR into the value: a record already made stays.
    for (const CombatAttack &attack : combat.getAttacks()) {
        if (attack.blockers.contains(keyOf(card))) {
            facts.blockedThisTurnKnown = true;
            facts.blockedThisTurn = true;
        }
    }
    const bool inCombat = !combat.getAttacks().isEmpty();
    // `blockingCreatureYouCtrl` (the attacker the card blocks is controlled by the resolving
    // player) and `blockingEnchanted` / `blockingEquipped` (the attacker is the card the source is attached to).
    // Both stay unknown outside combat, never a guess. In combat, a host on the battlefield with no attack entry is
    // blocked by nothing, so the card is a firm no.
    if (youPlayer && inCombat) {
        facts.combat.blockingYouCtrlKnown = true;
        for (const CombatAttack &attack : combat.getAttacks()) {
            if (attack.blockers.contains(keyOf(card))) {
                facts.combat.blockingYouCtrl =
                    facts.combat.blockingYouCtrl || attack.attackerPlayerId == youPlayer->getPlayerId();
            }
        }
    }
    if (inCombat && onBattlefield(source)) {
        if (const Server_Card *host = source->getParentCard(); onBattlefield(host)) {
            const CombatAttack *hostAttack = combat.findAttack(keyOf(host).first, keyOf(host).second);
            facts.combat.blockingAttachedSourceKnown = true;
            facts.combat.blockingAttachedSource = hostAttack && hostAttack->blockers.contains(keyOf(card));
        }
    }
    // The combat forms that name the cards an Effect remembered. A match is settled at once; a "no" needs every
    // remembered card to be on a battlefield so its combat entry can be read.
    if (remembered && !remembered->isEmpty()) {
        bool allReadable = true;
        bool blockingR = false;
        bool blockedByR = false;
        const CombatAttack *cardAttack = combat.findAttack(keyOf(card).first, keyOf(card).second);
        for (const Server_Card *r : *remembered) {
            if (!onBattlefield(r)) {
                allReadable = false;
                continue;
            }
            const CombatAttack *rAttack = combat.findAttack(keyOf(r).first, keyOf(r).second);
            blockingR = blockingR || (rAttack && rAttack->blockers.contains(keyOf(card)));
            blockedByR = blockedByR || (cardAttack && cardAttack->blockers.contains(keyOf(r)));
        }
        facts.blockingRememberedKnown = blockingR || allReadable;
        facts.blockingRemembered = blockingR;
        facts.blockedRememberedKnown = inCombat && (blockingR || allReadable);
        facts.blockedRemembered = blockingR;
        facts.blockedByRememberedKnown = inCombat && (blockedByR || allReadable);
        facts.blockedByRemembered = blockedByR;
    }
    if (onBattlefield(triggerAttacker)) {
        // An attacker that has left combat has no entry: unknown rather than "nothing blocks it".
        if (const CombatAttack *attack =
                combat.findAttack(keyOf(triggerAttacker).first, keyOf(triggerAttacker).second)) {
            facts.blockingTriggeredAttackerKnown = true;
            facts.blockingTriggeredAttacker = attack->blockers.contains(keyOf(card));
        }
    }
}

namespace
{
/// A battlefield card that has no computed P/T string yet has its printed P/T in @p power and
/// @p toughness. This adds what the server's recompute (recomputePtStatics) would on top of that, in its order:
/// an until-end-of-turn set P/T (layer 7b), +1/+1 and -1/-1 counters, until-end-of-turn pumps (7c) and a switch (7d).
/// Static P/T changes aren't added: the recompute alone knows when they apply. Off the battlefield, or while a
/// type/colour/keyword walk judges a selector (it sees printed values), nothing is added.
void applyCurrentPtChanges(const Server_Card *card, int &power, int &toughness)
{
    const Server_CardZone *zone = card->getZone();
    if (grantingTypes || keywordWalkRead() || card->getFaceDown() || !zone || zone->getName() != ZoneNames::TABLE ||
        !zone->getPlayer() || !zone->getPlayer()->getGame()) {
        return;
    }
    const Server_Game *game = zone->getPlayer()->getGame();
    const int playerId = zone->getPlayer()->getPlayerId();
    game->buffs().eotSetPtOf(playerId, card->getId(), power, toughness);
    int delta = 0;
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        const QString type = card->getCounterType(it.key());
        if (type == QLatin1String("+1/+1")) {
            delta += it.value();
        } else if (type == QLatin1String("-1/-1")) {
            delta -= it.value();
        }
    }
    int eotPower = 0;
    int eotToughness = 0;
    game->buffs().eotDeltaOf(playerId, card->getId(), eotPower, eotToughness);
    power += delta + eotPower;
    toughness += delta + eotToughness;
    if (game->buffs().eotPtSwitchesOf(playerId, card->getId()) % 2 == 1) {
        qSwap(power, toughness);
    }
}

/// Adds @p c's name(s) to @p out; leaves @p allKnown false if a face-up card's name cannot be read.
void appendCardName(const rules::CardScriptLibrary &library,
                    const Server_Card *c,
                    rules::CardFacts::NameRef &out,
                    bool &allKnown)
{
    const CardPublicIdentity identity = publicIdentityOf(c);
    if (!c || identity.nameless) {
        return; // CR 708.2: face-down cards have no name and share no name (CR 201.2)
    }
    if (!c->getCopyOf().isEmpty() || identity.name.isEmpty()) {
        allKnown = false;
        return;
    }
    const QString full = library.realName(identity.name);
    if (!out.names.contains(full)) {
        out.names.append(full);
    }
    if (splitAwayFromStack(library, c) && full.contains(QLatin1String(" // "))) {
        for (const QString &t : rules::splitTrimmed(full, QStringLiteral(" // "), Qt::KeepEmptyParts)) {
            if (!t.isEmpty() && !out.names.contains(t)) {
                out.names.append(t);
            }
        }
    }
}

bool isRoomPermanent(const rules::CardScriptLibrary &library, const Server_Card *perm)
{
    if (!perm || perm->getFaceDown() || perm->isOfferedTrigger()) {
        return false;
    }
    if (!perm->getManualTypes().isEmpty() && perm->getTokenScript().isEmpty() && perm->getCopyOf().isEmpty()) {
        return perm->getManualTypes().contains(QStringLiteral("Room"));
    }
    if (const rules::CardFace *face = printedFaceOf(library, perm)) {
        return face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Room"));
    }
    const QString lookupName = perm->getCopyOf().isEmpty() ? perm->getName() : perm->getCopyOf();
    if (const auto lookup = library.find(lookupName); lookup && lookup.script) {
        for (const rules::CardFace &face : lookup.script->faces) {
            if (face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Room"))) {
                return true;
            }
        }
    }
    return false;
}

bool isNonTokenPermanent(const rules::CardScriptLibrary &library, const Server_Card *perm, bool &tokenKnown)
{
    if (!perm || perm->getFaceDown()) {
        tokenKnown = true; // face-down permanent is nameless anyway (CR 708.2)
        return false;
    }
    if (!perm->getTokenScript().isEmpty() || perm->getDestroyOnZoneChange()) {
        tokenKnown = true;
        return false;
    }
    if (printedFaceOf(library, perm) || splitAwayFromStack(library, perm)) {
        tokenKnown = true;
        return true;
    }
    tokenKnown = false;
    return false;
}

void fillTypeRefFromFacts(const rules::CardFacts &src, bool cardMutable, rules::CardFacts::CreatureTypeRef &out)
{
    out.known = src.typesKnown;
    out.typesMutable = src.typesMutable || cardMutable;
    out.changeling = src.changeling;
    out.types = src.types;
}

/// The reference's colours for `SharesColorWith <ref>`; a card whose colours can't be read leaves it unknown.
void fillColorRefFromFacts(const rules::CardFacts &src, rules::CardFacts::ColorRef &out)
{
    out.known = src.colorsKnown;
    if (!src.colorsKnown) {
        return;
    }
    for (const QString &color : src.colors) {
        if (!out.colors.contains(color)) {
            out.colors.append(color);
        }
    }
}

bool anyKeywordGrantOnBoard(Server_Game *game, const rules::CardScriptLibrary &library)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && cache->hasKeywordGrant) {
        return *cache->hasKeywordGrant;
    }
    auto finish = [cache](bool found) {
        if (cache) {
            cache->hasKeywordGrant = found;
        }
        return found;
    };
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (!buff.addKeywords.isEmpty() || !buff.controllerTurnKeywords.isEmpty() || !buff.removeKeywords.isEmpty()) {
            return finish(true);
        }
    }
    if (!effectStaticSources(game, library).isEmpty()) {
        return finish(true);
    }
    for (const Server_Player *player : livePlayers(game)) {
        for (const char *name : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::COMMAND}) {
            const Server_CardZone *zone = player->getZones().value(name);
            for (const Server_Card *source : zone ? zone->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *face =
                    (source->getFaceDown() || !exists(source)) ? nullptr : textBoxFaceOf(library, source);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &line : face->statics) {
                    if (rules::RulesSupportLinkSpec(line).hasAddKeyword() ||
                        rules::RulesSupportLinkSpec(line).hasAddStaticAbility()) {
                        return finish(true);
                    }
                }
            }
        }
    }
    return finish(false);
}

bool cardMayHaveCounterKeywords(const Server_Card *card)
{
    static const QSet<QString> names = {
        QStringLiteral("flying"),     QStringLiteral("first strike"), QStringLiteral("double strike"),
        QStringLiteral("deathtouch"), QStringLiteral("decayed"),      QStringLiteral("exalted"),
        QStringLiteral("haste"),      QStringLiteral("hexproof"),     QStringLiteral("indestructible"),
        QStringLiteral("lifelink"),   QStringLiteral("menace"),       QStringLiteral("reach"),
        QStringLiteral("shadow"),     QStringLiteral("trample"),      QStringLiteral("vigilance"),
    };
    for (const QString &type : card->getCounterTypes()) {
        if (names.contains(type.trimmed().toLower())) {
            return true;
        }
    }
    return false;
}

/// `TriggeredCard` / `TriggeredAttacker` / `TriggeredNewCard` / `TriggeredTarget` say whether @p card IS the
/// offered trigger's object. Overlaid after the caches (which know nothing of the resolving trigger), on every
/// facts a selector can read, the BoardView's included.
void overlayTriggeredObjects(rules::CardFacts &facts, const Server_Card *card)
{
    const TriggeredObjectsScope *objects = TriggeredObjectsScope::current();
    if (!objects) {
        return;
    }
    if (objects->triggeredCard) {
        facts.triggeredCardObject.known = true;
        facts.triggeredCardObject.isObject = objects->triggeredCard == card;
    }
    if (objects->triggeredAttackerKnown) {
        facts.triggeredAttackerObject.known = true;
        facts.triggeredAttackerObject.isObject = objects->triggeredAttacker && objects->triggeredAttacker == card;
    }
    if (objects->triggeredNewCard) {
        facts.triggeredNewCardObject.known = true;
        facts.triggeredNewCardObject.isObject = objects->triggeredNewCard == card;
    }
    if (objects->triggeredTargetKnown) {
        facts.triggeredTargetObject.known = true;
        facts.triggeredTargetObject.isObject = objects->triggeredTarget && objects->triggeredTarget == card;
    }
    if (objects->xValue) {
        facts.xValue = objects->xValue; // the trigger's count value, for `cmcEQX`-style tests
    }
    // `TriggeredProduced`: the mana the triggering tap produced (unknown for every other event).
    if (objects->producedKnown) {
        facts.triggeredProducedManaKnown = true;
        facts.mutableCold().triggeredProducedMana = objects->producedMana;
    }
    // `TriggeredCards`: the card is one of the ChangesZoneAll trigger's batch cards.
    if (objects->triggeredCardsKnown) {
        facts.triggeredCardsKnown = true;
        for (const Server_Card *batchCard : objects->triggeredCards) {
            if (batchCard == card) {
                facts.isTriggeredCardsMember = true;
                break;
            }
        }
    }
}

/// The hidden keywords a card's own Continuous static adds to it in the zone it is in (`Pardic
/// Firecat`: "CARDNAME count as Flame Burst." while in a graveyard). Only self-affecting, ungated graveyard grants
/// are read; a grant from another card stays manual.
QStringList selfHiddenKeywordsInZone(const rules::CardScriptLibrary &library,
                                     const Server_Card *card,
                                     const rules::CardFacts &facts,
                                     const QString &zoneName)
{
    QStringList out;
    const rules::CardFace *face = printedFaceOf(library, card);
    if (!face) {
        return out;
    }
    rules::CardFacts self = facts;
    self.isSource = true; // `Affected$ Card.Self` names the static's own source
    for (const rules::ScriptAbility &ability : face->statics) {
        if (!rules::RulesSupportLinkSpec(ability).hasAddHiddenKeyword() || !rules::effectZoneNames(ability, zoneName)) {
            continue;
        }
        const rules::ZoneKeywordGrant grant = rules::ZoneKeywordGrant::parse(ability);
        if (!grant.supported() || grant.condition.conditional || grant.hiddenKeywords.isEmpty() ||
            grant.affected.matches(self) != rules::Match::Yes) {
            continue;
        }
        for (const QString &keyword : grant.hiddenKeywords) {
            if (!out.contains(keyword)) {
                out.append(keyword);
            }
        }
    }
    return out;
}

/// One static on the board that can give or take an activated or mana ability.
struct AbilityChange
{
    const Server_Player *player = nullptr;
    const Server_Card *source = nullptr;
    const rules::CardFace *face = nullptr;
    rules::ScriptAbility ability;
    std::shared_ptr<const rules::AbilityChangeSpec> spec; ///< the line as parsed; never null
    std::shared_ptr<const EffectStaticSource> effect;     ///< set when the line is an Effect's
    bool uncertain = false; ///< the source, the line or a choice it needs can't be decided
    quint64 timestamp = 0;
};

struct AbilityChanges
{
    QList<AbilityChange> lines;
};

/// Set while a grant's selector or gate is being judged for these facts. The facts read meanwhile answer Unknown to
/// the ability predicates when anything on the board changes abilities, so the read can't loop.
thread_local bool judgingAbilityChanges = false;

struct AbilityChangesGuard
{
    SettledWalkBit settled{kJudgingAbilityChangesBit};
    rules::ScopedValue<bool> judging{judgingAbilityChanges, true};
};

/// False when the line's text alone keeps it off @p card, whose current facts are @p facts.
bool mayReach(const AbilityChange &change, const Server_Card *card, const rules::CardFacts &facts)
{
    if (!change.effect && change.spec->pointer == rules::AbilityChangeSpec::Source) {
        return change.source == card;
    }
    if (!change.effect && change.spec->pointer == rules::AbilityChangeSpec::Host) {
        return change.source->getParentCard() == card;
    }
    // A line that changes types may be why the card has no such type any more.
    return change.spec->landTypes || change.spec->cardTypes.isEmpty() || !facts.typesKnown || facts.typesMutable ||
           std::any_of(change.spec->cardTypes.cbegin(), change.spec->cardTypes.cend(),
                       [&facts](const QString &type) { return facts.types.contains(type); });
}

AbilityChange abilityChangeOf(const ContinuousStatic &line, std::shared_ptr<const rules::AbilityChangeSpec> spec)
{
    AbilityChange change;
    change.player = line.player;
    change.source = line.source;
    change.face = line.face;
    change.ability = *line.ability;
    change.spec = std::move(spec);
    if (line.effect) {
        change.effect = std::make_shared<EffectStaticSource>(*line.effect);
    }
    // A type was chosen as the source entered, but the server doesn't know which.
    change.uncertain = line.uncertain || (change.spec->chosenLandType && line.source->getChosenType().isEmpty());
    change.timestamp = line.timestamp;
    return change;
}

/// Whether an Animate made @p card a basic land type in place of its land types: it lost the abilities its text gave
/// it (CR 305.7), as losesIntrinsicAbilities says of a static.
bool buffSetsBasicLandType(const EndOfTurnBuff &buff)
{
    static const QStringList basics = {QStringLiteral("Plains"), QStringLiteral("Island"), QStringLiteral("Swamp"),
                                       QStringLiteral("Mountain"), QStringLiteral("Forest")};
    return buff.removeLandTypes && std::any_of(basics.cbegin(), basics.cend(),
                                               [&buff](const QString &basic) { return buff.addTypes.contains(basic); });
}

/// CR 305.7 for the sources: a permanent made a basic land type has lost the static the line is, so the line grants
/// nothing. typeGrantsOf doesn't know that (Urborg under Blood Moon), so such a line that changes land types leaves
/// the lands it names undecided. So does a land that may have lost its statics to a RemoveNonManaAbilities$.
void judgeSources(Server_Game *game, const rules::CardScriptLibrary &library, QList<AbilityChange> &lines)
{
    const auto any = [&lines](bool rules::AbilityChangeSpec::*flag) {
        return std::any_of(lines.cbegin(), lines.cend(), [flag](const auto &line) { return (*line.spec).*flag; });
    };
    const QList<EndOfTurnBuff> buffs = game->buffs().getEotBuffs();
    const bool drops = any(&rules::AbilityChangeSpec::dropsNonMana);
    if (!drops && !any(&rules::AbilityChangeSpec::landTypes) &&
        std::none_of(buffs.cbegin(), buffs.cend(), buffSetsBasicLandType)) {
        return;
    }
    QSet<const Server_Card *> lost;
    bool typesInDoubt = false; // a land-type line that shouldn't apply may be what took another source's text
    for (AbilityChange &line : lines) {
        const Server_CardZone *zone = line.source->getZone();
        if (line.effect || !zone || !zone->getPlayer() || zone->getName() != ZoneNames::TABLE) {
            continue;
        }
        const int playerId = zone->getPlayer()->getPlayerId();
        if (losesIntrinsicAbilities(library, line.source) ||
            std::any_of(buffs.cbegin(), buffs.cend(), [&](const EndOfTurnBuff &buff) {
                return buff.targetPlayerId == playerId && buff.targetCardId == line.source->getId() &&
                       buffSetsBasicLandType(buff);
            })) {
            lost.insert(line.source);
            typesInDoubt = typesInDoubt || line.spec->landTypes;
        } else if (drops && !line.spec->dropsNonMana &&
                   factsOf(library, line.source, false).types.contains(QLatin1String("Land"))) {
            line.uncertain = true;
        }
    }
    const auto isLost = [&lost](const AbilityChange &line) { return !line.effect && lost.contains(line.source); };
    if (!typesInDoubt) {
        lines.removeIf(isLost); // none of them changes land types
        return;
    }
    for (AbilityChange &line : lines) {
        line.uncertain = line.uncertain || isLost(line);
    }
}

/// The lines on the board that change abilities, parsed once per BoardEvalScope.
std::shared_ptr<const AbilityChanges>
abilityChangesOn(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && cache->parsedAbilityChanges) {
        return std::static_pointer_cast<const AbilityChanges>(cache->parsedAbilityChanges);
    }
    auto built = std::make_shared<AbilityChanges>();
    ContinuousWalk(game, library, card).forEach([&](const ContinuousStatic &line) {
        if (line.effect && line.effect->scopedTo) {
            return; // bound to one spell on the stack, so not a line to share between cards
        }
        if (auto spec = rules::cachedAbilityChange(*line.face, *line.ability)) {
            built->lines.append(abilityChangeOf(line, std::move(spec)));
        }
    });
    judgeSources(game, library, built->lines);
    if (cache) {
        cache->parsedAbilityChanges = built;
    }
    return built;
}

/// Whether @p change reaches @p card now: Unknown when its selector, its gate or its source can't be decided.
rules::Match abilityChangeReaches(const AbilityChange &change,
                                  ContinuousWalk &walk,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *card,
                                  const Server_CardZone *zone)
{
    const bool youControl = zone->getPlayer() == change.player;
    rules::CardFacts facts = factsOf(library, card, youControl, change.source == card,
                                     change.source->getParentCard() == card, change.source, change.spec->needKeywords);
    if (zone->getName() != ZoneNames::TABLE) {
        facts.offBattlefield = true;
        if (zone->getName() != ZoneNames::STACK) {
            facts.ownerKnown = true; // it is in its owner's zone
            facts.youOwn = youControl;
        }
    }
    if (change.effect) {
        markRemembered(facts, *change.effect, card);
    }
    rules::Match reaches = change.spec->affected.matches(facts);
    if (reaches == rules::Match::No) {
        return change.spec->affected.isSupported() ? rules::Match::No : rules::Match::Unknown;
    }
    if (change.spec->condition.conditional && change.spec->condition.isSupported()) {
        const rules::Match gate = walk.gate({change.player, change.source, change.face, &change.ability,
                                             change.effect.get(), change.uncertain, change.timestamp},
                                            change.spec->condition);
        if (gate == rules::Match::No) {
            return rules::Match::No;
        }
        if (gate == rules::Match::Unknown) {
            reaches = rules::Match::Unknown;
        }
    }
    return change.spec->readable && !change.uncertain ? reaches : rules::Match::Unknown;
}

rules::AbilityFacts abilityFactsIn(const rules::CardFacts &facts)
{
    rules::AbilityFacts abilities;
    abilities.hasMana = facts.hasManaAbility;
    abilities.manaKnown = facts.manaFactsKnown;
    abilities.produced = facts.producedMana;
    abilities.producedKnown = facts.producedManaKnown;
    abilities.hasActivated = facts.hasActivatedAbility;
    abilities.hasOther = facts.hasOtherActivatedAbility;
    abilities.askingLines = facts.hasActivatedAbility && !facts.hasOtherActivatedAbility ? 1 : 0;
    abilities.hasTap = facts.hasTapAbility;
    abilities.hasNonTap = facts.hasNonTapActivatedAbility;
    abilities.hasExhaust = facts.hasExhaustAbility;
    abilities.activatedKnown = facts.activatedAbilitiesKnown;
    return abilities;
}

/// The abilities @p card has now: @p printed holds what it prints plus its land types' intrinsic abilities, and this
/// adds what the board gives and takes. What can't be decided leaves the matching answer unknown.
rules::AbilityFacts currentAbilityFacts(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Card *card,
                                        const rules::CardFacts &printed)
{
    const QStringList &types = printed.types;
    rules::AbilityFacts facts = abilityFactsIn(printed);
    const Server_CardZone *zone = card->getZone();
    const bool onTable = zone->getName() == ZoneNames::TABLE;
    const int playerId = zone->getPlayer()->getPlayerId();
    const QString zoneWord = affectedZoneWordOf(zone->getName());
    const AbilityLoss loss = abilityLossOf(game, library, card);

    bool textLost = losesIntrinsicAbilities(library, card);
    bool uncertain = loss.kind == AbilityLossKind::Unknown;
    QList<const EndOfTurnBuff *> ownBuffs;
    bool nestedGrant = false;
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        const QStringList statics = grantedLinesOf(buff, GrantedLineKind::Statics);
        if (!statics.isEmpty()) {
            const auto lookup = library.find(buff.sourceName);
            if (lookup) {
                const int index = lookup.script->faceIndex(buff.sourceName);
                const rules::CardFace &face = lookup.script->faces[index >= 0 ? index : lookup.face];
                for (const QString &name : statics) {
                    nestedGrant =
                        nestedGrant || rules::changesAbilityFacts(face, rules::grantedAbilityLine(face, name));
                }
            }
        }
        if (!onTable || buff.targetPlayerId != playerId || buff.targetCardId != card->getId()) {
            continue;
        }
        ownBuffs.append(&buff);
        textLost = textLost || buffSetsBasicLandType(buff);
        // RemoveThisAbility$ or a Debuff may have taken one of the abilities found on the card.
        uncertain = uncertain || buff.removedAbilityIndex >= 0 ||
                    std::any_of(buff.removeKeywords.cbegin(), buff.removeKeywords.cend(), [](const QString &keyword) {
                        return rules::keywordAbility(keyword) != rules::KeywordAbility::None;
                    });
    }
    if (loss.kind == AbilityLossKind::Lost) {
        facts = rules::AbilityFacts::none();
    } else if (textLost) {
        facts = rules::AbilityFacts::none();
        facts.addLandTypes(types);
    }

    // Judged before anything is granted: an undecided type change can take the card's own abilities away.
    struct Reached
    {
        const AbilityChange *change;
        rules::Match match;
    };
    QList<Reached> reached;
    // Two changes of its land types, one of which takes types away: which comes last (CR 613.7) and which depends on
    // the other (CR 613.8) decide the result, and typeGrantsOf goes by seat.
    int landSteps = 0;
    bool stepTakes = false;
    for (const TypeGrantStep &step : typeGrantsOf(library, card)) {
        const bool takes =
            step.removesLand || step.removal.cardTypes || step.removal.words.contains(QLatin1String("Land"));
        stepTakes = stepTakes || takes;
        landSteps += takes || rules::namesLandType(step.types) ? 1 : 0;
    }
    int landLines = 0;
    bool lineTakes = false;
    ContinuousWalk walk(game, library, card);
    const std::shared_ptr<const AbilityChanges> changes = abilityChangesOn(game, library, card);
    for (const AbilityChange &change : changes->lines) {
        nestedGrant = nestedGrant || change.spec->nested;
        if (!change.spec->zones.names(zoneWord) || !mayReach(change, card, printed)) {
            continue;
        }
        GrantedSurvival survival = GrantedSurvival::Survives;
        if (onTable || loss.kind != AbilityLossKind::None) {
            const bool sameLine = !change.effect && rules::RulesSupportLinkSpec(change.ability).hasRemoveAllAbilities();
            survival = grantedSurvives(loss, change.timestamp, sameLine);
        }
        if (survival == GrantedSurvival::Lost && !change.spec->landTypes) {
            continue;
        }
        rules::Match match = abilityChangeReaches(change, walk, library, card, zone);
        if (match == rules::Match::No) {
            continue;
        }
        if (change.spec->landTypes) {
            uncertain = uncertain || match == rules::Match::Unknown;
            ++landLines;
            lineTakes = lineTakes || rules::takesLandTypes(change.ability);
        }
        if (survival == GrantedSurvival::Lost) {
            continue;
        }
        if (survival == GrantedSurvival::Unknown) {
            match = rules::Match::Unknown;
        }
        reached.append({&change, match});
    }
    if (uncertain || (landSteps > 1 && stepTakes) || (landLines > 1 && lineTakes)) {
        uncertain = true;
        facts = rules::AbilityFacts{};
    }
    if (nestedGrant) {
        facts.addUnread();
    }

    bool gains = false;
    bool dropsNonMana = false;
    for (const Reached &entry : reached) {
        const bool certain = entry.match == rules::Match::Yes;
        for (const QString &name : entry.change->spec->abilities) {
            facts.addLine(*entry.change->face, rules::grantedAbilityLine(*entry.change->face, name), certain);
        }
        for (const QString &keyword : entry.change->spec->keywords) {
            facts.addKeyword(keyword, certain);
        }
        gains = gains || entry.change->spec->gains;
        dropsNonMana = dropsNonMana || entry.change->spec->dropsNonMana;
    }
    if (gains) {
        // gainedAbilitiesOf lists the ones it is sure of and says nothing about the rest.
        facts.addUnread();
        if (loss.kind == AbilityLossKind::None) {
            for (const GainedAbility &gained : gainedAbilitiesOf(game, library, card)) {
                facts.addLine(*gained.face, gained.line);
            }
        }
    }
    for (const EndOfTurnBuff *buff : ownBuffs) {
        const GrantedSurvival survival = grantedSurvives(loss, buff->timestamp, buff->removeAllAbilities);
        if (survival == GrantedSurvival::Lost) {
            continue;
        }
        const bool certain = survival == GrantedSurvival::Survives;
        for (const QString &keyword : buff->addKeywords) {
            facts.addKeyword(keyword, certain);
        }
        if (game->turn().getActivePlayer() == buff->targetPlayerId) {
            for (const QString &keyword : buff->controllerTurnKeywords) {
                facts.addKeyword(keyword, certain);
            }
        }
    }
    if (onTable) {
        for (const LiveGrantedLine &granted : liveGrantedLines(game, card, GrantedLineKind::Abilities)) {
            const EndOfTurnBuff *buff = granted.buff;
            const auto lookup = library.find(buff->sourceName);
            if (!lookup) {
                facts.addUnread();
                continue;
            }
            const int index = lookup.script->faceIndex(buff->sourceName);
            const rules::CardFace &face = lookup.script->faces[index >= 0 ? index : lookup.face];
            for (const QString &name : granted.lines) {
                facts.addLine(face, rules::grantedAbilityLine(face, name), granted.certain);
            }
        }
    }
    if (dropsNonMana) {
        // The facts don't say which activated abilities are the mana ones, nor which are newer than the removal:
        // only a basic land type's own ability is sure to be left.
        facts.dropActivated();
        if (!uncertain && loss.kind == AbilityLossKind::None) {
            facts.addLandTypes(types);
        }
    }
    return facts;
}

/// Whether something on the board may change the type of mana a permanent makes (Contamination, Damping Sphere): then
/// what a card's own text says it produces decides nothing (CR 106.7). Too broad on purpose (which permanents, and
/// whether the line works now, is not read); a line that only multiplies the mana doesn't count.
bool manaTypeMayBeReplaced(Server_Game *game, const rules::CardScriptLibrary &library)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && cache->manaTypeReplaced) {
        return *cache->manaTypeReplaced;
    }
    const auto changesType = [](const rules::CardFace &face, const rules::ScriptAbility &line) {
        if (line.api != QLatin1String("ProduceMana")) {
            return false;
        }
        const rules::ReplacementSpec::ManaProduce produce = rules::cachedReplacementSpec(face, line).manaProduce();
        return !produce.bodyRead || produce.needsChoice || produce.chooseAny || produce.type >= 0 || produce.color >= 0;
    };
    // Its own lines, or ones a static of it grants (AddReplacementEffect$).
    const auto printsOne = [&](const rules::CardFace &face) {
        for (const rules::ScriptAbility &line : face.replacements) {
            if (changesType(face, line)) {
                return true;
            }
        }
        for (const rules::ScriptAbility &line : face.statics) {
            for (const char *key : {"AddReplacementEffect", "AddReplacementEffects"}) {
                for (const QString &name : rules::splitTrimmed(
                         rules::RulesSupportLinkSpec(line).named(QLatin1String(key)), QStringLiteral(" & "))) {
                    if (changesType(face, rules::ScriptAbility::parse(face.svars.value(name)))) {
                        return true;
                    }
                }
            }
        }
        return false;
    };
    const auto search = [&] {
        for (const Server_Player *player : livePlayers(game)) {
            for (const char *name : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
                const Server_CardZone *zone = player->getZones().value(name, nullptr);
                for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                    const rules::CardFace *face = card->getFaceDown() ? nullptr : printedFaceOf(library, card);
                    if (face && printsOne(*face)) {
                        return true;
                    }
                }
            }
        }
        // Read from the records themselves: effectReplacementSources also judges granted lines, which reads facts and
        // would come back here.
        for (const EffectStatic &effect : game->getEffectStatics()) {
            if (effect.replacements.isEmpty()) {
                continue;
            }
            const Server_Card *source = effectSourceCard(game, effect);
            const rules::CardFace *face = source ? textBoxFaceOf(library, source) : nullptr;
            if (face && std::any_of(effect.replacements.cbegin(), effect.replacements.cend(), [&](const QString &name) {
                    return changesType(*face, rules::ScriptAbility::parse(face->svars.value(name)));
                })) {
                return true;
            }
        }
        return false;
    };
    const bool found = search();
    if (cache) {
        cache->manaTypeReplaced = found;
    }
    return found;
}

void setAbilityFacts(rules::CardFacts &facts, const rules::AbilityFacts &abilities)
{
    facts.hasManaAbility = abilities.hasMana;
    facts.manaFactsKnown = abilities.manaKnown;
    facts.producedMana = abilities.produced;
    facts.producedManaKnown = abilities.producedKnown;
    facts.hasActivatedAbility = abilities.hasActivated;
    facts.hasOtherActivatedAbility = abilities.hasOther;
    facts.hasTapAbility = abilities.hasTap;
    facts.hasNonTapActivatedAbility = abilities.hasNonTap;
    facts.hasExhaustAbility = abilities.hasExhaust;
    facts.activatedAbilitiesKnown = abilities.activatedKnown;
}

/// Set while a card is read outside any BoardEvalScope: the short scope opened for that one read must not make
/// attachPowerExtremes build a whole board, which such a read never did. The other facts are those of a scoped read.
thread_local bool unscopedAbilityRead = false;

/// Set while livePartnerOf reads both cards of a pair, which count as paired until it knows better.
thread_local bool checkingPair = false;

/// A walk that decides what the board grants or takes is running: judging the same lines again could loop.
bool insideAbilityWalk()
{
    if (grantingTypes || abilityLossWalkActive()) {
        return true;
    }
    noteWalkRead(kKeywordWalkBit | kJudgingAbilityChangesBit);
    return judgingAbilityChanges || keywordWalkActive();
}

void applyGrantsAndLosses(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          rules::CardFacts &facts)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    const bool shareResult = cache && !CastPreviewOverlay::isOverlaid(card);
    // Asked of the scope's index, not the cache, so the answer is the same with the cache off.
    if (const BoardEvalCache *index = scopeStaticIndex(game, library);
        index && !index->anyAbilityChange && !index->anyRemoveAllAbilities) {
        return; // the usual board: what the card prints is what it has
    }
    if (insideAbilityWalk()) {
        setAbilityFacts(facts, {});
        return;
    }
    // Taken before the guard below is set, so the answer is kept under the key it is looked up by.
    const FactsKey key = factsKey(card);
    const WalkReads reads;
    if (shareResult) {
        if (const rules::AbilityFacts *kept = cache->abilityFacts.find(key)) {
            setAbilityFacts(facts, *kept);
            return;
        }
        // Only a RemoveAllAbilities$ is around, and it doesn't reach this card.
        if (!cache->anyAbilityChange && abilityLossOf(game, library, card).kind == AbilityLossKind::None) {
            return;
        }
    }
    const AbilityChangesGuard guard;
    if (cache && game->buffs().getEotBuffs().isEmpty() &&
        abilityLossOf(game, library, card).kind == AbilityLossKind::None) {
        const std::shared_ptr<const AbilityChanges> changes = abilityChangesOn(game, library, card);
        if (std::none_of(changes->lines.cbegin(), changes->lines.cend(), [&](const AbilityChange &change) {
                return change.spec->nested || mayReach(change, card, facts);
            })) {
            return; // every such line is about other cards
        }
    }
    const KeepableRead keepable;
    const rules::AbilityFacts current = currentAbilityFacts(game, library, card, facts);
    if (shareResult && keepable.keep()) {
        cache->abilityFacts.insert(key, current, reads.bits());
    }
    setAbilityFacts(facts, current);
}

/// One read of a card with no BoardEvalScope around it: opens a scope for just that read, so the statics that reach the
/// card are indexed and judged once. Does nothing more inside an open scope.
class UnscopedReadScope
{
public:
    UnscopedReadScope(Server_Game *game, const rules::CardScriptLibrary &library) : before(unscopedAbilityRead)
    {
        unscopedAbilityRead = before || !evalScopeOpen(game, library);
        scope.emplace(game, library, BoardEvalScope::Origin::UnscopedRead);
    }
    ~UnscopedReadScope()
    {
        unscopedAbilityRead = before;
    }
    UnscopedReadScope(const UnscopedReadScope &) = delete;
    UnscopedReadScope &operator=(const UnscopedReadScope &) = delete;

private:
    bool before;
    std::optional<BoardEvalScope> scope;
};

/// True while a ContinuousWalk is deciding `IsGoaded` for a card: its Affected$ reads build facts for that card
/// again, and those nested fills must neither read nor write the per-command caches (see BoardEvalCache).
thread_local bool goadFillActive = false;

/// See factsBuiltCount().
thread_local quint64 factsBuilt = 0;
/// See boardsBuiltCount().
thread_local quint64 boardsBuilt = 0;

struct GoadFillGuard
{
    rules::ScopedValue<bool> filling{goadFillActive, true};
};

/// Whether any static or effect on the board is a `Goad$` line (or may grant one). Worked out once per evaluation
/// cache. A board with no goad pays no ContinuousWalk per facts read, whatever other statics are granted there.
bool boardMayGoad(Server_Game *game, const rules::CardScriptLibrary &library)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && cache->anyGoadStatic) {
        return *cache->anyGoadStatic;
    }
    const bool found = boardStaticMayCarry(game, library, QStringLiteral("Goad"));
    if (cache) {
        cache->anyGoadStatic = found;
    }
    return found;
}

/// Turns the printed ability facts in @p facts into the current ones. Kept out of the base-facts caches, which hold
/// what the card prints: this answer has its own cache, and none is kept while a walk is judging a selector.
void applyAbilityChanges(const rules::CardScriptLibrary &library, const Server_Card *card, rules::CardFacts &facts)
{
    const Server_CardZone *zone = card->getZone();
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects() || card->isOfferedTrigger() || card->getFaceDown()) {
        return;
    }
    if (!evalScopeOpen(game, library) && insideAbilityWalk()) {
        // Whether anything changes abilities would take a board index per card here, and these walks read many.
        setAbilityFacts(facts, {});
        return;
    }
    const UnscopedReadScope readScope(game, library);
    applyGrantsAndLosses(game, library, card, facts);
    if ((facts.producedManaKnown || !facts.producedMana.isEmpty()) && manaTypeMayBeReplaced(game, library)) {
        facts.producedMana.clear();
        facts.producedManaKnown = false;
    }
}

/// readHost is false when the facts are those of an attachment's host: a host's own host is never read, so a pair of
/// permanents attached to each other can't loop.
rules::CardFacts buildFacts(const rules::CardScriptLibrary &library,
                            const Server_Card *card,
                            bool youControl,
                            bool isSource,
                            bool sourceAttachedTo,
                            const Server_Card *source,
                            bool readHost,
                            const bool *knownTypesMutable = nullptr,
                            bool needKeywords = true,
                            bool youControlKnown = true,
                            int sourceZoneChanges = -1)
{
    rules::CardFacts facts;
    const KeepableRead keepable;
    const FactsKey key = factsKey(card);
    const WalkReads reads;
    BoardEvalCache *noHostCache =
        (!readHost && !source && !youControl && !sourceAttachedTo && !grantingTypes && !judgingAbilityChanges &&
         !goadFillActive && !keywordWalkActive() && !abilityLossWalkActive() && !RefCardsScope::current() &&
         !TriggeredObjectsScope::current())
            ? activeEvalCache(library, card)
            : nullptr;
    if (noHostCache) {
        if (const rules::CardFacts *kept = noHostCache->sourceFactsNoHost.find(key)) {
            rules::CardFacts copy = *kept;
            copy.isSource = isSource;
            return copy;
        }
    }
    const CardPublicIdentity publicIdentity = publicIdentityOf(card);
    const bool usePrintedKw = !needKeywords || keywordWalkActive();
    // While a SetName$ line's Affected$ is matched the name isn't resolved yet (readNameStatics is skipped), so those
    // facts must neither be read from nor written to the base cache: they would hand the printed name to later reads.
    BoardEvalCache *baseCache = (readHost && !abilityLossWalkActive() && !goadFillActive && !matchingNameStatic)
                                    ? activeEvalCache(library, card)
                                    : nullptr;
    // A type walk's facts (printed types) are kept apart by the walk state in factsKey().
    WalkCache<rules::CardFacts> *baseMap =
        baseCache ? (usePrintedKw ? &baseCache->baseFactsPrintedKw : &baseCache->baseFactsFullKw) : nullptr;
    bool baseHit = false;
    if (baseMap) {
        if (const rules::CardFacts *kept = baseMap->find(key)) {
            facts = *kept;
            baseHit = true;
        }
    }
    // The control relation must be set before any selector this build evaluates (a type grant's Affected$, a
    // colour static's) reads YouCtrl / OppCtrl on these facts: otherwise an unresolved "you" looks like a firm No.
    facts.youControl = youControl;
    facts.youControlKnown = youControlKnown;
    if (!baseHit) {
        ++factsBuilt;
        // `IsGoaded`: a goad buff on the creature (Goad effect, until the goader's next turn) or a live `Goad$ True`
        // static whose gate and affected set are Yes, read through the same ContinuousWalk as goadedCreatures. A
        // line that can't be read for certain leaves the fact unknown when nothing else goads the card. The walk's
        // own Affected$ read builds facts for this card again: while goadFillActive that nested fill answers only
        // from the buff, reads no cache and writes none (so it never stores a partial answer).
        if (card->getZone() && card->getZone()->getPlayer() && card->getZone()->getPlayer()->getGame() &&
            card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            Server_Game *game = card->getZone()->getPlayer()->getGame();
            const int controllerId = card->getZone()->getPlayer()->getPlayerId();
            bool goaded = false;
            for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
                if (buff.goadedBy >= 0 && buff.targetPlayerId == controllerId && buff.targetCardId == card->getId()) {
                    goaded = true;
                    break;
                }
            }
            if (goadFillActive) {
                facts.combat.goadedKnown = goaded;
                facts.combat.goaded = goaded;
            } else {
                bool unreadable = false;
                if (!goaded && !card->getFaceDown() && exists(card) && boardMayGoad(game, library)) {
                    const GoadFillGuard guard;
                    ContinuousWalk walk(game, library, card);
                    walk.forEach(
                        [&](const ContinuousStatic &line) {
                            if (goaded || !rules::RulesSupportLinkSpec(*line.ability).hasGoad() || !line.player) {
                                return;
                            }
                            const rules::GoadStatic goad = rules::cachedGoadStatic(*line.face, *line.ability);
                            if (!goad.supported()) {
                                unreadable = true;
                                return;
                            }
                            if (goad.condition.conditional) {
                                const rules::Match gate = walk.gate(line, goad.condition);
                                if (gate != rules::Match::Yes) {
                                    unreadable = unreadable || gate == rules::Match::Unknown;
                                    return;
                                }
                            }
                            const rules::Match affected = walk.affects(line, goad.affected);
                            if (affected == rules::Match::Yes) {
                                goaded = true;
                            } else if (affected == rules::Match::Unknown) {
                                unreadable = true;
                            }
                        },
                        QStringLiteral("Goad"));
                }
                facts.combat.goadedKnown = goaded || !unreadable;
                facts.combat.goaded = goaded;
            }
        }
        facts.tapped = card->getTapped();
        facts.onStackZone = card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK);
        facts.abilityOnStack = facts.onStackZone && card->isOfferedTrigger(); // An ability token, not a spell
        facts.activatedAbilityOnStack = facts.abilityOnStack && card->isOfferedAbility();
        for (const Server_Card *attached : card->getAttachedCards()) {
            facts.mutableCold().attachedBy.append(attached->getSerial()); // identity only, safe after the card is gone
        }
        facts.attacking = card->getAttacking();
        if (card->getAttacking() && card->getZone() && card->getZone()->getPlayer() &&
            card->getZone()->getPlayer()->getGame()) {
            // `unblocked` reads the combat state; blocked stays set when blockers leave (rule 509.1h).
            const CombatState &combatState = card->getZone()->getPlayer()->getGame()->getCombat();
            if (const CombatAttack *attack =
                    combatState.findAttack(card->getZone()->getPlayer()->getPlayerId(), card->getId())) {
                facts.unblockedKnown = true;
                facts.unblocked = !attack->blocked && attack->blockers.isEmpty() && combatState.getBlockersConfirmed();
                // The defender of this attack, and whether it is the only attacker of its controller.
                facts.combat.attackingDefenderKnown = true;
                facts.combat.attackingDefenderId = attack->defenderPlayerId;
                facts.combat.attackingPlayerKnown = true;
                facts.combat.attackingPlayer = attack->defenderCardId < 0;
                // `attackingBattle`: the attacked permanent's own types say whether it is a battle.
                if (attack->defenderCardId < 0) {
                    facts.combat.attackingBattleKnown = true;
                } else if (Server_AbstractPlayer *defenderPlayer =
                               card->getZone()->getPlayer()->getGame()->getPlayer(attack->defenderPlayerId)) {
                    Server_CardZone *defenderTable = defenderPlayer->getZones().value(ZoneNames::TABLE);
                    if (const Server_Card *defenderCard =
                            defenderTable ? defenderTable->getCard(attack->defenderCardId) : nullptr) {
                        const rules::CardFacts defenderFacts = factsOf(library, defenderCard, false);
                        if (defenderFacts.typesKnown) {
                            facts.combat.attackingBattleKnown = true;
                            facts.combat.attackingBattle = defenderFacts.types.contains(QStringLiteral("Battle"));
                        }
                    }
                }
                facts.combat.attackingAloneKnown = true;
                facts.combat.attackingAlone = true;
                for (const CombatAttack &other : combatState.getAttacks()) {
                    if (other.attackerPlayerId == attack->attackerPlayerId &&
                        other.attackerCardId != attack->attackerCardId) {
                        facts.combat.attackingAlone = false;
                        break;
                    }
                }
            }
        }
        if (card->getZone() && card->getZone()->getPlayer() && card->getZone()->getPlayer()->getGame()) {
            // A blocker is listed on the attack it blocks; outside combat nothing blocks. A
            // creature becomes a blocking creature once the block declaration is made (CR 509.1), not while blocks are
            // being chosen.
            const int controllerId = card->getZone()->getPlayer()->getPlayerId();
            const CombatState &combat = card->getZone()->getPlayer()->getGame()->getCombat();
            facts.blockingKnown = true;
            const CombatAttack *blocks = nullptr;
            int blockedAttacks = 0;
            for (const CombatAttack &attack :
                 combat.getBlockersConfirmed() ? combat.getAttacks() : QList<CombatAttack>()) {
                if (attack.blockers.contains(qMakePair(controllerId, card->getId()))) {
                    facts.blocking = true;
                    blocks = &attack;
                    ++blockedAttacks;
                }
            }
            // `blockingAlone`: it blocks exactly one attacker and is that attack's only blocker.
            if (combat.getBlockersConfirmed()) {
                facts.combat.blockingAloneKnown = true;
                facts.combat.blockingAlone = blocks && blockedAttacks == 1 && blocks->blockers.size() == 1;
            }
        }
        if (card->getZone() && card->getZone()->getPlayer() && card->getZone()->getPlayer()->getGame()) {
            // `blocked` is an attacker blockers were declared for; it stays true when they
            // leave. Before the blocks are confirmed an attacker's state isn't settled, so it stays unknown then.
            const CombatState &combat = card->getZone()->getPlayer()->getGame()->getCombat();
            const CombatAttack *own =
                card->getAttacking() ? combat.findAttack(card->getZone()->getPlayer()->getPlayerId(), card->getId())
                                     : nullptr;
            if (!own) {
                facts.blockedKnown = true;
            } else if (combat.getBlockersConfirmed()) {
                facts.blockedKnown = true;
                facts.blocked = own->blocked;
            }
        }
        if (card->getZone()) {
            facts.zoneName = card->getZone()->getName(); // `inZoneHand` / `inZoneGraveyard` / `inZoneExile`
            // `TopLibrary` / `TopGraveyardCreature`: the server keeps the top card first in both a library and a
            // graveyard (a card moved into a graveyard is inserted at the front), so the top of either is its first
            // card.
            const Server_CardZone *zone = card->getZone();
            const QList<Server_Card *> &zoneCards = zone->getCards();
            if (!zoneCards.isEmpty() && zone->getName() == ZoneNames::DECK) {
                facts.topOfZoneKnown = true;
                facts.isTopOfZone = zoneCards.first() == card;
            } else if (!zoneCards.isEmpty() && zone->getName() == ZoneNames::GRAVE) {
                facts.topOfZoneKnown = true;
                facts.isTopOfZone = zoneCards.first() == card;
                facts.graveyardDepth = int(zoneCards.indexOf(const_cast<Server_Card *>(card))); // `TopGraveyard<N>`
                // `TopGraveyardCreature`: the first creature card from the top; a card whose face can't be read
                // leaves the answer unknown.
                facts.topCreatureKnown = true;
                for (const Server_Card *above : zoneCards) {
                    const rules::CardFace *aboveFace = faceOf(library, above);
                    if (!aboveFace) {
                        facts.topCreatureKnown = false;
                        break;
                    }
                    if (aboveFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts)
                            .contains(QStringLiteral("Creature"))) {
                        facts.isTopCreatureOfZone = above == card;
                        break;
                    }
                }
            }
            // `BottomLibrary` / `BottomGraveyard`: the other end of the same order.
            if (!zoneCards.isEmpty() && (zone->getName() == ZoneNames::DECK || zone->getName() == ZoneNames::GRAVE)) {
                facts.bottomOfZoneKnown = true;
                facts.isBottomOfZone = zoneCards.last() == card;
            }
            // `suspended`: face up in exile with a time counter (how the server keeps suspend; a card that left exile
            // is not suspended any more).
            facts.suspendedKnown = true;
            facts.suspended = facts.zoneName == QLatin1String(ZoneNames::EXILE) && !card->getFaceDown() &&
                              card->getCounter(card->counterIdForType(QStringLiteral("time"))) > 0;
        }
        // A face-down card has no name. A name an effect gives it (an
        // Animate's Name$ or a copy's NewName$) is read first; without one a copy's name isn't tracked here.
        facts.nameless = publicIdentity.nameless; // CR 708.2: a face-down card has no name, so it is named nothing
        if (!publicIdentity.faceDown) {
            const QString effectName = nameInEffect(library, card);
            if (!effectName.isEmpty()) {
                facts.nameKnown = true;
                facts.name = effectName;
            } else if (card->getCopyOf().isEmpty() && !publicIdentity.name.isEmpty()) {
                facts.nameKnown = true;
                facts.name = library.realName(publicIdentity.name); // a printing's alternate title is not another card
                facts.nameBothHalves = splitAwayFromStack(library, card) != nullptr;
            }
            // The script facts are those of the card's own script: the name an effect gives it is never looked up.
            if (card->getCopyOf().isEmpty() && !publicIdentity.name.isEmpty()) {
                // `AdventureCard`: the card has an Adventure half. The library indexes the whole script, so its
                // alternate mode answers it; a card with no script stays Unknown.
                const rules::CardScriptLibrary::Lookup lookup = library.find(publicIdentity.name);
                if (lookup.script) {
                    facts.adventureCardKnown = true;
                    facts.adventureCard = lookup.script->alternateMode == QLatin1String("Adventure");
                    // DoubleFaced: a transform, modal or flip card (the faces have their own names). Adventure, split
                    // and prepare cards have two faces too, but are not double-faced cards.
                    const QString &mode = lookup.script->alternateMode;
                    const bool dfcMode = mode == QLatin1String("DoubleFaced") || mode == QLatin1String("Modal") ||
                                         mode == QLatin1String("Flip");
                    facts.doubleFacedKnown = true;
                    facts.doubleFaced = lookup.script->faces.size() > 1 && dfcMode;
                    // Transformed: the permanent shows a face other than its front one (the active face is the
                    // current face's name).
                    const QString activeFace = CastPreviewOverlay::activeFaceOf(card);
                    facts.transformedKnown = true;
                    facts.transformed =
                        facts.doubleFaced && !activeFace.isEmpty() && activeFace != lookup.script->faces[0].name;
                }
            }
        }
        facts.kickedKnown = card->getTimesKicked() >= 0; // recorded by CostPayer when the kicker was paid or declined
        facts.kicked = card->getTimesKicked() > 0;
        facts.setCold(&rules::CardFactsCold::timesKicked, qMax(0, card->getTimesKicked()));
        facts.extraCostRepeatedKnown = card->getTimesCostRepeated() >= 0;
        facts.extraCostRepeated = card->getTimesCostRepeated() > 0;
        facts.solvedKnown = true;
        facts.solved = card->isSolved();
        // The exert mark (Combat Celebrant's `notExertedThisTurn`), spent at the next untap step.
        facts.exertedKnown = true;
        facts.exerted = card->getExerted();
        const CastMode castMode = CastPreviewOverlay::castModeOf(card);
        facts.evokedKnown = true; // set by CostPayer when the evoke cost was paid; unpaid means not evoked
        facts.evoked = castMode == CastMode::Evoke;
        facts.blitzedKnown = true; // as evoked
        facts.blitzed = castMode == CastMode::Blitz;
        facts.dashedKnown = true;
        facts.dashed = castMode == CastMode::Dash;
        facts.impendedKnown = true;
        facts.impended = castMode == CastMode::Impend;
        facts.warpedKnown = true;
        facts.warped = castMode == CastMode::Warp;
        facts.webSlingedKnown = true;
        facts.webSlinged = castMode == CastMode::WebSling;
        facts.surgedKnown = true; // set by CostPayer when the surge cost was paid
        facts.surged = castMode == CastMode::Surge;
        // Set by CostPayer when it priced the cast; a manual cast leaves the kind unknown.
        facts.altCostKindKnown = card->getAltCostPaid() >= 0;
        facts.setCold(&rules::CardFactsCold::altCostKind, card->getAltCostKind());
        // On the battlefield the cast-from record is what it entered with (castFromZone is cleared
        // on the way there). A permanent that was not cast has neither, so the cast-form selectors stay unknown.
        const QString castFrom = card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)
                                     ? card->getEnteredCastFrom()
                                     : CastPreviewOverlay::castFromZoneOf(card);
        facts.castFromKnown = !castFrom.isEmpty();
        facts.setCold(&rules::CardFactsCold::castFromZone, castFrom);
        // Flags the card keeps from the cast. madness is 2 only while the spell on the stack was cast
        // that way; the gift is -2 until a cast records the promise (a manual cast never does); Unearth is a card
        // designation.
        facts.madnessKnown = true;
        facts.madness = card->getMadness() == 2;
        facts.promisedGiftKnown = card->getGiftPromisedTo() != -2;
        facts.promisedGift = card->getGiftPromisedTo() >= 0;
        facts.unearthedKnown = true;
        facts.unearthed = card->isUnearthed();
        facts.setCold(&rules::CardFactsCold::manaSpent, card->getManaSpent());
        facts.commanderKnown = true;
        facts.isCommander = card->isCommander();
        // `wasDealtDamageThisTurn` reads the marked damage; `equipped` / `Attached` read the
        // attachments.
        facts.dealtDamageKnown = true;
        facts.dealtDamage = card->getDamage() > 0;
        facts.preparedKnown = true;
        facts.prepared = card->isPrepared();
        facts.ringbearerKnown = true;
        facts.isRingbearer = card->isRingBearer();
        facts.attachedKnown = true;
        facts.attached = card->getParentCard() != nullptr;
        // `AttachedTo <card type>`: the host's current types (animated, type-changed or face-down), read from its own
        // facts.
        if (readHost && card->getParentCard()) {
            const rules::CardFacts host =
                buildFacts(library, card->getParentCard(), false, false, false, nullptr, false);
            facts.attachedToTypesKnown = host.typesKnown;
            facts.setCold(&rules::CardFactsCold::attachedToTypes, host.types);
            facts.attachedToChangeling = host.changeling;
        }
        facts.monstrousKnown = true;
        facts.monstrous = card->isMonstrous();
        facts.renownedKnown = true;
        facts.renowned = card->isRenowned();
        facts.faceDownKnown = true;
        facts.faceDown = card->getFaceDown();
        // `firstTurnControlled`: a permanent is summoning sick until its controller's turn begins (CR 302.6), so
        // one that is sick came under its controller's control this turn. Read only for a battlefield card.
        if (card->getZone() && card->getZone()->getName() == ZoneNames::TABLE) {
            facts.controlledSinceTurnKnown = true;
            facts.controlledSinceTurnStart = !card->getSummoningSick();
            // ECHO: `cameUnderControlSinceLastUpkeep`: stamped after its controller's previous upkeep began. A card
            // with no stamp (placed by hand) stays unknown.
            const Server_AbstractPlayer *holder = card->getZone()->getPlayer();
            if (holder && holder->getGame() && card->getControlStamp() != 0) {
                facts.cameUnderControlKnown = true;
                facts.cameUnderControlSinceUpkeep =
                    card->getControlStamp() > holder->getGame()->getUpkeepMarks(holder->getPlayerId()).first;
            }
        }
        // Read the turn history's record of the card; unknown outside a game or with automation off.
        if (card->getZone() && card->getZone()->getPlayer() && card->getZone()->getPlayer()->getGame() &&
            card->getZone()->getPlayer()->getGame()->getAutomateCardEffects()) {
            const auto history = card->getZone()->getPlayer()->getGame()->getTurnHistory();
            facts.enteredKnown = true;
            facts.drawnKnown = true;
            facts.drawnThisTurn = history && history->drawnCards.contains(card->getSerial());
            facts.discardedThisTurnKnown = true;
            facts.discardedThisTurn = history && history->wasDiscarded(card->getSerial());
            if (history && history->entered.contains(card->getSerial())) {
                facts.enteredThisTurn = true;
                facts.mutableCold().enteredFromZone = history->entered.value(card->getSerial());
            }
            // `milledThisTurn`: it moved from a library to a graveyard this turn and is still in that graveyard. A
            // truncated history may have lost the move, so it answers nothing then.
            if (history && !history->movesTruncated) {
                const Server_CardZone *zone = card->getZone();
                facts.milledThisTurnKnown = true;
                facts.milledThisTurn = facts.enteredThisTurn &&
                                       facts.coldData().enteredFromZone == QLatin1String(ZoneNames::DECK) && zone &&
                                       zone->getName() == ZoneNames::GRAVE;
            }
            // `ThisTurnCast`: the card appears in the turn's cast history (keyed by identity, which a
            // card keeps across the stack). A truncated history may have lost the cast, so it answers nothing then.
            if (history && !history->castsTruncated) {
                facts.castThisTurnKnown = true;
                for (const rules::TurnCast &cast : history->casts) {
                    if (cast.card == card->getSerial()) {
                        facts.castThisTurn = true;
                        break;
                    }
                }
                // `LastCastThisTurn`: the colours of the spell cast most recently this turn. With no
                // cast yet the reference is known and empty: nothing shares a colour with it. A spell being paid for is
                // in the history already; it is compared with the spell cast before it, never with itself.
                facts.setLastCastColors(true, {});
                qsizetype casts = history->casts.size();
                for (qsizetype i = casts - 1; i >= 0; --i) {
                    if (history->casts.at(i).card == card->getSerial() &&
                        history->casts.at(i).cardZoneChanges == card->getZoneChanges()) {
                        casts = i; // spells cast in response to it are later still, so they don't count either
                        break;
                    }
                }
                if (casts > 0) {
                    const rules::SpellFacts &lastCast = history->casts.at(casts - 1).spell;
                    facts.setLastCastColors(lastCast.colorsKnown, lastCast.colors);
                }
            }
            // `activated`: a planeswalker's activated abilities are its loyalty abilities, recorded per
            // turn epoch.
            if (facts.typesKnown && facts.types.contains(QStringLiteral("Planeswalker"))) {
                facts.activatedKnown = true;
                facts.activatedThisTurn =
                    card->getLoyaltyPaidEpoch() >= 0 &&
                    card->getLoyaltyPaidEpoch() == card->getZone()->getPlayer()->getGame()->getTurnEpoch();
            }
            // It has a declared attack on record this turn (undeclared attacks leave an empty set).
            facts.attackedKnown = true;
            if (history) {
                facts.attackedThisTurn =
                    !history->attackedPlayersBySource.value(qMakePair(card->getSerial(), card->getZoneChanges()))
                         .isEmpty();
            }
            // How many creatures the combat now going on has declared (`attackersByCombat`).
            facts.combat.attackersThisCombat = history && !history->attackersTruncated
                                                   ? history->attackersByCombat.value(history->combatsBegun, 0)
                                                   : -1;
            // ATTACKED-BATTLE: a declared attack on a battle this turn. A truncated record may have lost one.
            if (history) {
                const auto attackerKey = qMakePair(card->getSerial(), card->getZoneChanges());
                facts.attackedBattleThisTurn =
                    std::any_of(history->attackers.cbegin(), history->attackers.cend(),
                                [&attackerKey](const rules::TurnAttacker &attacker) {
                                    return attacker.card == attackerKey && attacker.attackedBattle;
                                });
                facts.attackedBattleKnown = facts.attackedBattleThisTurn || !history->attackersTruncated;
            }
            // BLOCKED-THIS-TURN: the blockers recorded when the blocks locked, kept past the combat. Unknown only
            // when there is no history (automation off), never a guess.
            facts.turnedFaceUpKnown = true;
            facts.turnedFaceUp =
                history && history->turnedFaceUp.contains(qMakePair(card->getSerial(), card->getZoneChanges()));
            facts.blockedThisTurnKnown = true;
            facts.blockedThisTurn = history && history->blocked(qMakePair(card->getSerial(), card->getZoneChanges()));
            // It blocked or was blocked since the end of some player's last upkeep (each
            // player's window is kept in its own set).
            facts.blockedSinceUpkeepKnown = true;
            if (history) {
                const auto blockedKey = qMakePair(card->getSerial(), card->getZoneChanges());
                for (const QSet<QPair<quintptr, int>> &blocked : history->blockedSinceUpkeep) {
                    if (blocked.contains(blockedKey)) {
                        facts.blockedOrBeenBlockedSinceUpkeep = true;
                        break;
                    }
                }
            }
            // It attacked during its controller's own last turn (kept when that turn ended).
            facts.attackedLastTurnKnown = false;
            if (history && !history->attackersLastTurnTruncated) {
                if (const Server_CardZone *zone = card->getZone();
                    zone && qobject_cast<Server_Player *>(zone->getPlayer())) {
                    const int controllerId = zone->getPlayer()->getPlayerId();
                    facts.attackedLastTurnKnown = true;
                    facts.attackedLastTurn = history->attackersLastTurnByController.value(controllerId)
                                                 .contains(qMakePair(card->getSerial(), card->getZoneChanges()));
                }
            }
            // The counters put on it this turn, with who put them and how many, for
            // `countersReceivedThisTurn_...`. A truncated history may have lost entries, so it answers nothing then.
            if (history && !history->countersTruncated) {
                const auto counterKey = qMakePair(card->getSerial(), card->getZoneChanges());
                facts.countersReceivedThisTurnKnown = true;
                for (const rules::TurnCounters &entry : history->countersAdded) {
                    if (entry.card == counterKey) {
                        facts.mutableCold().countersReceivedThisTurn.append({entry.putterId, entry.kind, entry.amount});
                    }
                }
            }
            // `dealtDamageThisTurn` (damage the card dealt): the history's per-object damage record, keyed like the
            // attack record. A truncated history may have lost entries, so it answers nothing then.
            if (history) {
                const auto damageKey = qMakePair(card->getSerial(), card->getZoneChanges());
                facts.dealtDamageEarlier = history->damageDoneEarlierBy.contains(damageKey);
                facts.dealtCombatDamageEarlier = history->combatDamageDoneEarlierBy.contains(damageKey);
                facts.dealtDamageEarlierUnknown = history->damageEarlierTruncated;
            }
            if (history && !history->damageTruncated) {
                const auto damageKey = qMakePair(card->getSerial(), card->getZoneChanges());
                facts.wasDealtNonCombatDamageKnown = true;
                for (const rules::TurnDamageEvent &event : history->damageEvents) {
                    if (!event.combat && event.amount > 0 && event.recipientPlayerId < 0 &&
                        event.recipient == damageKey) {
                        facts.wasDealtNonCombatDamage = true;
                        break;
                    }
                }
                facts.dealtDamageByKnown = true;
                facts.dealtDamageByThisTurn = history->damageDoneBy.value(damageKey) > 0;
                // The combat part of the same record, and the part dealt to a creature.
                facts.dealtCombatDamageByKnown = true;
                facts.dealtCombatDamageByThisTurn = history->combatDamageDoneBy.value(damageKey) > 0;
                facts.dealtCombatDamageToCreatureKnown = !history->combatDamageRecipientUnknown;
                facts.dealtCombatDamageToCreatureThisTurn = history->combatDamageToCreatureBy.contains(damageKey);
                // The same record narrowed to a player recipient (`dealtCombatDamageThisTurn Player`).
                facts.dealtCombatDamageToPlayerKnown = true;
                for (const rules::TurnDamageEvent &event : history->damageEvents) {
                    if (event.combat && event.amount > 0 && event.recipientPlayerId >= 0 && event.source == damageKey) {
                        facts.dealtCombatDamageToPlayerThisTurn = true;
                        break;
                    }
                }
            }
        }
        bool attachmentsKnown = true;
        for (const Server_Card *attachment : card->getAttachedCards()) {
            const rules::CardFace *attachedFace = printedFaceOf(library, attachment);
            if (!attachedFace) {
                attachmentsKnown = false;
            } else if (attachedFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts)
                           .contains(QStringLiteral("Equipment"))) {
                facts.equipped = true;
            }
            if (attachedFace &&
                attachedFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Aura"))) {
                facts.enchanted = true;
            }
        }
        facts.enchantedKnown = facts.enchanted || attachmentsKnown;
        facts.equippedKnown =
            facts.equipped ||
            attachmentsKnown; // a found Equipment is certain; otherwise every attachment must be known
        // `modified`: a counter (named or not), or an Equipment or Aura the card's controller controls attached to it.
        {
            bool anyCounter = false;
            for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
                anyCounter = anyCounter || it.value() > 0;
            }
            bool ownAttachment = false;
            bool attachmentsOk = true;
            const Server_CardZone *zone = card->getZone();
            const Server_AbstractPlayer *controller = zone ? zone->getPlayer() : nullptr;
            for (const Server_Card *attachment : card->getAttachedCards()) {
                const rules::CardFace *attachedFace = printedFaceOf(library, attachment);
                const Server_CardZone *attachedZone = attachment->getZone();
                if (!attachedFace || !controller || !attachedZone) {
                    attachmentsOk = false;
                    continue;
                }
                const QStringList attachedTypes = attachedFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                if ((attachedTypes.contains(QStringLiteral("Equipment")) ||
                     attachedTypes.contains(QStringLiteral("Aura"))) &&
                    attachedZone->getPlayer() == controller) {
                    ownAttachment = true;
                }
            }
            facts.modified = anyCounter || ownAttachment;
            facts.modifiedKnown = facts.modified || attachmentsOk;
        }
        facts.countersKnown = true;
        for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
            const QString type = card->getCounterType(it.key()); // only counters registered by name
            if (it.value() > 0 && type.isEmpty()) {
                facts.countersKnown = false; // an unnamed counter may be of any kind
            }
            if (type.isEmpty() || it.value() <= 0) {
                continue;
            }
            const QString forge = type == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                  : type == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                   : type.toUpper();
            facts.counters[forge] += it.value();
        }
        if (int p = 0, t = 0; rules::parsePT(card->getPT(), p, t)) {
            facts.powerKnown = true;
            facts.power = p;
            facts.toughness = t;
        }
        if (!card->getTokenScript().isEmpty()) {
            facts.tokenKnown = true;
            facts.isToken = true;
            facts.cmcKnown = true; // a token has no mana cost
            facts.manaCostKnown = true;
        } else if (card->getDestroyOnZoneChange()) {
            facts.tokenKnown = true;
            facts.isToken = true; // a token copy or manual token; copies keep their copied mana cost
        }
        if (const Server_CardZone *spellZone = card->getZone()) {
            // `copiedSpell`: a copy of a spell is a token on the stack, and an offered ability or trigger is not a
            // spell. A copy ceases to exist when it leaves the stack (CR 111.7), so any other zone is a firm No.
            facts.copiedSpellKnown = true;
            facts.copiedSpell = spellZone->getName() == ZoneNames::STACK && facts.isToken &&
                                !card->isOfferedAbility() && !card->isOfferedTrigger();
        }
        // The script of the face read below, kept for the mana-ability facts (which need the final types).
        const rules::CardFace *manaFace = nullptr;
        if (publicIdentity.faceDown) {
            // CR 708.2: a face-down card is a nameless, colourless 2/2 creature with no mana cost and mana value 0.
            // This is its public mask in any zone; its hidden face is never read here.
            facts.typesKnown = true;
            facts.types = {QStringLiteral("Creature")};
            facts.cmcKnown = true;
            facts.manaCostKnown = true;
            facts.colorsKnown = true;
            // CR 708.2a: a face-down permanent has no keywords of its own, but it can gain them (an equipment, an
            // anthem, a counter, an end-of-turn grant): combatKeywordsOf reads only those, never the hidden face's.
            // A read that can't be made (a selector walk in progress, or off the battlefield) leaves them unknown.
            if (const Server_CardZone *zone = card->getZone();
                card->getFaceDown() && readHost && needKeywords && !grantingTypes && !abilityLossWalkActive() &&
                !keywordWalkRead() && zone && zone->getPlayer() && zone->getName() == ZoneNames::TABLE &&
                zone->getPlayer()->getGame()) {
                bool unknown = false;
                facts.keywords = combatKeywordsOf(library, card, &unknown);
                facts.keywordsIncomplete = unknown;
                facts.keywordsKnown = true;
            }
        } else if (!card->getManualTypes().isEmpty() && card->getTokenScript().isEmpty() &&
                   card->getCopyOf().isEmpty()) {
            facts.typesKnown = true;
            facts.types = card->getManualTypes();
            if (card->getDestroyOnZoneChange()) {
                facts.cmcKnown = true; // a manual token has no mana cost (mana value 0)
                facts.manaCostKnown = true;
            }
            const QString c = card->getColor().trimmed().toLower();
            if (c.isEmpty() || c == QLatin1String("c")) {
                facts.colorsKnown = true;
            } else if (const auto color = c.size() == 1 ? rules::wubrgLowerLetters().indexOf(c) : -1; color >= 0) {
                facts.colorsKnown = true;
                facts.colors = {rules::wubrgNames().at(color)};
            }
        } else if (const rules::CardFace *face = printedFaceOf(library, card)) {
            manaFace = face;
            facts.typesKnown = true;
            // Printed colours, for `ChosenColor`.
            facts.colorsKnown = rules::faceColors(face->colors, face->manaCost, facts.colors);
            if (card->getCopyMods().setsColor) { // a copy's "except it's red" (CR 707.9b)
                facts.colorsKnown = true;
                facts.colors = card->getCopyMods().colors;
            }
            for (const QString &color : card->getCopyMods().addColors) { // "in addition to its other colors"
                facts.colorsKnown = true;
                if (!facts.colors.contains(color)) {
                    facts.colors.append(color);
                }
            }
            if (rules::keywordsHaveDevoid(face->keywords)) {
                facts.colorsKnown = true; // A characteristic-defining ability, colourless in every zone
                facts.colors.clear();
            }
            facts.cmcKnown = true;
            facts.cmc = card->getCopyMods().noManaCost ? 0 : rules::ManaCost::parse(face->manaCost).manaValue();
            // CR 712.8e: a transforming card's back face (a Disturb spell, a transformed permanent) has the mana value
            // of the front face's mana cost, not its own "no cost".
            if (const auto lookup = library.find(card->getName());
                lookup && !card->getCopyMods().noManaCost &&
                lookup.script->alternateMode == QLatin1String("DoubleFaced") && lookup.script->faces.size() > 1 &&
                face == &lookup.script->faces[1]) {
                facts.cmc = rules::ManaCost::parse(lookup.script->faces[0].manaCost).manaValue();
            }
            facts.manaCostKnown = true;
            facts.manaCost = card->getCopyMods().noManaCost ? QString() : face->manaCost;
            if (!card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty()) {
                applyTokenChosenFacts(card->getTokenTypes(), card->getColor(), facts);
            }
            // Devotion statics work on the battlefield only, and not once the card has lost its abilities.
            if (card->getZone() && card->getZone()->getName() == ZoneNames::TABLE) {
                const auto devotionLines = [](const rules::CardFace *lines) {
                    return int(std::count_if(
                        lines->statics.cbegin(), lines->statics.cend(), [](const rules::ScriptAbility &line) {
                            return line.kind == QLatin1String("Mode") && line.api == QLatin1String("Devotion");
                        }));
                };
                // Whether it lost its abilities is only asked for a card that has such a line.
                const rules::CardFace *textBox = textBoxFaceOf(library, card);
                if (devotionLines(textBox ? textBox : face) > 0) {
                    const rules::CardFace *effective = faceOf(library, card);
                    if (const int bonus = devotionLines(effective ? effective : face); bonus > 0) {
                        facts.mutableCold().devotionBonus += bonus;
                    }
                }
            }
            // CR 306.5 / 310.4: only a planeswalker has a printed loyalty; CardScript::parse keeps a Battle's Defense
            // in face->loyalty, which reads as 0 here.
            if (bool loyaltyOk = false; true) {
                const bool isPlaneswalker = face->types.contains(QLatin1String("Planeswalker"));
                const int loyalty = isPlaneswalker ? face->loyalty.trimmed().toInt(&loyaltyOk) : 0;
                if (!isPlaneswalker || face->loyalty.trimmed().isEmpty()) {
                    facts.baseLoyaltyKnown = true; // No printed loyalty reads as 0
                } else if (loyaltyOk) {
                    facts.baseLoyaltyKnown = true;
                    facts.baseLoyalty = loyalty;
                }
            }
            facts.keywordsKnown = true;
            facts.keywords = face->keywords;
            if (const Server_CardZone *swapZone = card->getZone();
                swapZone && swapZone->getPlayer() && swapZone->getName() == ZoneNames::TABLE && !card->getFaceDown()) {
                // A swapped permanent starts from the keywords of the text box it now has.
                if (const rules::CardFace *swapped = swappedTextBoxFaceOf(swapZone->getPlayer()->getGame(), card)) {
                    facts.keywords = swapped->keywords;
                }
            }
            if (int bp = 0, bt = 0; basePtOf(library, card, bp, bt)) {
                facts.basePowerKnown = true; // The printed P/T, for `basePowerEQ1`
                facts.basePower = bp;
                facts.baseToughness = bt;
            }
            for (const QString &keyword : card->getCopyMods().addKeywords) {
                if (!facts.keywords.contains(keyword)) {
                    facts.keywords.append(keyword);
                }
            }
            // A card's own graveyard static may add a hidden keyword to it (a "counts as" name).
            // It is one of the card's keywords there, so a `hasKeyword` selector can read it.
            if (const Server_CardZone *ownZone = card->getZone(); ownZone && ownZone->getName() == ZoneNames::GRAVE) {
                for (const QString &keyword :
                     selfHiddenKeywordsInZone(library, card, facts, affectedZoneWordOf(ZoneNames::GRAVE))) {
                    if (!facts.keywords.contains(keyword)) {
                        facts.keywords.append(keyword);
                    }
                }
            }
            // A face-up permanent has its current keywords: grants, losses, counters, statics. Not while
            // a keyword or type walk is judging a selector (that would loop): those see the printed ones.
            if (const Server_CardZone *zone = card->getZone();
                readHost && needKeywords && !card->getFaceDown() && !grantingTypes && !abilityLossWalkActive() &&
                zone && zone->getPlayer() && zone->getName() == ZoneNames::TABLE && zone->getPlayer()->getGame()) {
                const bool anyOwnPotential = !facts.keywords.isEmpty() || card->isSuspected() ||
                                             card->getSuspendCastBy() >= 0 || card->hasEnterHaste() ||
                                             cardMayHaveCounterKeywords(card);
                if ((anyOwnPotential || anyKeywordGrantOnBoard(zone->getPlayer()->getGame(), library)) &&
                    !keywordWalkRead()) {
                    bool unknown = false;
                    facts.keywords = combatKeywordsOf(library, card, &unknown);
                    facts.keywordsIncomplete = unknown;
                }
            }
            if (readHost && !facts.powerKnown && card->getPT().isEmpty()) {
                int p = 0;
                int t = 0;
                if (basePtOf(library, card, p, t)) {
                    applyCurrentPtChanges(card, p, t);
                    facts.powerKnown = true;
                    facts.power = p;
                    facts.toughness = t;
                }
            }
            // `SetPower$ N | SetToughness$ N` of a characteristic-defining static that excludes the
            // battlefield (Grist) is the card's P/T in every other zone.
            if (readHost && !facts.powerKnown && card->getPT().isEmpty()) {
                const Server_CardZone *ownZone = card->getZone();
                const QString ownWord = ownZone ? affectedZoneWordOf(ownZone->getName()) : QString();
                if (ownZone && ownZone->getName() != ZoneNames::TABLE && !ownWord.isEmpty()) {
                    for (const rules::ScriptAbility &ability : face->statics) {
                        bool okP = false;
                        bool okT = false;
                        const int p = rules::RulesSupportLinkSpec(ability).setPower().trimmed().toInt(&okP);
                        const int t = rules::RulesSupportLinkSpec(ability).setToughness().trimmed().toInt(&okT);
                        if (ability.api == QLatin1String("Continuous") && okP && okT &&
                            rules::RulesSupportLinkSpec(ability).hasExcludeZone() &&
                            rules::RulesSupportLinkSpec(ability).characteristicDefining().trimmed() ==
                                QLatin1String("True") &&
                            rules::RulesSupportLinkSpec(ability).affected().trimmed() == QLatin1String("Card.Self") &&
                            rules::AffectedZones::parse(ability).names(ownWord)) {
                            facts.powerKnown = true;
                            facts.power = p;
                            facts.toughness = t;
                            break;
                        }
                    }
                }
            }
            if (card->getTokenScript().isEmpty() && !facts.tokenKnown) {
                facts.tokenKnown = true; // a scripted card that isn't from a token script is a real card
            }
            facts.types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            card->getCopyMods().applyToTypes(facts.types); // "except it's also an X", SetCreatureTypes$ ...
            if (!card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty()) {
                applyTokenChosenFacts(card->getTokenTypes(), {}, facts); // the chosen creature type (colour is above)
            }
            // `Card.Adventure` on a spell: the face showing is the Adventure half.
            facts.adventureSpellKnown = true;
            facts.adventureSpell = facts.types.contains(QStringLiteral("Adventure"));
            const bool creature = facts.types.contains(QStringLiteral("Creature")) ||
                                  facts.types.contains(QStringLiteral("Kindred")) ||
                                  facts.types.contains(QStringLiteral("Tribal"));
            for (const QString &keyword : face->keywords) {
                facts.changeling = facts.changeling || (creature && keyword.trimmed() == QLatin1String("Changeling"));
            }
            // NoAbilities: the face has no abilities and the permanent no keyword (a granted one is in keywords
            // above). A keyword grant that could not be read leaves it unknown.
            const bool faceHasAbilities = !face->abilities.isEmpty() || !face->triggers.isEmpty() ||
                                          !face->statics.isEmpty() || !face->replacements.isEmpty();
            if (faceHasAbilities || !facts.keywords.isEmpty()) {
                facts.noAbilitiesKnown = true;
                facts.noAbilities = false;
            } else {
                facts.noAbilitiesKnown = !facts.keywordsIncomplete;
                facts.noAbilities = facts.noAbilitiesKnown;
            }
        } else if (const auto split = splitAwayFromStack(library, card)) {
            // 709.4: away from the stack (library, hand, graveyard, exile) a split card has both halves'
            // characteristics combined, and its mana value is the sum of the halves'.
            facts.typesKnown = true;
            facts.cmcKnown = true;
            facts.cmc = 0;
            facts.keywordsKnown = true;
            for (const rules::CardFace &half : split->faces) {
                facts.cmc += rules::ManaCost::parse(half.manaCost).manaValue();
                for (const QString &type : half.types.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    if (!facts.types.contains(type)) {
                        facts.types.append(type);
                    }
                }
                facts.keywords.append(half.keywords);
            }
            if (!facts.tokenKnown) {
                facts.tokenKnown = true;
            }
        } else if (int p = 0, t = 0; !card->getPT().isEmpty() || rules::parsePT(card->getBasePT(), p, t)) {
            facts.types = {QStringLiteral("Creature")}; // a token with P/T; its other types are unknown
        }
        // Types a plain AddType$ static gives (a land type, "snow"), for the permanents it affects.
        if (facts.typesKnown && !card->getFaceDown()) {
            // Each grant in order; a `RemoveLandTypes$ True` one (Blood Moon) drops the land subtypes
            // first.
            applyTypeGrantsTo(facts, typeGrantsOf(library, card));
        }
        // Types an Animate changed on the permanent (layer 4) before layer 5 colours.
        if (const Server_CardZone *zone = card->getZone();
            zone && zone->getPlayer() && zone->getName() == ZoneNames::TABLE) {
            if (const Server_Game *game = zone->getPlayer()->getGame()) {
                const int playerId = zone->getPlayer()->getPlayerId();
                if (game->buffs().eotApplyTypes(playerId, card->getId(), facts.types)) {
                    facts.typesKnown = facts.typesKnown || !card->getFaceDown();
                }
                const bool creatureNow = facts.types.contains(QStringLiteral("Creature")) ||
                                         facts.types.contains(QStringLiteral("Kindred")) ||
                                         facts.types.contains(QStringLiteral("Tribal"));
                if (!card->getFaceDown() && creatureNow &&
                    game->buffs().eotAllCreatureTypesOf(playerId, card->getId())) {
                    facts.changeling = true; // AddAllCreatureTypes$ (is every creature type)
                }
            }
        }
        // The abilities the card prints and those of its final land types. These are cached base
        // facts, shared by every reader; what the board gives and takes is applied below (applyAbilityChanges).
        if (manaFace) {
            rules::AbilityFacts printed = rules::cachedAbilityFacts(*manaFace);
            for (const QString &keyword : card->getCopyMods().addKeywords) {
                printed.addKeyword(keyword);
            }
            printed.addLandTypes(facts.types);
            setAbilityFacts(facts, printed);
        }
        // Layer 5 (CDAs first, then non-CDA statics and Animate color changes ordered by timestamp),
        // in the zones each line names.
        if (readHost && !card->getFaceDown()) {
            applyColorStatics(library, card, facts);
        }
        facts.isEmblem = !card->getFaceDown() && facts.typesKnown && facts.types.contains(QStringLiteral("Emblem"));
        // Card history the `IsSaddled` / `wasCastByYou` trigger terms read
        // (rules::TriggerSelfState). The enters event captures its facts while the spell is still on the stack, so a
        // stack spell reads its cast origin.
        if (const Server_CardZone *zone = card->getZone(); zone && zone->getPlayer()) {
            if (zone->getName() == ZoneNames::TABLE) {
                if (const Server_Game *game = zone->getPlayer()->getGame();
                    game && card->isSaddled(game->getTurnEpoch())) {
                    facts.keywords.append(rules::TriggerSelfState::saddledMarker());
                }
                if (const Server_Game *game = zone->getPlayer()->getGame()) {
                    // Crewed in the current turn (the epoch ends it without a cleanup step).
                    facts.crewedThisTurnKnown = true;
                    facts.crewedThisTurn = card->isCrewed(game->getTurnEpoch());
                    // SaddledThisTurn reads the same turn-epoch record as crew; ActivePlayerCtrl compares the
                    // permanent's controller (the zone's player) with the player whose turn it is.
                    facts.saddledThisTurnKnown = true;
                    facts.saddledThisTurn = card->isSaddled(game->getTurnEpoch());
                    // Harnessed and a Room's fully-unlocked state are designations the permanent carries.
                    // `Card.Self+tributeDeclined`: the opponent was asked and said no.
                    facts.tributeDeclinedKnown = true;
                    facts.tributeDeclined = card->isTributeDeclined();
                    facts.hasDevouredKnown = card->getDevoured().has_value();
                    facts.hasDevoured = card->getDevoured().has_value() && !card->getDevoured()->isEmpty();
                    facts.harnessedKnown = true;
                    facts.harnessed = card->isHarnessed();
                    facts.fullyUnlockedKnown = true;
                    facts.fullyUnlocked = card->getUnlockedDoors().size() >= 2;
                    facts.unlockedDoorsKnown = true;
                    facts.unlockedDoors = static_cast<int>(card->getUnlockedDoors().size());
                    facts.activePlayerKnown = true;
                    facts.controlledByActivePlayer = game->turn().getActivePlayer() == zone->getPlayer()->getPlayerId();
                    facts.activePlayerId = game->turn().getActivePlayer();
                }
                if (!card->getEnteredCastFrom().isEmpty()) {
                    facts.keywords.append(rules::TriggerSelfState::castMarker());
                }
            } else if (zone->getName() == ZoneNames::STACK && !CastPreviewOverlay::castFromZoneOf(card).isEmpty()) {
                facts.keywords.append(rules::TriggerSelfState::castMarker());
            }
            // What the cast record says about how the spell was cast. The server never offers the
            // teamwork additional cost, so a cast it saw was not cast that way; an escape is a graveyard cast of a
            // card with the Escape ability (CR 702.138b). A manual cast records neither and stays unknown.
            const QString castFrom = zone->getName() == ZoneNames::STACK ? CastPreviewOverlay::castFromZoneOf(card)
                                                                         : card->getEnteredCastFrom();
            if (!castFrom.isEmpty()) {
                const std::optional<bool> teamwork = rules::teamworkPaid(facts.keywords, card->getTeamwork());
                facts.teamworkKnown = teamwork.has_value();
                facts.teamwork = teamwork.value_or(false);
                facts.escapedKnown = true;
                bool hasEscape = false;
                for (const QString &keyword : facts.keywords) {
                    hasEscape = hasEscape || keyword.startsWith(QLatin1String("Escape"));
                }
                facts.escaped = hasEscape && castFrom == QLatin1String(ZoneNames::GRAVE);
            }
        }
    } // end if (!baseHit)
    if (source) {
        facts.sourceChosenKnown = true;
        facts.setCold(&rules::CardFactsCold::sourceChosenType, source->getChosenType());
        facts.setCold(&rules::CardFactsCold::sourceChosenColor, source->getChosenColor());
        facts.setCold(&rules::CardFactsCold::sourceChosenName, source->getChosenName());
        facts.setCold(&rules::CardFactsCold::sourceChosenNames, source->getChosenNames());
        facts.sourceChosenModeKnown = true;
        facts.setCold(&rules::CardFactsCold::sourceChosenMode, source->getChosenMode());
        facts.chosenCardKnown = true;
        const QList<Server_Card *> chosenCards = source->getChosenCards();
        facts.isChosenCard =
            std::any_of(chosenCards.cbegin(), chosenCards.cend(), [card](const Server_Card *c) { return c == card; });
        facts.imprintedKnown = true;
        const QList<Server_Card *> imprinted = source->getImprintedCards();
        facts.isImprinted =
            std::any_of(imprinted.cbegin(), imprinted.cend(), [card](const Server_Card *c) { return c == card; });
    }
    facts.youControl = youControl;
    facts.isSource = isSource;
    facts.sourceAttachedTo = sourceAttachedTo;
    // greatestPower: the controller lookups of the ControlledBy forms, and of the board they compare against.
    if (const Server_CardZone *zone = card->getZone()) {
        if (auto *zonePlayer = qobject_cast<Server_Player *>(zone->getPlayer())) {
            facts.controllerId = zonePlayer->getPlayerId();
        }
    }
    facts.sourceControllerId = -1;
    if (source) {
        if (const Server_CardZone *sourceZone = source->getZone()) {
            if (auto *sourcePlayer = qobject_cast<Server_Player *>(sourceZone->getPlayer())) {
                facts.sourceControllerId = sourcePlayer->getPlayerId();
            }
        }
    }
    // The source-relative players an `EnchantedPlayerCtrl` / `EnchantedControllerCtrl` (or their
    // `ControlledBy <spec>` spellings) can name, and the player a permanent entered the battlefield under.
    facts.sourceKnown = source != nullptr;
    if (source) {
        facts.setCold(&rules::CardFactsCold::sourceEnchantedPlayerId, source->getEnchantedPlayerId());
        if (const Server_Card *host = source->getParentCard(); host && host->getZone()) {
            if (auto *hostPlayer = qobject_cast<Server_Player *>(host->getZone()->getPlayer())) {
                facts.setCold(&rules::CardFactsCold::sourceHostControllerId, hostPlayer->getPlayerId());
            }
        }
    }
    facts.enteredUnderId = card->getDefaultControllerId();
    // A card outside the battlefield and the stack sits in its owner's zone, so the owner is that zone's
    // player. On the battlefield the owner is recorded on the card when it is created (a control change moves it
    // between battlefields, the owner stays); -1 there means unknown, never "not yours". A spell on the stack is in
    // its caster's zone, not its owner's, so it stays unknown unless a caller resolves the owner.
    if (const Server_CardZone *zone = card->getZone(); zone && zone->getPlayer()) {
        if (Server_Game *zoneGame = zone->getPlayer()->getGame()) {
            // OwnedBy Player.Active: the player whose turn it is, in every zone.
            facts.activePlayerId = zoneGame->turn().getActivePlayer();
        }
        // IsCorrupted: the poison counters of the card's controller (outside the battlefield, of the player
        // whose zone holds it - its owner). Geth's Summons targets a creature card in a corrupted player's
        // graveyard, so this is read in every zone, not only on the battlefield.
        if (auto *controller = qobject_cast<Server_Player *>(zone->getPlayer())) {
            facts.controllerIsCorruptedKnown = true;
            facts.controllerIsCorrupted = controllerIsCorrupted(controller);
            // `ControlledBy Player.wasDealtCombatDamageThisTurnBy <sel> GE<n>`: the distinct sources that dealt
            // combat damage to that player this turn (one entry per source, however many times it hit).
            const std::shared_ptr<const rules::TurnHistory> damageHistory =
                controller->getGame() ? controller->getGame()->getTurnHistory() : nullptr;
            if (damageHistory && !damageHistory->damageTruncated) {
                facts.controllerDamagersKnown = true;
                if (facts.cold && !facts.coldData().controllerDamagers.empty()) {
                    facts.mutableCold().controllerDamagers.clear(); // facts can be filled more than once
                }
                QSet<QPair<quintptr, int>> seen;
                for (const rules::TurnDamageEvent &damage : damageHistory->damageEvents) {
                    if (!damage.combat || damage.amount <= 0 || damage.recipientPlayerId != controller->getPlayerId() ||
                        seen.contains(damage.source)) {
                        continue;
                    }
                    seen.insert(damage.source);
                    facts.mutableCold().controllerDamagers.push_back(damage.sourceFacts);
                }
                if (source) {
                    // `Player.wasDealtCombatDamageThisTurnBySource`: the ability's source is one of those damagers.
                    const auto key = qMakePair(source->getSerial(),
                                               sourceZoneChanges >= 0 ? sourceZoneChanges : source->getZoneChanges());
                    facts.controllerDamagedBySourceKnown = true;
                    facts.controllerDamagedBySource = seen.contains(key);
                }
            }
        }
        const QString &zoneName = zone->getName();
        if (zoneName == QLatin1String(ZoneNames::TABLE)) {
            if (card->getOwnerPlayerId() >= 0) {
                facts.ownerId = card->getOwnerPlayerId();
                // youOwn is only certain when the caller named the resolving player (you, or the source's
                // controller); otherwise leave the question open rather than guess.
                const int you = youControl ? zone->getPlayer()->getPlayerId() : facts.sourceControllerId;
                if (you >= 0) {
                    facts.ownerKnown = true;
                    facts.youOwn = facts.ownerId == you;
                }
            }
        } else if (zoneName != QLatin1String(ZoneNames::STACK)) {
            facts.ownerId = zone->getPlayer()->getPlayerId();
            // youOwn is only certain when the caller named the resolving player (source controller) or the card is
            // theirs; otherwise leave the question open rather than guess.
            if (youControl || facts.sourceControllerId >= 0) {
                facts.ownerKnown = true;
                facts.youOwn = youControl || facts.sourceControllerId == facts.ownerId;
            }
        }
    }
    // Only a recorded pair is read; a pair made by hand is invisible, so the selectors answer Unknown, not No.
    if (const Server_Card *partner = card->getPairedWith() ? livePartnerOf(library, card) : nullptr) {
        facts.paired = true;
        facts.pairedWithSource = source && partner == source;
    }
    if (readHost) {
        auto *cardPlayer = card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
        auto *sourcePlayer =
            (source && source->getZone()) ? qobject_cast<Server_Player *>(source->getZone()->getPlayer()) : nullptr;
        Server_Game *game = cardPlayer ? cardPlayer->getGame() : (sourcePlayer ? sourcePlayer->getGame() : nullptr);
        BoardEvalCache *cache = game ? activeEvalCache(game, library) : nullptr;
        // ControllerControls<sel>: the permanents the card's controller controls, by type word, from one board
        // pass cached per board read. Only a battlefield permanent has a controller, and a type-changing static
        // makes every type count unreadable (the property then answers Unknown).
        if (cache && cardPlayer && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
            !CastPreviewOverlay::anyTableCardOverlaid() && !anyTypeChangingStatic(livePlayers(game), library)) {
            if (!cache->printedTypeCountsBuilt.contains(cardPlayer)) {
                QHash<QString, int> counts;
                for (const Server_Card *perm : permanentsOf(cardPlayer)) {
                    if (perm->getFaceDown() || !exists(perm) || perm->isOfferedTrigger()) {
                        continue;
                    }
                    const rules::CardFace *face = printedFaceOf(library, perm);
                    if (!face) {
                        continue;
                    }
                    for (const QString &type : face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        ++counts[type];
                    }
                }
                cache->printedTypeCounts.insert(cardPlayer, counts);
                cache->printedTypeCountsBuilt.insert(cardPlayer);
            }
            facts.controllerPermanentCountsKnown = true;
            facts.setBoardContext(&rules::CardFactsBoardContext::controllerPermanentCounts,
                                  cache->printedTypeCounts.value(cardPlayer));
        }
        if (!baseHit && game) {
            if (cache) {
                if (!cache->globalNamesBuilt) {
                    cache->globalNamesBuilt = true;
                    bool allGyKnown = true;
                    bool bfKnown = true;
                    bool nonTokenKnown = true;
                    for (const Server_Player *p : livePlayers(game)) {
                        if (const Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE, nullptr)) {
                            for (const Server_Card *c : grave->getCards()) {
                                appendCardName(library, c, cache->graveyardNames, allGyKnown);
                            }
                        }
                        for (const Server_Card *perm : permanentsOf(p)) {
                            if (perm->isOfferedTrigger()) {
                                continue;
                            }
                            appendCardName(library, perm, cache->battlefieldNames, bfKnown);
                            bool tokenKnown = false;
                            if (isNonTokenPermanent(library, perm, tokenKnown)) {
                                appendCardName(library, perm, cache->nonTokenNames, nonTokenKnown);
                            } else if (!tokenKnown) {
                                nonTokenKnown = false;
                            }
                        }
                    }
                    cache->graveyardNames.known = allGyKnown;
                    cache->battlefieldNames.known = bfKnown;
                    cache->nonTokenNames.known = nonTokenKnown;
                }
                facts.setBoardContext(&rules::CardFactsBoardContext::graveyardNames, cache->graveyardNames);
                facts.setBoardContext(&rules::CardFactsBoardContext::battlefieldNames, cache->battlefieldNames);
                facts.setBoardContext(&rules::CardFactsBoardContext::nonTokenNames, cache->nonTokenNames);
            } else {
                auto &bctx = facts.mutableBoardContext();
                bool allGyKnown = true;
                bool bfKnown = true;
                bool nonTokenKnown = true;
                for (const Server_Player *p : livePlayers(game)) {
                    if (const Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE, nullptr)) {
                        for (const Server_Card *c : grave->getCards()) {
                            appendCardName(library, c, bctx.graveyardNames, allGyKnown);
                        }
                    }
                    for (const Server_Card *perm : permanentsOf(p)) {
                        if (perm->isOfferedTrigger()) {
                            continue;
                        }
                        appendCardName(library, perm, bctx.battlefieldNames, bfKnown);
                        bool tokenKnown = false;
                        if (isNonTokenPermanent(library, perm, tokenKnown)) {
                            appendCardName(library, perm, bctx.nonTokenNames, nonTokenKnown);
                        } else if (!tokenKnown) {
                            nonTokenKnown = false;
                        }
                    }
                }
                bctx.graveyardNames.known = allGyKnown;
                bctx.battlefieldNames.known = bfKnown;
                bctx.nonTokenNames.known = nonTokenKnown;
            }
        }
        if (baseMap && !baseHit && keepable.keep()) {
            rules::CardFacts cachedBase = facts;
            cachedBase.youControl = false;
            cachedBase.isSource = false;
            cachedBase.sourceAttachedTo = false;
            cachedBase.sourceChosenKnown = false;
            cachedBase.sourceChosenModeKnown = false;
            if (cachedBase.cold) {
                auto &c = cachedBase.mutableCold();
                c.sourceChosenType.clear();
                c.sourceChosenColor.clear();
                c.sourceChosenName.clear();
                c.sourceChosenNames.clear();
                c.sourceChosenMode.clear();
            }
            cachedBase.sourceControllerId = -1;
            // ownerKnown/youOwn were judged against that source: the zone's owner id stays, the comparison does not.
            cachedBase.ownerKnown = false;
            cachedBase.youOwn = false;
            cachedBase.pairedWithSource = false;
            cachedBase.chosenCardKnown = false;
            cachedBase.isChosenCard = false;
            cachedBase.imprintedKnown = false;
            cachedBase.isImprinted = false;
            baseMap->insert(key, cachedBase, reads.bits());
        }
        // `Above`: the card is above the source in the same graveyard. The server keeps the top card first, so a
        // lower index is above. Read after the base-facts caches: it is relative to the source of this read.
        // A source that is not in this graveyard (left it, e.g. exiled with its trigger on the stack) has nothing above
        // it: the facts are known and negative, so an intervening-if recheck lapses instead of reading Unknown.
        if (source && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::GRAVE)) {
            const QList<Server_Card *> &zoneCards = card->getZone()->getCards();
            int selfIndex = -1;
            int sourceIndex = -1;
            for (int i = 0; i < zoneCards.size(); ++i) {
                if (zoneCards.at(i) == card) {
                    selfIndex = i;
                }
                if (zoneCards.at(i) == source) {
                    sourceIndex = i;
                }
            }
            if (selfIndex >= 0) {
                facts.aboveSourceKnown = true;
                facts.aboveSource = sourceIndex >= 0 && selfIndex < sourceIndex;
                facts.directlyAboveSource = sourceIndex >= 0 && selfIndex == sourceIndex - 1;
            }
        }
        const bool cardOffTable = !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE);
        std::optional<bool> tableMutable;
        auto isTableMutable = [&]() {
            if (knownTypesMutable) {
                return *knownTypesMutable;
            }
            if (!tableMutable) {
                tableMutable = (game && !grantingTypes && cardOffTable)
                                   ? anyTypeChangingStatic(livePlayers(game), library)
                                   : false;
            }
            return *tableMutable;
        };
        auto onTable = [](const Server_Card *c) { return serverrules::onBattlefield(c); };
        // `sharesNameWith ChosenCard|Imprinted` and `sharesCreatureTypeWith ChosenCard|Imprinted`.
        auto fillCardSetRefs = [&](const QList<Server_Card *> &cards, rules::CardFacts::NameRef &names,
                                   rules::CardFacts::CreatureTypeRef &typeRef, rules::CardFacts::ColorRef &colorRef) {
            bool namesKnown = true;
            typeRef.known = true;
            colorRef.known = true;
            names.manaValues.known = true;
            for (const Server_Card *c : cards) {
                if (!c || !exists(c)) {
                    continue;
                }
                appendCardName(library, c, names, namesKnown);
                const rules::CardFacts cf =
                    (c == card) ? facts : buildFacts(library, c, false, false, false, nullptr, false);
                typeRef.known = typeRef.known && cf.typesKnown;
                typeRef.typesMutable = typeRef.typesMutable || cf.typesMutable || (onTable(c) && isTableMutable());
                typeRef.changeling = typeRef.changeling || cf.changeling;
                for (const QString &t : cf.types) {
                    if (!typeRef.types.contains(t)) {
                        typeRef.types.append(t);
                    }
                }
                colorRef.known = colorRef.known && cf.colorsKnown;
                for (const QString &color : cf.colors) {
                    if (!colorRef.colors.contains(color)) {
                        colorRef.colors.append(color);
                    }
                }
                // SharesCMCWith reads the set's mana values; one unreadable card only costs the definite No.
                if (cf.cmcKnown) {
                    if (!names.manaValues.values.contains(cf.cmc)) {
                        names.manaValues.values.append(cf.cmc);
                    }
                } else {
                    names.manaValues.known = false;
                }
            }
            names.known = namesKnown;
        };
        if (source) {
            auto &sbctx = facts.mutableBoardContext();
            if (source == card) {
                fillNameRefFromFacts(facts, sbctx.sourceNameRef);
                fillTypeRefFromFacts(facts, onTable(source) && isTableMutable(), sbctx.sourceTypeRef);
                fillColorRefFromFacts(facts, sbctx.sourceColorRef);
            } else {
                const rules::CardFacts src = buildFacts(library, source, false, true, false, nullptr, false);
                fillNameRefFromFacts(src, sbctx.sourceNameRef);
                fillTypeRefFromFacts(src, onTable(source) && isTableMutable(), sbctx.sourceTypeRef);
                fillColorRefFromFacts(src, sbctx.sourceColorRef);
            }
            const QList<Server_Card *> chosenCards = source->getChosenCards();
            if (chosenCards.isEmpty()) {
                facts.chosenCardsEmptyKnown = true;
            } else {
                auto &c = facts.mutableCold();
                fillCardSetRefs(chosenCards, c.chosenCardNames, c.chosenCardTypeRef, c.chosenCardColorRef);
            }
            const QList<Server_Card *> imprintedCards = source->getImprintedCards();
            if (imprintedCards.isEmpty()) {
                facts.imprintedCardsEmptyKnown = true;
            } else {
                auto &c = facts.mutableCold();
                fillCardSetRefs(imprintedCards, c.imprintedNames, c.imprintedTypeRef, c.imprintedColorRef);
            }
            if (const Server_Card *hostCard = source->getParentCard(); hostCard && exists(hostCard)) {
                auto &c = facts.mutableCold();
                if (hostCard == card) {
                    fillNameRefFromFacts(facts, c.attachedHostNameRef);
                    fillTypeRefFromFacts(facts, onTable(hostCard) && isTableMutable(), c.attachedHostTypeRef);
                    fillColorRefFromFacts(facts, c.attachedHostColorRef);
                } else {
                    const rules::CardFacts host = buildFacts(library, hostCard, false, false, false, nullptr, false);
                    fillNameRefFromFacts(host, c.attachedHostNameRef);
                    fillTypeRefFromFacts(host, onTable(hostCard) && isTableMutable(), c.attachedHostTypeRef);
                    fillColorRefFromFacts(host, c.attachedHostColorRef);
                }
            }
        }
        // `sharesNameWith|sharesCreatureTypeWith|sharesCardTypeWith Targeted|TriggeredCard`, only when the
        // resolving caller opened a RefCardsScope; otherwise the references stay unknown and the ability stays manual.
        // The nested buildFacts calls of the fill below must not fill again (targeted <-> triggered would recurse
        // without end), so only the outermost call does.
        static thread_local bool fillingScopedRefs = false;
        bool triggeredCardFilled = false;
        if (const RefCardsScope *refs = fillingScopedRefs ? nullptr : RefCardsScope::current()) {
            const rules::ScopedValue<bool> filling(fillingScopedRefs, true);
            if (refs->targetedSet) {
                auto &c = facts.mutableCold();
                fillCardSetRefs(refs->targeted ? QList<Server_Card *>{const_cast<Server_Card *>(refs->targeted)}
                                               : QList<Server_Card *>{},
                                c.targetedNames, c.targetedTypeRef, c.targetedColorRef);
            }
            if (refs->triggeredSet) {
                auto &c = facts.mutableCold();
                fillCardSetRefs(refs->triggered ? QList<Server_Card *>{const_cast<Server_Card *>(refs->triggered)}
                                                : QList<Server_Card *>{},
                                c.triggeredCardNames, c.triggeredCardTypeRef, c.triggeredCardColorRef);
                triggeredCardFilled = true;
                c.triggeredCardOwnerId = ownerIdOfCard(refs->triggered);
            }
            // The resolve's memory, as live lists the resolver keeps while it plans. The memory lists have no
            // shares-<colour> reference, so their colours are filled into a scratch ref that nobody reads.
            rules::CardFacts::ColorRef unusedColorRef;
            if (refs->rememberedCards) {
                auto &c = facts.mutableCold();
                fillCardSetRefs(*refs->rememberedCards, c.rememberedRef.names, c.rememberedRef.types, unusedColorRef);
            }
            if (refs->exiledCards) {
                auto &c = facts.mutableCold();
                fillCardSetRefs(*refs->exiledCards, c.exiledRef.names, c.exiledRef.types, unusedColorRef);
            }
            const auto fillFactsSetRef = [](const QList<rules::CardFacts> &list, rules::CardFacts::CardSetRef &out) {
                bool namesKnown = true;
                out.types.known = true;
                out.names.manaValues.known = true;
                out.colors.known = true;
                for (const rules::CardFacts &cf : list) {
                    out.colors.known = out.colors.known && cf.colorsKnown;
                    for (const QString &color : cf.colors) {
                        if (!out.colors.colors.contains(color)) {
                            out.colors.colors.append(color);
                        }
                    }
                    if (cf.nameKnown) {
                        if (!out.names.names.contains(cf.name)) {
                            out.names.names.append(cf.name);
                        }
                    } else if (!cf.nameless) {
                        namesKnown = false;
                    }
                    if (cf.cmcKnown) {
                        if (!out.names.manaValues.values.contains(cf.cmc)) {
                            out.names.manaValues.values.append(cf.cmc);
                        }
                    } else {
                        out.names.manaValues.known = false;
                    }
                    out.types.known = out.types.known && cf.typesKnown;
                    out.types.typesMutable = out.types.typesMutable || cf.typesMutable;
                    out.types.changeling = out.types.changeling || cf.changeling;
                    for (const QString &t : cf.types) {
                        if (!out.types.types.contains(t)) {
                            out.types.types.append(t);
                        }
                    }
                }
                out.names.known = namesKnown;
            };
            if (refs->sacrificedFacts) {
                auto &c = facts.mutableCold();
                fillFactsSetRef(*refs->sacrificedFacts, c.sacrificedRef);
                // CONNECT: `AttachedBy Sacrificed` is the host the sacrificed attachment was on. The paid facts were
                // built while it was still attached, so each carries the host's facts.
                rules::CardFacts::CreatureTypeRef &hostRef = c.attachedBySacrificedTypeRef;
                hostRef.known = true;
                for (const rules::CardFacts &cf : *refs->sacrificedFacts) {
                    const auto &hostFacts = cf.coldData().attachedToFacts;
                    if (!hostFacts) {
                        hostRef.known = false;
                        continue;
                    }
                    hostRef.typesMutable = hostRef.typesMutable || hostFacts->typesMutable;
                    hostRef.changeling = hostRef.changeling || hostFacts->changeling;
                    hostRef.known = hostRef.known && hostFacts->typesKnown;
                    for (const QString &type : hostFacts->types) {
                        if (!hostRef.types.contains(type)) {
                            hostRef.types.append(type);
                        }
                    }
                }
            }
            if (refs->discardedFacts) {
                fillFactsSetRef(*refs->discardedFacts, facts.mutableCold().discardedRef);
            }
        }
        // The offered trigger's objects, built once per resolve (the same for every judged card) so
        // `shares...With TriggeredCards|TriggeredAttacker` and the card-type/name forms read them in a real trigger.
        if (const TriggeredObjectsScope *objects = TriggeredObjectsScope::current()) {
            auto &mutableObjects = const_cast<TriggeredObjectsScope &>(*objects);
            if (!mutableObjects.refsBuilt) {
                mutableObjects.refsBuilt = true;
                const auto buildSetRef = [&](const QList<Server_Card *> &cards, rules::CardFacts::CardSetRef &out,
                                             rules::CardFacts::ColorRef *colors = nullptr) {
                    bool namesKnown = true;
                    out.types.known = true;
                    out.names.manaValues.known = true;
                    if (colors) {
                        colors->known = true;
                    }
                    for (const Server_Card *c : cards) {
                        if (!c || !exists(c)) {
                            continue;
                        }
                        appendCardName(library, c, out.names, namesKnown);
                        const rules::CardFacts cf = buildFacts(library, c, false, false, false, nullptr, false);
                        if (cf.cmcKnown) {
                            if (!out.names.manaValues.values.contains(cf.cmc)) {
                                out.names.manaValues.values.append(cf.cmc);
                            }
                        } else {
                            out.names.manaValues.known = false;
                        }
                        out.types.known = out.types.known && cf.typesKnown;
                        out.types.typesMutable = out.types.typesMutable || cf.typesMutable;
                        out.types.changeling = out.types.changeling || cf.changeling;
                        for (const QString &t : cf.types) {
                            if (!out.types.types.contains(t)) {
                                out.types.types.append(t);
                            }
                        }
                        if (colors) {
                            // `Triggered.SharesColorWith`: the trigger card's colours.
                            colors->known = colors->known && cf.colorsKnown;
                            for (const QString &color : cf.colors) {
                                if (!colors->colors.contains(color)) {
                                    colors->colors.append(color);
                                }
                            }
                        }
                    }
                    out.names.known = namesKnown;
                };
                buildSetRef({const_cast<Server_Card *>(objects->triggeredCard)}, mutableObjects.triggeredCardRefCache,
                            &mutableObjects.triggeredCardColorRefCache);
                buildSetRef({const_cast<Server_Card *>(objects->triggeredAttacker)},
                            mutableObjects.triggeredAttackerRefCache);
                QList<Server_Card *> triggerCards;
                for (const Server_Card *c : objects->triggeredCards) {
                    triggerCards.append(const_cast<Server_Card *>(c));
                }
                for (const Server_Card *c : {objects->triggeredCard, objects->triggeredAttacker,
                                             objects->triggeredNewCard, objects->triggeredTarget}) {
                    if (c && !triggerCards.contains(const_cast<Server_Card *>(c))) {
                        triggerCards.append(const_cast<Server_Card *>(c));
                    }
                }
                buildSetRef(triggerCards, mutableObjects.triggeredCardsRefCache);
            }
            {
                auto &c = facts.mutableCold();
                if (!triggeredCardFilled) {
                    c.triggeredCardOwnerId = ownerIdOfCard(objects->triggeredCard);
                    c.triggeredCardNames = mutableObjects.triggeredCardRefCache.names;
                    c.triggeredCardTypeRef = mutableObjects.triggeredCardRefCache.types;
                    c.triggeredCardColorRef = mutableObjects.triggeredCardColorRefCache;
                }
                c.triggeredAttackerRef = mutableObjects.triggeredAttackerRefCache;
                c.triggeredCardsRef = mutableObjects.triggeredCardsRefCache;
            }
        }
        BoardEvalCache *cache_unused = cache;
        Q_UNUSED(cache_unused);
        const Server_Player *youPlayer = sourcePlayer ? sourcePlayer : (youControl ? cardPlayer : nullptr);
        if (youPlayer) {
            // `SharesColorWith TopOfLibrary` reads the colours of the top card of the source
            // controller's library. Read once per player and command when a cache is active.
            const auto readTopLibrary = [&](rules::CardFacts::ColorRef &out) {
                out.known = true;
                const Server_CardZone *deck = youPlayer->getZones().value(ZoneNames::DECK, nullptr);
                const Server_Card *top = deck && !deck->getCards().isEmpty() ? deck->getCards().first() : nullptr;
                if (!top) {
                    return; // an empty library: no top card shares a colour
                }
                if (top->getFaceDown()) {
                    out.known = false; // a face-down card's colours are hidden
                    return;
                }
                const rules::CardFacts topFacts =
                    buildFacts(library, top, false, false, false, nullptr, false, nullptr, false);
                out.known = topFacts.colorsKnown;
                out.colors = topFacts.colors;
            };
            if (cache) {
                BoardEvalCache::PlayerNameCache &topCache = cache->playerNames[youPlayer];
                if (!topCache.topLibraryBuilt) {
                    topCache.topLibraryBuilt = true;
                    readTopLibrary(topCache.topLibraryColorRef);
                }
                facts.setBoardContext(&rules::CardFactsBoardContext::topOfLibraryColorRef, topCache.topLibraryColorRef);
            } else {
                readTopLibrary(facts.mutableBoardContext().topOfLibraryColorRef);
            }
            if (cache) {
                BoardEvalCache::PlayerNameCache &pCache = cache->playerNames[youPlayer];
                if (!pCache.built) {
                    pCache.built = true;
                    bool gyKnown = true;
                    if (const Server_CardZone *grave = youPlayer->getZones().value(ZoneNames::GRAVE, nullptr)) {
                        for (const Server_Card *c : grave->getCards()) {
                            appendCardName(library, c, pCache.yourGraveyardNames, gyKnown);
                        }
                    }
                    pCache.yourGraveyardNames.known = gyKnown;

                    bool roomKnown = true;
                    for (const Server_Card *perm : permanentsOf(youPlayer)) {
                        if (perm->isOfferedTrigger()) {
                            continue;
                        }
                        rules::CardFacts::NameRef single;
                        bool permKnown = true;
                        appendCardName(library, perm, single, permKnown);
                        if (!permKnown) {
                            ++pCache.unknownNameCards;
                        }
                        for (const QString &n : single.names) {
                            if (++pCache.nameCounts[n] == 1) {
                                pCache.allBattlefieldNames.append(n);
                            }
                        }
                        pCache.byCard.insert(perm, {perm, permKnown, std::move(single.names)});

                        if (isRoomPermanent(library, perm)) {
                            if (!perm->getCopyOf().isEmpty()) {
                                roomKnown = false;
                            } else {
                                for (const QString &door : perm->getUnlockedDoors()) {
                                    if (!pCache.roomYouCtrlNames.names.contains(door)) {
                                        pCache.roomYouCtrlNames.names.append(door);
                                    }
                                }
                            }
                        }
                    }
                    pCache.roomYouCtrlNames.known = roomKnown;
                }
                const auto selfIt = pCache.byCard.constFind(card);
                const bool hasSelf = selfIt != pCache.byCard.cend();
                const int selfUnknown = (hasSelf && !selfIt->known) ? 1 : 0;
                bool anyUnique = false;
                if (hasSelf) {
                    for (const QString &n : selfIt->names) {
                        if (pCache.nameCounts.value(n) <= 1) {
                            anyUnique = true;
                            break;
                        }
                    }
                }
                const bool otherKnown = (pCache.unknownNameCards - selfUnknown == 0);
                // When `!source` and this card shares no unique name to exclude, reuse one BoardContext per player
                // instead of COW-detaching a 552 B copy on every card after a base-facts cache hit.
                if (!source && cardPlayer == youPlayer && cache->globalNamesBuilt && pCache.topLibraryBuilt &&
                    (!hasSelf || (selfUnknown == 0 && !anyUnique))) {
                    if (!pCache.sharedBoardContext ||
                        pCache.sharedBoardContextHasCounts != facts.controllerPermanentCountsKnown) {
                        rules::detail::ColdPtr<rules::CardFactsBoardContext> shared;
                        auto &s = shared.mut();
                        s.graveyardNames = cache->graveyardNames;
                        s.battlefieldNames = cache->battlefieldNames;
                        s.nonTokenNames = cache->nonTokenNames;
                        if (facts.controllerPermanentCountsKnown) {
                            s.controllerPermanentCounts = cache->printedTypeCounts.value(cardPlayer);
                        }
                        s.yourGraveyardNames = pCache.yourGraveyardNames;
                        s.roomYouCtrlNames = pCache.roomYouCtrlNames;
                        s.otherYourBattlefieldNames.known = (pCache.unknownNameCards == 0);
                        s.otherYourBattlefieldNames.names = pCache.allBattlefieldNames;
                        s.topOfLibraryColorRef = pCache.topLibraryColorRef;
                        pCache.sharedBoardContext = std::move(shared);
                        pCache.sharedBoardContextHasCounts = facts.controllerPermanentCountsKnown;
                    }
                    facts.boardContext = pCache.sharedBoardContext;
                } else {
                    facts.setBoardContext(&rules::CardFactsBoardContext::yourGraveyardNames, pCache.yourGraveyardNames);
                    facts.setBoardContext(&rules::CardFactsBoardContext::roomYouCtrlNames, pCache.roomYouCtrlNames);
                    rules::CardFacts::NameRef otherNames;
                    otherNames.known = otherKnown;
                    otherNames.names = pCache.allBattlefieldNames;
                    if (anyUnique) {
                        for (const QString &n : selfIt->names) {
                            if (pCache.nameCounts.value(n) <= 1) {
                                otherNames.names.removeOne(n);
                            }
                        }
                    }
                    facts.setBoardContext(&rules::CardFactsBoardContext::otherYourBattlefieldNames, otherNames);
                }
            } else {
                auto &bctx = facts.mutableBoardContext();
                bool gyKnown = true;
                if (const Server_CardZone *grave = youPlayer->getZones().value(ZoneNames::GRAVE, nullptr)) {
                    for (const Server_Card *c : grave->getCards()) {
                        appendCardName(library, c, bctx.yourGraveyardNames, gyKnown);
                    }
                }
                bctx.yourGraveyardNames.known = gyKnown;

                bool otherKnown = true;
                bool roomKnown = true;
                for (const Server_Card *perm : permanentsOf(youPlayer)) {
                    if (perm->isOfferedTrigger()) {
                        continue;
                    }
                    if (perm != card) {
                        appendCardName(library, perm, bctx.otherYourBattlefieldNames, otherKnown);
                    }
                    if (isRoomPermanent(library, perm)) {
                        if (!perm->getCopyOf().isEmpty()) {
                            roomKnown = false;
                        } else {
                            for (const QString &door : perm->getUnlockedDoors()) {
                                if (!bctx.roomYouCtrlNames.names.contains(door)) {
                                    bctx.roomYouCtrlNames.names.append(door);
                                }
                            }
                        }
                    }
                }
                bctx.otherYourBattlefieldNames.known = otherKnown;
                bctx.roomYouCtrlNames.known = roomKnown;
            }
            // ThisTurnEnteredYourHand: the card is in your hand now and entered its zone this turn. Anywhere else the
            // history does not record whose hand it entered, so it stays unknown there.
            if (const Server_CardZone *zone = card->getZone();
                zone && zone->getName() == QLatin1String(ZoneNames::HAND) &&
                qobject_cast<Server_Player *>(zone->getPlayer()) == youPlayer) {
                facts.enteredYourHandKnown = facts.enteredKnown;
                facts.enteredYourHand = facts.enteredKnown && facts.enteredThisTurn;
            }
        }
    }
    applyAbilityChanges(library, card, facts);
    // `foretold`: kept here, after the base-facts caches, because whether the resolving player may know it depends
    // on who is asking: a face-down exiled card's foretold state is hidden from the other players.
    facts.foretoldKnown = !card->getFaceDown() || youControl;
    facts.foretold = card->getForetoldEpoch() >= 0;
    // `IsSuspected`: the designation the server keeps on the card (Server_Card::isSuspected). Like `foretold`, it is
    // read after the base-facts caches: a face-down card of another player is hidden, so its answer is Unknown, not No.
    facts.suspectedKnown = !card->getFaceDown() || youControl;
    facts.isSuspected = card->isSuspected();
    if (noHostCache && keepable.keep()) {
        noHostCache->sourceFactsNoHost.insert(key, facts, reads.bits());
    }
    overlayTriggeredObjects(facts, card);
    return facts;
}
} // namespace

rules::CardFacts::NameRef
nonTokenNamesExcluding(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *excluded)
{
    rules::CardFacts::NameRef out;
    bool known = true;
    for (const Server_Player *p : livePlayers(game)) {
        for (const Server_Card *perm : permanentsOf(p)) {
            if (perm == excluded || perm->isOfferedTrigger()) {
                continue;
            }
            bool tokenKnown = false;
            if (isNonTokenPermanent(library, perm, tokenKnown)) {
                appendCardName(library, perm, out, known);
            } else if (!tokenKnown) {
                known = false;
            }
        }
    }
    out.known = known;
    return out;
}

namespace
{
thread_local const RefCardsScope *activeRefCards = nullptr;
thread_local quint64 refCardsScopeSerials = 0;
} // namespace

RefCardsScope::RefCardsScope(const Server_Card *targetedCard,
                             bool hasTargeted,
                             const Server_Card *triggeredCard,
                             bool hasTriggered,
                             const QList<Server_Card *> *remembered,
                             const QList<rules::CardFacts> *sacrificed,
                             const QList<rules::CardFacts> *discarded,
                             const QList<Server_Card *> *exiled)
    : targeted(targetedCard), triggered(triggeredCard), targetedSet(hasTargeted), triggeredSet(hasTriggered),
      rememberedCards(remembered), sacrificedFacts(sacrificed), discardedFacts(discarded), exiledCards(exiled),
      serial(++refCardsScopeSerials), previous(activeRefCards)
{
    activeRefCards = this;
}

RefCardsScope::~RefCardsScope()
{
    activeRefCards = previous;
}

const RefCardsScope *RefCardsScope::current()
{
    return activeRefCards;
}

namespace
{
thread_local const TriggeredObjectsScope *activeTriggeredObjects = nullptr;
}

TriggeredObjectsScope::TriggeredObjectsScope(const Server_Card *triggeredCard,
                                             const Server_Card *triggeredAttacker,
                                             const Server_Card *triggeredNewCard,
                                             const Server_Card *triggeredTarget,
                                             bool triggeredTargetKnown,
                                             const QList<Server_Card *> &triggeredCards,
                                             bool triggeredCardsKnown,
                                             std::optional<int> xValue,
                                             const QString &producedMana,
                                             bool producedKnown,
                                             bool triggeredAttackerKnown)
    : triggeredCard(triggeredCard), triggeredAttacker(triggeredAttacker),
      triggeredAttackerKnown(triggeredAttackerKnown || triggeredAttacker), triggeredNewCard(triggeredNewCard),
      triggeredTarget(triggeredTarget), triggeredTargetKnown(triggeredTargetKnown),
      triggeredCardsKnown(triggeredCardsKnown), xValue(xValue), producedMana(producedMana),
      producedKnown(producedKnown), previous(activeTriggeredObjects)
{
    for (const Server_Card *batchCard : triggeredCards) {
        this->triggeredCards.append(batchCard);
    }
    activeTriggeredObjects = this;
}

TriggeredObjectsScope::~TriggeredObjectsScope()
{
    activeTriggeredObjects = previous;
}

const TriggeredObjectsScope *TriggeredObjectsScope::current()
{
    return activeTriggeredObjects;
}

std::shared_ptr<const rules::TurnHistory> turnHistoryFor(Server_Game *game);

std::optional<QList<Server_Card *>>
storedMemoryCards(const rules::CardScriptLibrary &library, const Server_Card *source, Server_Game *game)
{
    if (!source) {
        return std::nullopt;
    }
    if (!source->isRememberedKnown()) {
        const rules::CardFace *face = source->isRememberedMissed() ? nullptr : faceOf(library, source);
        if (!face) {
            return std::nullopt;
        }
        const rules::MemoryUse use = rules::memoryUseOf(*face);
        if (!use.persistsRemembered || use.writerUnsupported || use.writesAsItEnters) {
            return std::nullopt;
        }
        return QList<Server_Card *>(); // nothing wrote it yet, and every writer is automated: it holds nothing
    }
    QList<Server_Card *> cards = source->getRememberedCards();
    const std::shared_ptr<const rules::TurnHistory> history = turnHistoryFor(game);
    if (history && !history->castsTruncated) {
        for (Server_Card *card : source->getRememberedCardsEvenMoved()) {
            if (cards.contains(card)) {
                continue;
            }
            for (const rules::TurnCast &cast : history->casts) {
                if (cast.card == card->getSerial()) {
                    cards.append(card);
                    break;
                }
            }
        }
    }
    return cards;
}

std::shared_ptr<const rules::TurnHistory> turnHistoryFor(Server_Game *game)
{
    const std::shared_ptr<const rules::TurnHistory> history =
        game ? game->getTurnHistory() : std::shared_ptr<const rules::TurnHistory>();
    const TriggeredObjectsScope *objects = TriggeredObjectsScope::current();
    if (!history || !objects) {
        return history;
    }
    // Shallow copy: the lists and hashes share their storage until something edits them. The identities are plain
    // numbers, so the copy stays safe after the cards are gone.
    auto scoped = std::make_shared<rules::TurnHistory>(*history);
    scoped->triggeredObjects.card = objectSerial(objects->triggeredCard);
    scoped->triggeredObjects.attacker = objectSerial(objects->triggeredAttacker);
    scoped->triggeredObjects.newCard = objectSerial(objects->triggeredNewCard);
    scoped->triggeredObjects.target = objectSerial(objects->triggeredTarget);
    scoped->triggeredObjects.targetKnown = objects->triggeredTargetKnown;
    return scoped;
}

Server_Card *livePartnerOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    Server_Card *partner = card ? card->getPairedWith() : nullptr;
    if (!partner || partner->getPairedWith() != card || !card->getZone() || !partner->getZone() ||
        card->getZone() != partner->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
        return nullptr; // the pair is recorded on both sides, on one battlefield (a move or control change ends it)
    }
    // The partner's own facts read the pair too; the guard stops that from asking this again.
    if (checkingPair) {
        return partner;
    }
    const rules::ScopedValue<bool> pairing(checkingPair, true);
    bool bothCreatures = true;
    for (const Server_Card *c : {card, static_cast<const Server_Card *>(partner)}) {
        const rules::CardFacts facts = factsOf(library, c, true, false, false, nullptr, false);
        if (facts.typesKnown && !facts.types.contains(QStringLiteral("Creature"))) {
            bothCreatures = false; // stopped being a creature: the pair ends
        }
    }
    return bothCreatures ? partner : nullptr;
}

namespace
{
/// While a board is being read for greatestPower, the facts built for its cards must not read one again.
thread_local bool fillingPowerExtremes = false;

/// The RefCardsScope a read is taken in, and the objects it lends: a read kept for it is served again only while
/// both are the same.
RefScopeKey refScopeKey(const RefCardsScope &refs)
{
    auto sizeOf = [](const auto *list) { return list ? static_cast<qint64>(list->size()) : qint64(-1); };
    auto cardsOf = [](const QList<Server_Card *> *list) -> std::optional<QList<const Server_Card *>> {
        if (!list) {
            return std::nullopt;
        }
        return QList<const Server_Card *>(list->cbegin(), list->cend());
    };
    return {static_cast<qint64>(refs.serial), cardsOf(refs.rememberedCards), cardsOf(refs.exiledCards),
            sizeOf(refs.sacrificedFacts), sizeOf(refs.discardedFacts)};
}

/// greatestPower: attaches the creature powers of the board, read once through the active BoardEvalCache. Without a
/// board read (no BoardEvalScope, or inside a trigger whose objects change the facts) nothing is attached and the
/// comparison stays Unknown instead of guessing.
void attachPowerExtremes(const rules::CardScriptLibrary &library, rules::CardFacts &facts, const Server_Card *card)
{
    if (fillingPowerExtremes || unscopedAbilityRead) {
        return;
    }
    Server_Game *game =
        card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getGame() : nullptr;
    // Asks whether a scope is open, not whether it caches, so turning the cache off changes no answer.
    if (!game || !evalScopeOpen(game, library) || TriggeredObjectsScope::current()) {
        return;
    }
    // Kept per walk state, as the BoardView cache keys it; not kept under RefCardsScope/TriggeredObjectsScope (-1).
    const int outerFlags = factsWalkFlags();
    // Under a RefCardsScope the BoardView cache keeps no board, so the open scope keeps the two reads taken
    // from it, for that RefCardsScope only (a resolve naming Remembered would otherwise read the whole board again for
    // every card it judges).
    const RefCardsScope *refs = RefCardsScope::current();
    const int refFlags = refs ? factsWalkFlagsBesideResolveObjects() : -1;
    RefScopedExtremes *refSlot = nullptr;
    RefScopeKey refKey{};
    if (refs) {
        refKey = refScopeKey(*refs);
        refSlot = refScopedExtremes(game, library, refFlags);
        if (refSlot && refSlot->filled && refSlot->refKey == refKey) {
            noteWalkRead(kKeywordWalkBit | kJudgingAbilityChangesBit);
            facts.boardRead = refSlot->boardRead;
            return;
        }
    }
    const rules::ScopedValue<bool> filling(fillingPowerExtremes, true);
    // One neutral board per BoardEvalScope: the per-controller powers don't depend on who is asking, and the
    // BoardView cache keeps every later call O(1).
    // With the cache off the open scope keeps the board instead, so a read costs the same either way.
    std::shared_ptr<const rules::BoardView> *slot =
        outerFlags >= 0 ? uncachedExtremesBoard(game, library, outerFlags) : nullptr;
    std::shared_ptr<const rules::BoardView> board = slot ? *slot : nullptr;
    if (board) {
        noteWalkRead(kKeywordWalkBit | kJudgingAbilityChangesBit);
    } else {
        const QList<Server_Player *> players = livePlayers(game);
        board = buildBoardShared(players, library, nullptr, nullptr, anyTypeChangingStatic(players, library), false);
        // Looked up again: the build may have dropped the scope's boards.
        if (slot && (slot = uncachedExtremesBoard(game, library, outerFlags))) {
            *slot = board;
        }
    }
    facts.boardRead = board->boardRead;
    // Looked up again: the build may have dropped the scope's reads.
    if (refSlot && (refSlot = refScopedExtremes(game, library, refFlags))) {
        refSlot->refKey = refKey;
        refSlot->filled = true;
        refSlot->powerExtremes = board->powerExtremes;
        refSlot->boardSummary = board->boardSummary;
        refSlot->boardRead = board->boardRead;
    }
}

/// The player "you" for one facts build: the card's controller when it is yours, else the source's controller.
int youPlayerIdOf(const rules::CardFacts &facts, bool youControl)
{
    if (youControl && facts.controllerId >= 0) {
        return facts.controllerId;
    }
    return facts.sourceControllerId;
}

bool controlledByPlayer(int playerId, const Server_Card *card, bool &known)
{
    known = false;
    if (playerId < 0 || !card || !card->getZone() || !card->getZone()->getPlayer()) {
        return false;
    }
    known = true;
    return card->getZone()->getPlayer()->getPlayerId() == playerId;
}

/// The facts of one related card (a host, an attachment or the source), built without reading its own host: a pair
/// of permanents attached to each other must not recurse.
rules::CardFacts relatedFacts(const rules::CardScriptLibrary &library,
                              const Server_Card *card,
                              int youId,
                              bool isSource,
                              bool sourceAttachedTo)
{
    bool youKnown = false;
    const bool you = controlledByPlayer(youId, card, youKnown);
    return buildFacts(library, card, you, isSource, sourceAttachedTo, nullptr, false, nullptr, false, youKnown);
}

/// BLOCK-PARTNERS: the cards @p card blocks now and blocked this turn, and the cards that blocked it this turn, as
/// nested facts: the live blocks plus the turn history's record of who blocked whom. A partner that left the
/// battlefield is a null entry. Nothing is filled without the turn history.
void fillBlockPartnerFacts(rules::CardFacts &facts,
                           const Server_Card *card,
                           const Server_Card *source,
                           const CombatState &combat)
{
    const auto *player = qobject_cast<const Server_Player *>(card->getZone()->getPlayer());
    Server_Game *game = player ? player->getGame() : nullptr;
    const auto history = game ? game->getTurnHistory() : nullptr;
    if (!history || !game->getRoom() || !game->getRoom()->getServer()->getCardScriptLibrary()) {
        return;
    }
    // A selector on a partner (`blockedValidThisTurn Creature.YouCtrl`) reads "you" as the card's controller.
    const int youId = player->getPlayerId();
    using Key = QPair<quintptr, int>;
    auto onTable = [game](int playerId, int cardId) -> const Server_Card * {
        Server_AbstractPlayer *owner = game->getPlayers().value(playerId, nullptr);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        return table ? table->getCard(cardId) : nullptr;
    };
    auto keyFor = [](const Server_Card *c) { return Key(c->getSerial(), c->getZoneChanges()); };
    const Key cardKey = keyFor(card);
    const int cardId = card->getId();
    QSet<Key> blocking;
    QSet<Key> blocked;
    QSet<Key> blockedBy;
    if (onBattlefield(card)) {
        // Compare (playerId, cardId) before calling onTable(), which scans the zone linearly.
        for (const CombatAttack &attack : combat.getAttacks()) {
            if (attack.attackerPlayerId == youId && attack.attackerCardId == cardId) {
                for (const QPair<int, int> &entry : attack.blockers) {
                    if (const Server_Card *blocker = onTable(entry.first, entry.second)) {
                        blockedBy.insert(keyFor(blocker));
                    }
                }
            }
            for (const QPair<int, int> &entry : attack.blockers) {
                if (entry.first != youId || entry.second != cardId) {
                    continue;
                }
                if (const Server_Card *attacker = onTable(attack.attackerPlayerId, attack.attackerCardId)) {
                    blocking.insert(keyFor(attacker));
                    blocked.insert(keyFor(attacker));
                }
                break;
            }
        }
    }
    for (const auto &pairs : history->blockPairsByCombat) {
        for (const auto &pair : pairs) {
            if (pair.second == cardKey) {
                blocked.insert(pair.first);
            }
            if (pair.first == cardKey) {
                blockedBy.insert(pair.second);
            }
        }
    }
    auto objectsOf = [](const QSet<Key> &keys) {
        QList<rules::CardFacts::ObjectRef> out;
        for (const Key &key : keys) {
            out.append({key.first, key.second});
        }
        return out;
    };
    facts.blockPartnersKnown = true;
    if (!blocking.isEmpty() || !blocked.isEmpty() || !blockedBy.isEmpty()) {
        auto &c = facts.mutableCold();
        c.blockingNowObjects = objectsOf(blocking);
        c.blockedThisTurnObjects = objectsOf(blocked);
        c.blockedByThisTurnObjects = objectsOf(blockedBy);
    }
    if (blocking.isEmpty() && blocked.isEmpty() && blockedBy.isEmpty()) {
        return;
    }
    struct LiveBlockPartnerSource final : rules::CardFacts::BlockPartnerSource
    {
        QPointer<Server_Game> game;
        int youId = -1;
        bool hasSource = false;
        rules::CardFacts::ObjectRef sourceRef;
        mutable QHash<rules::CardFacts::ObjectRef, std::shared_ptr<const rules::CardFacts>> cache;

        QList<std::shared_ptr<const rules::CardFacts>>
        load(const QList<rules::CardFacts::ObjectRef> &refs) const override
        {
            QList<std::shared_ptr<const rules::CardFacts>> out;
            out.reserve(refs.size());
            const rules::CardScriptLibrary *library =
                game && game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            if (!library) {
                out.fill(nullptr, refs.size());
                return out;
            }
            bool boardBuilt = false;
            QHash<quintptr, const Server_Card *> onBoard;
            const auto ensureBoard = [&]() {
                if (boardBuilt) {
                    return;
                }
                boardBuilt = true;
                // The partners still on a battlefield, found in one pass: a lookup per partner scans every zone.
                // A conceded player's cards have left the game.
                for (Server_AbstractPlayer *each : game->getPlayers()) {
                    const auto *seat = qobject_cast<const Server_Player *>(each);
                    Server_CardZone *table =
                        seat && !seat->getConceded() ? seat->getZones().value(ZoneNames::TABLE) : nullptr;
                    for (const Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                        onBoard.insert(c->getSerial(), c);
                    }
                }
            };
            for (const rules::CardFacts::ObjectRef &ref : refs) {
                if (const auto it = cache.constFind(ref); it != cache.cend()) {
                    out.append(*it);
                    continue;
                }
                ensureBoard();
                const Server_Card *partner = onBoard.value(static_cast<quintptr>(ref.first), nullptr);
                if (!partner || partner->getZoneChanges() != ref.second || !onBattlefield(partner)) {
                    cache.insert(ref, nullptr);
                    out.append(nullptr);
                    continue;
                }
                const Server_Card *liveSource = nullptr;
                if (hasSource) {
                    const Server_Card *candidate = onBoard.value(static_cast<quintptr>(sourceRef.first), nullptr);
                    if (candidate && candidate->getZoneChanges() == sourceRef.second && onBattlefield(candidate)) {
                        liveSource = candidate;
                    }
                }
                auto built = std::make_shared<rules::CardFacts>(
                    relatedFacts(*library, partner, youId, partner == liveSource,
                                 liveSource && liveSource->getParentCard() == partner));
                cache.insert(ref, built);
                out.append(built);
            }
            return out;
        }
    };
    auto loader = std::make_shared<LiveBlockPartnerSource>();
    loader->game = game;
    loader->youId = youId;
    if (source) {
        loader->hasSource = true;
        loader->sourceRef = {source->getSerial(), source->getZoneChanges()};
    }
    facts.mutableCold().blockPartnerSource = std::move(loader);
}

/// Fills the nested attachment facts `AttachedTo <sel>` / `EnchantedBy <sel>` / ... and the source-relative ones
/// (`CanEnchantSource`, ...) read. Done in factsOf, outside buildFacts, so the base-facts caches never carry them
/// across different "you"/source contexts.
void attachNestedFacts(const rules::CardScriptLibrary &library,
                       rules::CardFacts &facts,
                       const Server_Card *card,
                       const Server_Card *source,
                       bool youControl)
{
    if (grantingTypes || fillingPowerExtremes || abilityLossWalkActive() || keywordWalkRead()) {
        return; // a grant's, the board's or a keyword walk's own selector read: keep it shallow
    }
    const int youId = youPlayerIdOf(facts, youControl);
    // The host of this attachment.
    if (const Server_Card *host = card->getParentCard()) {
        facts.mutableCold().attachedToFacts = std::make_shared<rules::CardFacts>(
            relatedFacts(library, host, youId, host == source, source && source->getParentCard() == host));
    }
    // The cards attached to this card.
    facts.attachedCardsKnown = true;
    for (const Server_Card *attached : card->getAttachedCards()) {
        facts.mutableCold().attachedCardFacts.append(std::make_shared<rules::CardFacts>(
            relatedFacts(library, attached, youId, attached == source, source && source->getParentCard() == attached)));
    }
    // A Curse is attached to a player, not a permanent. The absence is known too: an Aura on a creature or
    // attached to nothing is not attached to a player (a firm No, not Unknown), and an unresolved "you" leaves
    // the You / Opponent forms open.
    const int hostPlayerId = card->getEnchantedPlayerId();
    facts.attachedToPlayerKnown = true;
    facts.setCold(&rules::CardFactsCold::attachedToPlayerId, hostPlayerId);
    facts.attachedToPlayerIsYouKnown = youId >= 0;
    facts.attachedToPlayerIsYou = youId >= 0 && hostPlayerId == youId;
    if (hostPlayerId >= 0) {
        facts.attachedToPlayerEnchantedBySource = source && source->getEnchantedPlayerId() == hostPlayerId;
    }
    // The source's own facts, for the source-relative attachment properties. Only built when something on either
    // side could read them (an Enchant/Equip restriction, or a source attached to a host).
    bool needsSource = false;
    for (const QString &keyword : facts.keywords) {
        if (keyword.startsWith(QLatin1String("Enchant:")) || keyword.startsWith(QLatin1String("Equip:"))) {
            needsSource = true;
            break;
        }
    }
    if (!needsSource && source) {
        if (const rules::CardFace *face = textBoxFaceOf(library, source)) {
            for (const QString &keyword : face->keywords) {
                if (keyword.startsWith(QLatin1String("Enchant:")) || keyword.startsWith(QLatin1String("Equip:"))) {
                    needsSource = true;
                    break;
                }
            }
        }
        needsSource = needsSource || source->getParentCard() != nullptr;
    }
    if (source && needsSource) {
        std::shared_ptr<rules::CardFacts> sourceFacts =
            std::make_shared<rules::CardFacts>(relatedFacts(library, source, youId, true, false));
        if (const Server_Card *sourceHost = source->getParentCard()) {
            sourceFacts->mutableCold().attachedToFacts =
                std::make_shared<rules::CardFacts>(relatedFacts(library, sourceHost, youId, sourceHost == card, false));
        }
        facts.mutableCold().sourceFacts = std::move(sourceFacts);
    }
}

/// `Spell.IsTargeting <sel>`: the targets of a stack object, from the arrows its caster drew from it. Done in
/// factsOf, outside buildFacts, so the base-facts caches never carry one card's targets.
void fillStackTargetFacts(const rules::CardScriptLibrary &library,
                          rules::CardFacts &facts,
                          const Server_Card *card,
                          bool youControl)
{
    if (!facts.onStackZone || !card->getZone()) {
        return;
    }
    const auto *caster = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
    if (!caster) {
        return;
    }
    facts.stackTargetsKnown = true;
    facts.mutableCold().stackCasterId = caster->getPlayerId();
    const int youId = youPlayerIdOf(facts, youControl);
    for (const Server_Arrow *arrow : caster->getArrows()) {
        if (!arrow || arrow->getStartCard() != card) {
            continue;
        }
        if (const auto *target = dynamic_cast<const Server_Card *>(arrow->getTargetItem())) {
            facts.mutableCold().targetCardFacts.append(
                std::make_shared<rules::CardFacts>(relatedFacts(library, target, youId, false, false)));
        } else if (const auto *player = dynamic_cast<const Server_Player *>(arrow->getTargetItem())) {
            facts.mutableCold().targetPlayerIds.append(player->getPlayerId());
        }
    }
}
} // namespace

void rebaseNestedYou(rules::CardFacts &facts, int youId)
{
    // The nested facts were built with "you" as the card's own controller; a watcher's `YouCtrl` on an
    // attachment (`EnchantedBy Aura.YouCtrl`) names the watcher's controller.
    const auto rebased = [youId](const std::shared_ptr<const rules::CardFacts> &nested) {
        auto copy = std::make_shared<rules::CardFacts>(*nested);
        copy->youControlKnown = youId >= 0 && copy->controllerId >= 0;
        copy->youControl = copy->youControlKnown && copy->controllerId == youId;
        return std::shared_ptr<const rules::CardFacts>(std::move(copy));
    };
    if (facts.cold) {
        if (facts.coldData().attachedToFacts) {
            facts.mutableCold().attachedToFacts = rebased(facts.coldData().attachedToFacts);
        }
        if (!facts.coldData().attachedCardFacts.isEmpty()) {
            for (std::shared_ptr<const rules::CardFacts> &attached : facts.mutableCold().attachedCardFacts) {
                attached = rebased(attached);
            }
        }
        if (facts.coldData().sourceFacts) {
            auto source = std::make_shared<rules::CardFacts>(*rebased(facts.coldData().sourceFacts));
            if (source->coldData().attachedToFacts) {
                source->mutableCold().attachedToFacts = rebased(source->coldData().attachedToFacts);
            }
            facts.mutableCold().sourceFacts = std::move(source);
        }
    }
    if (facts.attachedToPlayerKnown) {
        facts.attachedToPlayerIsYouKnown = youId >= 0;
        facts.attachedToPlayerIsYou = youId >= 0 && facts.coldData().attachedToPlayerId == youId;
    }
}

rules::CardFacts factsOf(const rules::CardScriptLibrary &library,
                         const Server_Card *card,
                         bool youControl,
                         bool isSource,
                         bool sourceAttachedTo,
                         const Server_Card *source,
                         bool needKeywords,
                         int sourceZoneChanges)
{
    // applyAbilityChanges needs a board index anyway, so with no scope around this read it is opened here, where the
    // type, colour and keyword walks can use it too. A walk already running without one reads many cards: no index
    // each.
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    std::optional<UnscopedReadScope> readScope;
    if (game && game->getAutomateCardEffects() && !evalScopeOpen(game, library) && !insideAbilityWalk()) {
        readScope.emplace(game, library);
    }
    // buildFacts overlays the resolving trigger's objects (TriggeredCard and kin) on every facts it returns.
    rules::CardFacts facts = buildFacts(library, card, youControl, isSource, sourceAttachedTo, source, true, nullptr,
                                        needKeywords, true, sourceZoneChanges);
    facts.identity = card->getSerial(); // lets a recorded snapshot (the declared attackers) be matched to its card
    // `canProduceSameManaTypeWith` compares with the card the event is about (Mana Web: the land that was tapped), not
    // with this source, so sourceProducedMana is left unread and the selector stays manual.
    attachNestedFacts(library, facts, card, source, youControl);
    fillStackTargetFacts(library, facts, card, youControl);
    attachPowerExtremes(library, facts, card);
    if (zone && zone->getPlayer()) {
        facts.holderId = zone->getPlayer()->getPlayerId(); // controller on the battlefield, owner elsewhere
    }
    return facts;
}

OwnSourceKeywords ownSourceKeywords(const rules::CardScriptLibrary &library,
                                    const Server_Card *ability,
                                    const Server_Card *sourcePermanent,
                                    bool sourceYouControl)
{
    OwnSourceKeywords out;
    if (!ability) {
        return out;
    }
    const Server_Card *recordedSource = ability->isOfferedTrigger() ? ability->getOfferedTriggerSource() : nullptr;
    const Server_Card *source = recordedSource ? recordedSource : sourcePermanent;
    if (source) {
        out.name = publicIdentityOf(source).name;
    }

    // 1. The source is still the same object on the battlefield: read its keywords live.
    if (source) {
        const Server_CardZone *zone = source->getZone();
        const bool onTable = zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && exists(source);
        const bool sameObject = !recordedSource || ability->getOfferedSourceZoneChanges() < 0 ||
                                source->getZoneChanges() == ability->getOfferedSourceZoneChanges();
        if (onTable && sameObject) {
            out.sourceKnown = true;
            out.liveSource = source;
            const rules::CardFacts facts = factsOf(library, source, sourceYouControl, false);
            out.keywordsKnown = facts.keywordsKnown;
            out.keywordsIncomplete = facts.keywordsIncomplete;
            out.keywords = facts.keywords;
            return out;
        }
    }
    if (ability->isOfferedTrigger()) {
        // 2. The source left, or is a different object now: its carried last-known facts (recorded when it left
        // while the ability was already on the stack, or when the ability was put there).
        if (ability->getOfferedSourceFacts()) {
            out.sourceKnown = true;
            const rules::CardFacts &facts = *ability->getOfferedSourceFacts();
            out.keywordsKnown = facts.keywordsKnown;
            out.keywordsIncomplete = facts.keywordsIncomplete;
            out.keywords = facts.keywords;
            if (out.name.isEmpty() && facts.nameKnown) {
                out.name = facts.name;
            }
            return out;
        }
        // The event's last-known facts when the source itself is the card that left (a leaver's own trigger).
        const TriggerEventRecord &event = ability->getOfferedEvent();
        if (event.cardIsSource) {
            out.sourceKnown = true;
            const rules::CardFacts *facts = nullptr;
            if (event.departedCard) {
                facts = &event.departedCard->facts;
            } else if (event.cardLki) {
                facts = &*event.cardLki;
            }
            if (facts) {
                out.keywordsKnown = facts->keywordsKnown;
                out.keywordsIncomplete = facts->keywordsIncomplete;
                out.keywords = facts->keywords;
                if (out.name.isEmpty() && facts->nameKnown) {
                    out.name = facts->name;
                }
                return out;
            }
        }
        // A source that was not a permanent when the ability was made (a delayed trigger's spell in a graveyard, an
        // emblem in the command zone, a channeled card in hand) reads its card facts, as the spell path does. A
        // permanent that left with no facts recorded is unknown, never its printed keywords.
        const bool departedPermanent = source && ability->isOfferedSourceOnBattlefield() &&
                                       ability->getOfferedSourceZoneChanges() >= 0 &&
                                       source->getZoneChanges() != ability->getOfferedSourceZoneChanges();
        if (source && !event.cardIsSource && !departedPermanent) {
            const rules::CardFacts facts = factsOf(library, source, sourceYouControl, false);
            if (facts.keywordsKnown) {
                out.sourceKnown = true;
                out.keywordsKnown = true;
                out.keywordsIncomplete = facts.keywordsIncomplete;
                out.keywords = facts.keywords;
                if (out.name.isEmpty() && facts.nameKnown) {
                    out.name = facts.name;
                }
            }
            return out;
        }
        // A card source that left with no facts recorded is unknown, never its printed keywords.
        if (source || event.cardIsSource) {
            out.sourceKnown = true;
            out.keywordsKnown = false;
            if (out.name.isEmpty()) {
                out.name = publicIdentityOf(ability).name;
            }
            return out;
        }
    } else if (source) {
        out.sourceKnown = true;
        out.keywordsKnown = false;
        if (out.name.isEmpty()) {
            out.name = publicIdentityOf(ability).name;
        }
    }
    return out;
}

void fillDamagedByFacts(rules::CardFacts &facts,
                        const rules::CardScriptLibrary &library,
                        Server_Game *game,
                        const Server_Card *card,
                        int zoneChanges,
                        const Server_Card *source,
                        int sourceZoneChanges,
                        const QList<const Server_Card *> *remembered)
{
    const auto history = game ? game->getTurnHistory() : nullptr;
    if (!card || !history || history->damageTruncated) {
        return; // damagedByKnown stays false: the question is unanswerable, never "no"
    }
    facts.damagedByKnown = true;
    const QList<QPair<quintptr, int>> sources =
        history->damagedBy.value(qMakePair(card->getSerial(), zoneChanges >= 0 ? zoneChanges : card->getZoneChanges()));
    const int youId = youPlayerIdOf(facts, facts.youControl);
    // The resolving source as the history recorded it (a leaver's zone-change count is the one its event carries).
    const QPair<quintptr, int> sourceKey =
        source ? qMakePair(source->getSerial(), sourceZoneChanges >= 0 ? sourceZoneChanges : source->getZoneChanges())
               : qMakePair(quintptr(0), -1);
    for (const QPair<quintptr, int> &entry : sources) {
        // The identity is only compared, never followed: a source that left the game is looked up by pointer
        // equality among the live zones, and one that is gone leaves the answer unknown.
        const Server_Card *damager = findCardBySerial(game, entry.first);
        if (!damager) {
            facts.mutableCold().damagedBySources.append(nullptr);
            continue;
        }
        // `Self` is the resolving source, as the history recorded it; `Equipped` / `Enchanted` name the card the
        // source is attached to.
        const bool isSource = source && entry == sourceKey;
        const bool attached = source && source->getParentCard() == damager;
        auto nested = std::make_shared<rules::CardFacts>(relatedFacts(library, damager, youId, isSource, attached));
        if (remembered) {
            nested->rememberedKnown = true;
            nested->isRemembered = std::any_of(remembered->cbegin(), remembered->cend(),
                                               [damager](const Server_Card *each) { return each == damager; });
        }
        facts.mutableCold().damagedBySources.append(std::move(nested));
    }
}

void fillSelectorRefFacts(rules::CardFacts &facts,
                          const rules::ValidSelector &selector,
                          Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int youId,
                          const Server_Card *source)
{
    const QStringList refs = selector.shareValidRefs();
    if (refs.isEmpty() || !game || youId < 0) {
        return;
    }
    BoardEvalScope scope(game, library);
    for (const QString &ref : refs) {
        if (facts.coldData().selectorRefs.contains(ref) || !ref.startsWith(QLatin1String("Valid "))) {
            continue; // `ValidExile <selector>` isn't filled here: the shares test stays unanswered
        }
        // The nested selector after the `Valid ` / `ValidExile ` word: the cards it matches are the reference set.
        const rules::ValidSelector nested = rules::ValidSelector::parse(ref.section(QLatin1Char(' '), 1));
        rules::CardFacts::CardSetRef out;
        bool namesKnown = true;
        out.types.known = true;
        out.colors.known = true;
        out.names.manaValues.known = true;
        for (const Server_Player *p : livePlayers(game)) {
            const Server_CardZone *zone = p->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *each : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (!exists(each)) {
                    continue;
                }
                const rules::CardFacts cf = buildFacts(library, each, p->getPlayerId() == youId, each == source, false,
                                                       nullptr, false, nullptr, false);
                if (nested.matches(cf) != rules::Match::Yes) {
                    continue;
                }
                if (cf.nameKnown) {
                    if (!out.names.names.contains(cf.name)) {
                        out.names.names.append(cf.name);
                    }
                } else if (!cf.nameless) {
                    namesKnown = false;
                }
                if (cf.cmcKnown) {
                    if (!out.names.manaValues.values.contains(cf.cmc)) {
                        out.names.manaValues.values.append(cf.cmc);
                    }
                } else {
                    out.names.manaValues.known = false;
                }
                out.types.known = out.types.known && cf.typesKnown;
                out.types.typesMutable = out.types.typesMutable || cf.typesMutable;
                out.types.changeling = out.types.changeling || cf.changeling;
                for (const QString &type : cf.types) {
                    if (!out.types.types.contains(type)) {
                        out.types.types.append(type);
                    }
                }
                out.colors.known = out.colors.known && cf.colorsKnown;
                for (const QString &color : cf.colors) {
                    if (!out.colors.colors.contains(color)) {
                        out.colors.colors.append(color);
                    }
                }
            }
        }
        out.names.known = namesKnown;
        facts.mutableCold().selectorRefs.insert(ref, out);
    }
}

Server_Card *graveyardHostCard(const Server_Game *game, const Server_Card *aura)
{
    if (!game || !aura || aura->getEnchantedGraveCardId() < 0) {
        return nullptr;
    }
    auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(aura->getEnchantedGraveOwnerId(), nullptr));
    Server_CardZone *grave = owner ? owner->getZones().value(ZoneNames::GRAVE) : nullptr;
    if (!grave) {
        return nullptr;
    }
    Server_Card *host = nullptr;
    if (const quintptr object = aura->getEnchantedGraveHostObject(); object != 0) {
        for (Server_Card *card : grave->getCards()) {
            if (card->getSerial() == object) {
                host = card;
                break;
            }
        }
    } else {
        host = grave->getCard(aura->getEnchantedGraveCardId());
    }
    if (!host) {
        return nullptr;
    }
    const int recorded = aura->getEnchantedGraveZoneChanges();
    return recorded < 0 || host->getZoneChanges() == recorded ? host : nullptr;
}

void lastExilingObject(const QList<EffectStatic> &entries, const Server_Card *host, int &hostId, int &hostChanges)
{
    bool found = false;
    for (const EffectStatic &entry : entries) {
        if (entry.exiledWith && isEffectSource(entry, host) && (!found || entry.sourceZoneChanges >= hostChanges)) {
            found = true;
            hostId = entry.sourceCardId;
            hostChanges = entry.sourceZoneChanges;
        }
    }
}

namespace
{

QString colorName(QChar letter)
{
    return rules::wubrgNameForLetter(letter); // C is colourless, not a colour
}

} // namespace

void addPaidXToManaValue(const rules::CardScriptLibrary &library, const Server_Card *card, rules::CardFacts &facts)
{
    if (!card || !facts.cmcKnown || card->getCopyMods().noManaCost || !card->getZone() ||
        card->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
        return;
    }
    const rules::CardFace *face = printedFaceOf(library, card);
    const rules::ManaCost printed = face ? rules::ManaCost::parse(face->manaCost) : rules::ManaCost();
    if (!printed.valid || printed.xCount() <= 0) {
        return;
    }
    if (card->getXPaid() >= 0) {
        facts.cmc += printed.xCount() * card->getXPaid();
    } else {
        facts.cmcKnown = false;
    }
}

rules::SpellFacts spellFactsOf(const rules::CardScriptLibrary &library, const Server_Card *card, bool youControl)
{
    rules::SpellFacts spell;
    spell.card = factsOf(library, card, youControl);
    // CR 903.3, 205.3m: the caster's commanders, read for `Card.IsCommander+YouOwn` (a spell is
    // on the stack, so factsOf names no owner) and `sharesCreatureTypeWith Commander` (the creature types of the
    // creature cards among them). Left unknown unless the spell's controller is known.
    if (const auto *caster = card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK)
                                 ? qobject_cast<const Server_Player *>(card->getZone()->getPlayer())
                                 : nullptr) {
        if (caster->ownsCommander(card)) {
            spell.card.ownerKnown = true;
            spell.card.youOwn = true;
        }
        rules::CardFacts::CreatureTypeRef &ref = spell.card.mutableCold().commanderTypeRef;
        ref.known = true;
        for (const Server_Card *commander : caster->getCommanders()) {
            const rules::CardFacts facts = factsOf(library, commander, false);
            if (!facts.typesKnown || facts.typesMutable) {
                ref.known = false;
                continue;
            }
            if (!facts.types.contains(QStringLiteral("Creature"))) {
                continue; // only a creature card's types can be shared (CR 205.3m)
            }
            ref.changeling = ref.changeling || facts.changeling;
            for (const QString &type : facts.types) {
                if (!ref.types.contains(type)) {
                    ref.types.append(type);
                }
            }
        }
    }
    const CardPublicIdentity identity = publicIdentityOf(card);
    if (identity.faceDown) {
        // A face-down spell has the public characteristics factsOf gives it: a nameless, colourless 2/2 creature with
        // mana value 0 and no mana cost (CR 708.2). Its hidden face is never read.
        spell.colorsKnown = spell.card.colorsKnown;
        spell.colors = spell.card.colors;
        return spell;
    }
    const rules::CardFace *face = printedFaceOf(library, card);
    if (!face) {
        return spell;
    }
    spell.singleKnown = true;
    spell.takesOneTarget = rules::spellTakesOneTarget(*face);
    const rules::ManaCost printedCost = rules::ManaCost::parse(face->manaCost);
    spell.xKnown = printedCost.valid;
    spell.hasXInCost = printedCost.valid && printedCost.xCount() > 0;
    spell.colorsKnown = true;
    const QString &order = rules::wubrgLetters();
    QSet<QString> found;
    if (!face->colors.trimmed().isEmpty()) {
        for (const QString &word : rules::splitTrimmed(face->colors, QLatin1Char(','))) {
            const auto index = rules::wubrgLowerNames().indexOf(word.toLower());
            if (index >= 0) {
                found.insert(rules::wubrgNames().at(index));
            }
        }
    } else {
        const rules::ManaCost cost = rules::ManaCost::parse(face->manaCost);
        if (!cost.valid) {
            spell.colorsKnown = false;
            return spell;
        }
        for (const rules::ManaShard &shard : cost.shards) {
            for (const QChar letter : shard.colors) {
                if (shard.kind != rules::ManaShard::Colorless && !colorName(letter).isEmpty()) {
                    found.insert(colorName(letter));
                }
            }
        }
    }
    if (rules::keywordsHaveDevoid(face->keywords)) {
        found.clear();
        spell.colorsKnown = true;
    }
    for (const QChar letter : order) {
        if (found.contains(colorName(letter))) {
            spell.colors.append(colorName(letter));
        }
    }
    applySelfColorCdas(library, card, spell.colors, spell.colorsKnown);
    return spell;
}

void applyCopyPt(const Server_Card *card, int &power, int &toughness)
{
    const auto &mods = card->getCopyMods();
    if (mods.setsPower) {
        power = mods.power;
    }
    if (mods.setsToughness) {
        toughness = mods.toughness;
    }
}

bool basePtOf(const rules::CardScriptLibrary &library, const Server_Card *card, int &power, int &toughness)
{
    if (const rules::CardFace *printed = printedFaceOf(library, card)) {
        if (!printed->basePowerToughness(power, toughness)) {
            // Copiable values that set both sides (an enters-as-chosen form of a `*/*` face) need no printed base.
            const bool copySetsBoth = card->getCopyMods().setsPower && card->getCopyMods().setsToughness;
            if (!copySetsBoth) {
                if (!hasReadableStrippedCda(*printed) || !rules::parseStrippedCdaPt(printed->pt, power, toughness)) {
                    return false;
                }
                const rules::CardFace *effective = faceOf(library, card);
                // CR 208.5: a layer 7a `*/*` CDA stripped in layer 6 falls back to 0 per `*`.
                if (effective == printed) {
                    return false;
                }
            }
        }
        applyCopyPt(card, power, toughness);
        return true;
    }
    return rules::parsePT(card->getBasePT(), power, toughness);
}

void fillPlayerNumbers(rules::BoardView &board, const QList<Server_Player *> &players, const Server_Player *controller)
{
    if (!controller) {
        return;
    }
    if (controller->getGame() && controller->getGame()->getAutomateCardEffects()) {
        board.youAreMonarch =
            controller->getGame()->getDesignationHolder(Command_SetDesignation::MONARCH) == controller->getPlayerId();
        board.youHaveInitiative = controller->getGame()->getDesignationHolder(Command_SetDesignation::INITIATIVE) ==
                                  controller->getPlayerId();
        board.youHaveCitysBlessing = controller->getGame()->hasCitysBlessing(controller->getPlayerId());
        // Storied: the latch answers once the board no longer proves the story; unset where it isn't tracked.
        board.enduringStoryLatched = controller->getGame()->hasEnduringStory(controller->getPlayerId());
        board.completedDungeons = controller->getCompletedDungeons();
        board.yourSpeed = controller->getSpeed();
    }
    const int monarch =
        controller->getGame() ? controller->getGame()->getDesignationHolder(Command_SetDesignation::MONARCH) : -1;
    const int initiative =
        controller->getGame() ? controller->getGame()->getDesignationHolder(Command_SetDesignation::INITIATIVE) : -1;
    if (controller->getGame()) {
        board.startingLife = controller->getGame()->getStartingLifeTotal();
    }
    board.yourRingLevel = ringLevelOf(controller);
    for (const Server_Player *player : players) {
        if (player->getConceded()) {
            continue; // out of the game (CR 800.4a)
        }
        rules::PlayerStats stats;
        stats.you = player == controller;
        stats.id = player->getPlayerId();
        stats.monarch = player->getPlayerId() == monarch;
        stats.initiative = player->getPlayerId() == initiative;
        const auto size = [player](const char *name) {
            const Server_CardZone *zone = player->getZones().value(name);
            return zone ? static_cast<int>(zone->getCards().size()) : 0;
        };
        stats.hand = size(ZoneNames::HAND);
        stats.graveyard = size(ZoneNames::GRAVE);
        stats.library = size(ZoneNames::DECK);
        if (const Server_Counter *life = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
            stats.life = life->getCount();
        }
        for (const Server_Counter *counter : player->getCounters()) {
            stats.counters[rules::playerCounterKey(counter->getName())] += counter->getCount();
        }
        board.playerStats.append(stats);
    }
    // The seats of the game and who already lost, for `PlayerCountHasLost$Amount` and the Registered* sets (they
    // include eliminated players, unlike playerStats).
    if (Server_Game *game = controller->getGame()) {
        QList<int> registered;
        QList<int> lost;
        for (Server_AbstractPlayer *participant : game->getPlayers()) {
            auto *player = dynamic_cast<Server_Player *>(participant);
            if (!player) {
                continue;
            }
            registered.append(player->getPlayerId());
            if (player->getConceded()) {
                lost.append(player->getPlayerId());
            }
        }
        board.registeredPlayerIds = registered;
        board.lostPlayerIds = lost;
    }
}

std::optional<int> commanderCastCount(const Server_Player *player)
{
    int casts = 0;
    for (const Server_Card *commander : player->getCommanders()) {
        const Server_Counter *tax = player->getCounters().value(player->getCommanderTaxCounterId(commander), nullptr);
        if (!tax) {
            return std::nullopt;
        }
        casts += tax->getCount() / Server_Player::COMMANDER_TAX_PER_CAST;
    }
    return casts;
}

namespace
{
bool isPureDevotionExpr(const QString &name, const QMap<QString, QString> &svars)
{
    const QString expr = svars.value(name, name).trimmed();
    if (expr.contains(QLatin1String("Chosen"), Qt::CaseInsensitive)) {
        return false;
    }
    return expr.startsWith(QLatin1String("Count$Devotion.")) || expr.startsWith(QLatin1String("Count$DevotionDual."));
}

bool selectorDependsOnSource(const QString &sourceText)
{
    if (sourceText.isEmpty()) {
        return true;
    }
    static const QStringList sourceTokens = {
        QStringLiteral("Self"),      QStringLiteral("Other"),    QStringLiteral("Enchanted"),
        QStringLiteral("Equipped"),  QStringLiteral("Attached"), QStringLiteral("Remembered"),
        QStringLiteral("Parent"),    QStringLiteral("Source"),   QStringLiteral("Same"),
        QStringLiteral("Attacking"), QStringLiteral("Blocked"),  QStringLiteral("Blocking"),
        QStringLiteral("Triggered"), QStringLiteral("Chosen"),   QStringLiteral("Targeted"),
        QStringLiteral("Paired"),    QStringLiteral("Above")};
    for (const QString &token : sourceTokens) {
        if (sourceText.contains(token, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}
} // namespace

bool conditionNeedsSource(const rules::StaticCondition &condition, const QMap<QString, QString> &svars)
{
    if (!condition.isSupported()) {
        return true;
    }
    if (condition.hasSVarCheck) {
        if (!isPureDevotionExpr(condition.svarName, svars)) {
            return true;
        }
        if (!condition.svarCompare.operandSVar.isEmpty() &&
            !isPureDevotionExpr(condition.svarCompare.operandSVar, svars)) {
            return true;
        }
    }
    if (condition.hasSecondSVarCheck) {
        if (!isPureDevotionExpr(condition.secondSvarName, svars)) {
            return true;
        }
        if (!condition.secondSvarCompare.operandSVar.isEmpty() &&
            !isPureDevotionExpr(condition.secondSvarCompare.operandSVar, svars)) {
            return true;
        }
    }
    if (condition.hasPresence) {
        if (condition.presentSelfOnly) {
            return true;
        }
        if (!condition.presentCompare.operandSVar.isEmpty() &&
            !isPureDevotionExpr(condition.presentCompare.operandSVar, svars)) {
            return true;
        }
        if (condition.presentZone != QLatin1String("Hand") &&
            selectorDependsOnSource(condition.presentSelector.source)) {
            return true;
        }
    }
    if (condition.secondPresence && conditionNeedsSource(*condition.secondPresence, svars)) {
        return true;
    }
    return false;
}

bool conditionReadsKeywords(const rules::StaticCondition &condition, const QMap<QString, QString> &svars)
{
    if (!condition.isSupported()) {
        return true;
    }
    if (condition.hasSVarCheck) {
        if (!isPureDevotionExpr(condition.svarName, svars)) {
            return true;
        }
        if (!condition.svarCompare.operandSVar.isEmpty() &&
            !isPureDevotionExpr(condition.svarCompare.operandSVar, svars)) {
            return true;
        }
    }
    if (condition.hasSecondSVarCheck) {
        if (!isPureDevotionExpr(condition.secondSvarName, svars)) {
            return true;
        }
        if (!condition.secondSvarCompare.operandSVar.isEmpty() &&
            !isPureDevotionExpr(condition.secondSvarCompare.operandSVar, svars)) {
            return true;
        }
    }
    if (condition.hasPresence) {
        if (!condition.presentSelector.keywordsRead().isEmpty()) {
            return true;
        }
        if (!condition.presentCompare.operandSVar.isEmpty() &&
            !isPureDevotionExpr(condition.presentCompare.operandSVar, svars)) {
            return true;
        }
    }
    if (condition.secondPresence && conditionReadsKeywords(*condition.secondPresence, svars)) {
        return true;
    }
    return false;
}

QList<rules::CardFacts>
imprintedFacts(const rules::CardScriptLibrary &library, const Server_Card *source, const Server_Player *viewer)
{
    QList<rules::CardFacts> imprinted;
    if (!source) {
        return imprinted;
    }
    for (const Server_Card *card : source->getImprintedCards()) {
        // Read against the source: `IsImprinted` and the source's chosen type/colour are then right, and a
        // face-down card keeps its hidden values unknown, like the remembered list.
        rules::CardFacts facts = factsOf(library, card, false, false, false, source);
        facts.ownerKnown = true;
        facts.youOwn = viewer && card->getZone() && card->getZone()->getPlayer() == viewer;
        imprinted.append(facts);
    }
    return imprinted;
}

/// greatestPower / leastPower / MostProminentColor: the board's creature powers and most common colours, from the
/// facts already built for its battlefield. A card whose types or power can't be read might be a greater (or lesser)
/// creature, so its controller's set (and every set) becomes unknown; an unreadable colour could change the most
/// prominent one the same way.
void fillBoardPowerExtremes(rules::BoardView &board)
{
    rules::PowerExtremes extremes;
    extremes.allKnown = true;
    extremes.cmcAllKnown = true;
    std::optional<int> allMax;
    std::optional<int> allMin;
    std::optional<int> allMaxToughness;
    std::optional<int> allMinToughness;
    std::optional<int> allMinCMC;
    std::optional<int> greatestCreatureCMC;
    const QStringList &colorOrder = rules::wubrgNames();
    QHash<QString, int> colorCounts;
    bool colorsKnown = true;
    QHash<QString, int> creatureTypeCounts;
    QStringList creatureTypeOrder;
    bool creatureTypesKnown = true;
    for (qsizetype i = 0; i < board.battlefield.size(); ++i) {
        const rules::CardFacts &card = board.battlefield.at(i);
        const int controller = board.battlefieldControllers.value(i, -1);
        if (!card.colorsKnown) {
            colorsKnown = false;
        } else {
            for (const QString &color : card.colors) {
                ++colorCounts[color];
            }
        }
        // MostProminentCreatureType: creature subtypes of the battlefield's creatures (CR 205.3m).
        if (!card.typesKnown) {
            creatureTypesKnown = false;
        } else if (card.types.contains(QStringLiteral("Creature"))) {
            for (const QString &word : card.types) {
                if (!rules::isCreatureTypeWord(word)) {
                    continue;
                }
                if (!creatureTypeCounts.contains(word)) {
                    creatureTypeOrder.append(word);
                }
                ++creatureTypeCounts[word];
            }
        }
        // lowestCMC / greatestCMC_Creature: mana values of every permanent, and of the creatures.
        if (card.cmcKnown) {
            allMinCMC = allMinCMC ? qMin(*allMinCMC, card.cmc) : card.cmc;
            if (card.typesKnown && card.types.contains(QStringLiteral("Creature"))) {
                greatestCreatureCMC = greatestCreatureCMC ? qMax(*greatestCreatureCMC, card.cmc) : card.cmc;
            }
        } else {
            extremes.cmcAllKnown = false;
        }
        if (card.typesKnown && !card.types.contains(QStringLiteral("Creature"))) {
            continue; // Forge compares creatures only
        }
        if (!card.typesKnown || !card.powerKnown) {
            extremes.allKnown = false;
            if (controller >= 0) {
                extremes.unknownControllers.insert(controller);
            }
            continue;
        }
        allMax = allMax ? qMax(*allMax, card.power) : card.power;
        allMin = allMin ? qMin(*allMin, card.power) : card.power;
        allMaxToughness = allMaxToughness ? qMax(*allMaxToughness, card.toughness) : card.toughness;
        allMinToughness = allMinToughness ? qMin(*allMinToughness, card.toughness) : card.toughness;
        if (controller < 0) {
            continue;
        }
        const auto it = extremes.maxByController.find(controller);
        if (it == extremes.maxByController.end()) {
            extremes.maxByController.insert(controller, card.power);
        } else {
            it.value() = qMax(it.value(), card.power);
        }
        const auto least = extremes.minByController.find(controller);
        if (least == extremes.minByController.end()) {
            extremes.minByController.insert(controller, card.power);
        } else {
            least.value() = qMin(least.value(), card.power);
        }
        const auto mostTough = extremes.maxToughnessByController.find(controller);
        if (mostTough == extremes.maxToughnessByController.end()) {
            extremes.maxToughnessByController.insert(controller, card.toughness);
        } else {
            mostTough.value() = qMax(mostTough.value(), card.toughness);
        }
        const auto leastTough = extremes.minToughnessByController.find(controller);
        if (leastTough == extremes.minToughnessByController.end()) {
            extremes.minToughnessByController.insert(controller, card.toughness);
        } else {
            leastTough.value() = qMin(leastTough.value(), card.toughness);
        }
    }
    extremes.allMax = allMax.value_or(0);
    extremes.allMin = allMin.value_or(std::numeric_limits<int>::max());
    extremes.allMaxToughness = allMaxToughness.value_or(0);
    extremes.allMinToughness = allMinToughness.value_or(std::numeric_limits<int>::max());
    extremes.allMinCMC = allMinCMC.value_or(std::numeric_limits<int>::max());
    extremes.greatestCreatureCMC = greatestCreatureCMC.value_or(0);
    // yardGreatestPower: each graveyard group's greatest creature power.
    const auto fillYardMax = [](const QList<rules::CardFacts> &cards, bool &known, int &max) {
        known = true;
        std::optional<int> greatest;
        for (const rules::CardFacts &card : cards) {
            if (card.typesKnown && !card.types.contains(QStringLiteral("Creature"))) {
                continue;
            }
            if (!card.powerKnown) {
                known = false;
                continue;
            }
            greatest = greatest ? qMax(*greatest, card.power) : card.power;
        }
        max = greatest.value_or(0);
    };
    fillYardMax(board.yourGraveyard, extremes.yourYardKnown, extremes.yourYardMaxPower);
    fillYardMax(board.oppGraveyards, extremes.oppYardKnown, extremes.oppYardMaxPower);
    board.powerExtremes = extremes;
    rules::BoardSummary summary;
    summary.known = colorsKnown;
    int mostCommon = 0;
    for (const QString &color : colorOrder) {
        mostCommon = qMax(mostCommon, colorCounts.value(color));
    }
    if (summary.known) {
        for (const QString &color : colorOrder) {
            if (mostCommon > 0 && colorCounts.value(color) == mostCommon) {
                summary.mostProminentColors.append(color); // ties are all prominent
            }
        }
    }
    summary.creatureTypesKnown = creatureTypesKnown;
    int mostCommonCreatureType = 0;
    for (const QString &type : std::as_const(creatureTypeOrder)) {
        mostCommonCreatureType = qMax(mostCommonCreatureType, creatureTypeCounts.value(type));
    }
    if (creatureTypesKnown) {
        for (const QString &type : std::as_const(creatureTypeOrder)) {
            if (mostCommonCreatureType > 0 && creatureTypeCounts.value(type) == mostCommonCreatureType) {
                summary.mostProminentCreatureTypes.append(type); // ties are all prominent
            }
        }
    }
    board.boardSummary = summary;
    board.boardRead = std::make_shared<rules::BoardReadFacts>(rules::BoardReadFacts{extremes, summary});
    const auto apply = [&board](QList<rules::CardFacts> &cards) {
        for (rules::CardFacts &card : cards) {
            card.boardRead = board.boardRead;
        }
    };
    apply(board.battlefield);
    apply(board.yourGraveyard);
    apply(board.oppGraveyards);
    apply(board.yourExile);
    apply(board.oppExiles);
}

/// buildBoardShared for a board read on behalf of @p game: `yourTurn` follows @p game's active player.
std::shared_ptr<const rules::BoardView> buildBoardSharedForGame(Server_Game *game,
                                                                const QList<Server_Player *> &players,
                                                                const rules::CardScriptLibrary &library,
                                                                Server_Player *controller,
                                                                const Server_Card *source,
                                                                bool typesMutable)
{
    std::shared_ptr<const rules::BoardView> shared =
        buildBoardShared(players, library, controller, source, typesMutable);
    if (!game || !controller || controller->getGame() == game) {
        return shared;
    }
    auto copy = std::make_shared<rules::BoardView>(*shared);
    copy->yourTurn = game->turn().getActivePlayer() == controller->getPlayerId();
    return copy;
}

/// What counts can see from @p source's side of the table. Face-down permanents carry no types.
std::shared_ptr<const rules::BoardView> buildBoardShared(const QList<Server_Player *> &players,
                                                         const rules::CardScriptLibrary &library,
                                                         const Server_Player *controller,
                                                         const Server_Card *source,
                                                         bool typesMutable,
                                                         bool includeKeywords)
{
    Server_Game *game =
        controller ? controller->getGame() : (!players.isEmpty() ? players.first()->getGame() : nullptr);
    BoardEvalCache *cache = game ? activeEvalCache(game, library) : nullptr;
    BoardEvalCache::BoardViewKey cacheKey;
    // The board's facts are read under the same walk state as any facts, so the key is factsWalkFlags (a board
    // built while greatestPower or a name static is being read sees less, and must not be served to a plain read).
    // A resolving trigger or ability lends the facts its objects (-1), so that board is never shared.
    const int factsFlags = cache ? factsWalkFlags() : -1;
    const bool wholeBoard = cache && players.size() == livePlayers(game).size();
    const bool canCache = factsFlags >= 0 && wholeBoard && !CastPreviewOverlay::isOverlaid(source) &&
                          !CastPreviewOverlay::anyTableCardOverlaid();
    // Under a RefCardsScope (not a trigger's objects) the board is kept for that RefCardsScope only, as
    // greatestPower's reads are, so a gate judged for every card of a resolve reads the board once.
    const RefCardsScope *refs = wholeBoard && factsFlags < 0 && !TriggeredObjectsScope::current() &&
                                        !CastPreviewOverlay::isOverlaid(source) &&
                                        !CastPreviewOverlay::anyTableCardOverlaid()
                                    ? RefCardsScope::current()
                                    : nullptr;
    RefScopeKey refKey{};
    if (canCache || refs) {
        const int walkFlags =
            (canCache ? factsFlags : factsWalkFlagsBesideResolveObjects()) | (includeKeywords ? 0 : 1024);
        cacheKey = {controller, source, typesMutable, walkFlags};
    }
    if (canCache) {
        if (const auto it = cache->boardViews.constFind(cacheKey); it != cache->boardViews.cend()) {
            noteWalkRead(it->walkRead);
            return it->board;
        }
    } else if (refs) {
        refKey = refScopeKey(*refs);
        if (const auto it = cache->refBoards.constFind(cacheKey);
            it != cache->refBoards.cend() && it->refKey == refKey) {
            noteWalkRead(it->walkRead);
            return it->board;
        }
    }
    ++boardsBuilt;
    const WalkReads reads;
    auto boardPtr = std::make_shared<rules::BoardView>();
    rules::BoardView &board = *boardPtr;
    if (source) {
        // The cards imprinted on the source (`Count$ImprintedSize`, `Imprinted$CardManaCost`), read as facts.
        board.imprinted = imprintedFacts(library, source, controller);
        // The players it remembered, for `PlayerCountRemembered$<prop>`.
        if (source->isRememberedKnown()) {
            board.rememberedPlayerIds = source->getRememberedPlayers();
        }
    }
    if (controller && controller->getGame()) {
        board.yourTurn = controller->getGame()->turn().getActivePlayer() == controller->getPlayerId();
        // The phase a `Phases$` static applies in. The board cache lives for one command and the
        // phase only changes between commands, so it need not be part of the cache key.
        if (controller->getGame()->turn().getActivePhase() >= 0) {
            board.currentPhase = controller->getGame()->turn().getActivePhase();
        }
        board.isExtraTurn = controller->getGame()->turn().isExtraTurn();
        board.commanderCasts = commanderCastCount(controller);
        board.spellsCastThisGame = controller->getGame()->spellsCastThisGame(controller->getPlayerId());
        // Only an automated game keeps this-turn history; otherwise those counts stay unknown (manual).
        if (controller->getGame()->getAutomateCardEffects()) {
            board.turnHistory = turnHistoryFor(controller->getGame());
            board.viewerId = controller->getPlayerId();
            for (const Server_Player *player : players) {
                if (player != controller) {
                    board.opponentIds.append(player->getPlayerId());
                }
            }
        }
    }
    for (const Server_Player *player : players) {
        const bool mine = player == controller;
        if (controller && !mine) {
            board.allOpponentIds.append(player->getPlayerId());
        }
        if (const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE)) {
            for (const Server_Card *card : table->getCards()) {
                if (!serverrules::exists(card)) {
                    continue; // PHASING: a phased-out permanent is not counted or matched
                }
                rules::CardFacts facts =
                    buildFacts(library, card, mine, card == source, source && source->getParentCard() == card, source,
                               true, &typesMutable, includeKeywords);
                // The board knows every permanent's controller, so an opponent's permanent (where
                // buildFacts has no `you`) still answers whether it is owned by the resolving player.
                if (controller && card->getOwnerPlayerId() >= 0) {
                    facts.ownerId = card->getOwnerPlayerId();
                    facts.ownerKnown = true;
                    facts.youOwn = facts.ownerId == controller->getPlayerId();
                }
                facts.attachedToSource = source && card->getParentCard() == source;
                facts.typesMutable = typesMutable;
                if (typesMutable) {
                    facts.mutableBoardContext().sourceTypeRef.typesMutable = true;
                    facts.mutableCold().attachedHostTypeRef.typesMutable = true;
                }
                // Also without a source (a ValidTgts check, Response_ValidTargets): the `you`-relative history facts
                // (`dealtDamageToYouThisTurn`, `attackingYou`) need only the controller.
                if (Server_Game *combatGame = source && source->getZone() && source->getZone()->getPlayer()
                                                  ? source->getZone()->getPlayer()->getGame()
                                                  : (controller ? controller->getGame() : nullptr)) {
                    fillCombatRelations(facts, card, source, nullptr, combatGame->getCombat(), controller);
                }
                board.battlefield.append(facts);
                board.battlefieldControllers.append(player->getPlayerId());
            }
        }
        if (const Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE)) {
            for (const Server_Card *card : grave->getCards()) {
                rules::CardFacts facts =
                    buildFacts(library, card, mine, card == source, false, source, true, &typesMutable);
                facts.ownerKnown = true; // a graveyard belongs to its owner
                facts.youOwn = mine;
                (mine ? board.yourGraveyard : board.oppGraveyards).append(facts);
            }
        }
        if (const Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE)) {
            for (const Server_Card *card : exile->getCards()) {
                rules::CardFacts facts =
                    buildFacts(library, card, mine, card == source, false, source, true, &typesMutable);
                facts.ownerKnown = true; // an exiled card is listed under its owner
                facts.youOwn = mine;
                (mine ? board.yourExile : board.oppExiles).append(facts);
            }
            board.exileKnown = true;
        }
        if (const Server_CardZone *command = player->getZones().value(ZoneNames::COMMAND)) {
            for (const Server_Card *card : command->getCards()) {
                rules::CardFacts facts =
                    buildFacts(library, card, mine, card == source, false, source, true, &typesMutable);
                facts.ownerKnown = true; // the command zone lists each card under its owner
                facts.youOwn = mine;
                board.commandZone.append(facts);
            }
            board.commandKnown = true;
        }
        // A count limited to commanders you own (`Card.IsCommander+YouOwn`) reads your commanders
        // from any zone. This board lists no hand or library card by card, so a commander there is carried in
        // ownedCommanders (its owner knows where its commanders are); a board that lists those zones leaves it
        // empty, so nothing is counted twice.
        if (mine) {
            for (const char *zoneName : {ZoneNames::HAND, ZoneNames::DECK}) {
                const Server_CardZone *cards = player->getZones().value(zoneName);
                if (!cards) {
                    continue;
                }
                for (const Server_Card *card : cards->getCards()) {
                    if (!card->isCommander()) {
                        continue;
                    }
                    rules::CardFacts facts =
                        buildFacts(library, card, true, card == source, false, source, true, &typesMutable);
                    facts.ownerKnown = true;
                    facts.youOwn = true;
                    board.ownedCommanders.append(facts);
                }
            }
            board.ownedCommandersKnown = true;
        }
        // `Count$ValidSideboard`: the controller's own cards outside the game. Only the count leaves the server.
        if (mine) {
            if (const Server_CardZone *sideboard = player->getZones().value(ZoneNames::SIDEBOARD)) {
                QList<rules::CardFacts> sideboardFacts;
                for (const Server_Card *card : sideboard->getCards()) {
                    rules::CardFacts facts = factsOf(library, card, true);
                    facts.ownerKnown = true;
                    facts.youOwn = true;
                    sideboardFacts.append(facts);
                }
                board.yourSideboard = sideboardFacts;
            }
        }
        const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        const int handSize = hand ? hand->getCards().size() : 0;
        if (mine) {
            board.yourHandSize = handSize;
        } else {
            board.oppHandSizes.append(handSize);
        }
    }
    fillPlayerNumbers(board, players, controller);
    fillBoardPowerExtremes(board);
    if (canCache) {
        cache->boardViews.insert(cacheKey, {boardPtr, reads.bits()});
    } else if (refs) {
        cache->refBoards.insert(cacheKey, {refKey, boardPtr, reads.bits()});
    }
    return boardPtr;
}

rules::BoardView buildBoard(const QList<Server_Player *> &players,
                            const rules::CardScriptLibrary &library,
                            const Server_Player *controller,
                            const Server_Card *source,
                            bool typesMutable)
{
    return *buildBoardShared(players, library, controller, source, typesMutable);
}

namespace
{
/// The permanents @p who controls of @p type, counted with the types they have now (defined below).
std::optional<int>
countPermanentsOfType(const rules::CardScriptLibrary &library, const Server_Player *who, const QString &type);
} // namespace

rules::CardFacts sacrificedFactsOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    // CR 708.2a: factsOf already gives a face-down permanent its public body (a nameless 2/2 Creature with no
    // subtypes, colours or mana cost, mana value 0), and never reads its hidden face; that is its last-known info.
    return factsOf(library, card, true, false);
}

void noteSacrificeHistory(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          Server_Player *controller,
                          Server_Player *owner,
                          const Server_Card *card,
                          const rules::CardFacts *captured)
{
    game->noteSacrificed(controller->getPlayerId(), owner->getPlayerId(),
                         captured ? *captured : sacrificedFactsOf(library, card), card);
}

void noteSacrificeHistory(Server_Game *game, Server_Player *controller, const Server_Card *card)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_Player *owner = nullptr;
    if (!library || !effectsupport::findOwner(game, card, controller, owner).isEmpty()) {
        return;
    }
    noteSacrificeHistory(game, *library, controller, owner, card);
}

void noteSacrificeEvent(Server_Game *game, Server_Player *controller, Server_Card *card)
{
    game->noteSacrificed(card, controller->getPlayerId());
}

void noteSacrifice(Server_Game *game, Server_Player *controller, Server_Card *card)
{
    noteSacrificeEvent(game, controller, card);
    noteSacrificeHistory(game, controller, card);
}

rules::Match phaseGateHolds(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const rules::TriggerSpec &spec,
                            const rules::CardFace &face,
                            const Server_Player *controller,
                            const Server_Card *source,
                            const Server_Card *triggeredCard,
                            const rules::TriggerContext *context,
                            const DepartedEventCard *departed,
                            const QList<int> *rememberedPlayers)
{
    if (!spec.gate.conditional) {
        return rules::Match::Yes;
    }
    if (!controller) {
        return rules::Match::Unknown;
    }
    if (!spec.selfZone.isEmpty() && source && source->getZone() && source->getZone()->getName() != spec.selfZone) {
        return rules::Match::No;
    }
    if (spec.designation == rules::TriggerSpec::DesignationCondition::RememberedPlayerCounters) {
        // Without the Effect's players the state can't be told.
        if (!rememberedPlayers) {
            return rules::Match::Unknown;
        }
        const QString kind = rules::playerCounterKey(spec.designationType);
        bool found = false;
        for (const Server_Player *player : livePlayers(game)) {
            if (!rememberedPlayers->contains(player->getPlayerId())) {
                continue;
            }
            int count = 0;
            for (const Server_Counter *counter : player->getCounters()) {
                if (rules::playerCounterKey(counter->getName()) == kind) {
                    count += counter->getCount();
                }
            }
            found = found || spec.designationCompare.test(count, spec.designationCompare.value);
        }
        if (!found) {
            return rules::Match::No;
        }
    } else if (spec.designation == rules::TriggerSpec::DesignationCondition::YouHaveMostLife) {
        // "the player with the most life or tied for most": no other player has more than you.
        const auto lifeOf = [](const Server_Player *player) {
            const Server_Counter *life = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
            return life ? life->getCount() : 0;
        };
        const int mine = lifeOf(controller);
        for (const Server_Player *other : livePlayers(game)) {
            if (other != controller && lifeOf(other) > mine) {
                return rules::Match::No;
            }
        }
    } else if (spec.designation == rules::TriggerSpec::DesignationCondition::YouCommittedCrimeThisTurn) {
        // CR 700.13: the turn history counts each player's crimes this turn (the CommitCrime trigger reads it too).
        const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
        if (!history || history->crimes.value(controller->getPlayerId()) <= 0) {
            return rules::Match::No;
        }
    } else if (spec.designation == rules::TriggerSpec::DesignationCondition::PlayerWithMostType) {
        // "if a player controls more Wizards than each other player": a unique maximum of the type count.
        int best = -1;
        int holders = 0;
        for (const Server_Player *player : livePlayers(game)) {
            const std::optional<int> count = countPermanentsOfType(library, player, spec.designationType);
            if (!count) {
                return rules::Match::Unknown; // a hidden or mutable permanent: never guess
            }
            if (*count > best) {
                best = *count;
                holders = 1;
            } else if (*count == best) {
                ++holders;
            }
        }
        if (holders != 1 || best <= 0) {
            return rules::Match::No; // a tie (or nobody) means "the player with the most" names no one
        }
    } else if (spec.designation == rules::TriggerSpec::DesignationCondition::DefenderHasMostLife) {
        // `TriggeredDefender.withMostLife`: the attacked player, which only the attack event describes. A
        // planeswalker or battle is not its controller being attacked (CR 508.5).
        if (!context) {
            return rules::Match::Unknown;
        }
        if (context->attackedIsPlaneswalker || context->attackedIsBattle) {
            return rules::Match::No;
        }
        if (!context->attackedKnown) {
            return rules::Match::Unknown;
        }
        if (!context->attackedHasMostLife) {
            return rules::Match::No;
        }
    } else if (spec.designation == rules::TriggerSpec::DesignationCondition::AttackerHasUnattackedOpponent) {
        // `Player.OpponentOf TriggeredAttackingPlayer+!Defending`: some other player in the game is not among the
        // players this declaration attacks. Only the attack event names the attacker and the attacked players.
        if (!context || !context->attackedPlayersKnown || context->attackerPlayerId < 0) {
            return rules::Match::Unknown;
        }
        bool found = false;
        for (const Server_Player *other : livePlayers(game)) {
            if (other->getPlayerId() != context->attackerPlayerId &&
                !context->attackedPlayerIds.contains(other->getPlayerId())) {
                found = true;
                break;
            }
        }
        if (!found) {
            return rules::Match::No;
        }
    } else if (spec.designation != rules::TriggerSpec::DesignationCondition::None) {
        const bool initiative = spec.designation == rules::TriggerSpec::DesignationCondition::YouHaveInitiative;
        const int holder = game->getDesignationHolder(initiative ? Command_SetDesignation::INITIATIVE
                                                                 : Command_SetDesignation::MONARCH);
        const bool opponents = spec.designation == rules::TriggerSpec::DesignationCondition::OpponentIsMonarch;
        if (holder < 0 || (holder == controller->getPlayerId()) == opponents) {
            return rules::Match::No;
        }
    }
    return gateConditionHolds(game, library, spec.gate, face, controller, source, triggeredCard, context, departed);
}

rules::Match gateConditionHolds(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const rules::StaticCondition &condition,
                                const rules::CardFace &face,
                                const Server_Player *controller,
                                const Server_Card *source,
                                const Server_Card *triggeredCard,
                                const rules::TriggerContext *context,
                                const DepartedEventCard *departed)
{
    if (!condition.conditional) {
        return rules::Match::Yes;
    }
    if (!controller) {
        return rules::Match::Unknown;
    }
    // `CheckOnTriggeredCard$`: the count is for the card the event is about (the land that entered), so that card is
    // the source of this gate and its controller is "you". If the card can no longer be read, the gate is Unknown (the
    // server then runs on), never No.
    // A card that left the battlefield is no longer there to be the source: it is judged from what was kept of it.
    const DepartedEventCard *left = condition.eventCardSource ? departed : nullptr;
    if (left) {
        controller = nullptr;
        for (const Server_Player *player : livePlayers(game)) {
            if (player->getPlayerId() == left->controllerId) {
                controller = player;
            }
        }
        if (!controller) {
            return rules::Match::Unknown;
        }
        source = nullptr;
    } else if (condition.eventCardSource) {
        if (!triggeredCard || !triggeredCard->getZone()) {
            return rules::Match::Unknown;
        }
        auto *eventPlayer = qobject_cast<Server_Player *>(triggeredCard->getZone()->getPlayer());
        if (!eventPlayer) {
            return rules::Match::Unknown;
        }
        source = triggeredCard;
        controller = eventPlayer;
    }
    const QList<Server_Player *> players = livePlayers(game);
    rules::BoardView board = buildBoard(players, library, controller, source, anyTypeChangingStatic(players, library));
    if (left) {
        rules::CardFacts facts = left->facts;
        facts.isSource = true;
        facts.youControl = true;
        facts.controllerId = left->controllerId;
        facts.sourceControllerId = left->controllerId; // `ControlledByCardController`: the card is the source
        board.sourceKey = left->key;
        board.sourceCard = facts;
    }
    // `TriggeredCard$CastTotalManaSpent` in a gate: the triggering spell records what was paid for it, the same live
    // read the effects do (effect_support). Without it the gate is Unknown and the trigger runs on.
    if (triggeredCard && triggeredCard->getZone() && triggeredCard->getZone()->getName() == ZoneNames::STACK &&
        !triggeredCard->getManaSpent().isEmpty()) {
        int total = 0;
        for (const int spent : triggeredCard->getManaSpent()) {
            total += spent;
        }
        board.triggeredSpellManaSpent = total;
    }
    // The attacked players of the declaration, for `PlayerCountDefinedTriggeredAttackedTargetAndYou$`. Only an
    // attack declaration context knows them; elsewhere the set stays unknown (the condition runs on as Unknown).
    if (context && context->attackedPlayersKnown) {
        board.attackedPlayerIds = context->attackedPlayerIds;
    }
    if (context && context->attackerControllerId >= 0) {
        board.triggeredAttackerControllerId = context->attackerControllerId;
        // An `IsPresent$` gate matches the board facts themselves (a `Count$Valid` gate stamps its own copies).
        // "Attacks you" at a declaration is the player, not their planeswalkers or battles (CR 508.5).
        for (qsizetype i = 0; i < board.battlefield.size() && i < board.battlefieldControllers.size(); ++i) {
            rules::CardFacts &facts = board.battlefield[i];
            facts.attackingYouIsDirect = true;
            facts.triggeredAttackerKnown = true;
            facts.controlledByTriggeredAttacker = board.battlefieldControllers[i] == context->attackerControllerId;
        }
    }
    // A gate count that looks inside the controller's own library (`Count$ValidLibrary ...`) gets the same listing the
    // effect amounts get: only the count leaves this function, and the library is the controller's own.
    const auto looksInLibrary = [&face](const QString &name) {
        return !name.isEmpty() && rules::CountExpr::parseAmount(name, face.svars).usesLibraryCards();
    };
    if (looksInLibrary(condition.svarName) || looksInLibrary(condition.secondSvarName) ||
        looksInLibrary(condition.thirdSvarName) || looksInLibrary(condition.svarCompare.operandSVar) ||
        looksInLibrary(condition.secondSvarCompare.operandSVar) ||
        looksInLibrary(condition.thirdSvarCompare.operandSVar)) {
        QList<rules::CardFacts> libraryFacts;
        if (const Server_CardZone *deck = controller->getZones().value(ZoneNames::DECK)) {
            for (const Server_Card *card : deck->getCards()) {
                rules::CardFacts facts = factsOf(library, card, true);
                facts.ownerKnown = true;
                facts.youOwn = true;
                libraryFacts.append(facts);
            }
        }
        board.yourLibrary = libraryFacts;
    }
    if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
        board.yourLife = life->getCount();
    }
    // PresentDefined$ Remembered: the cards the source remembers, as the board's facts. A card's ThisTurnCast
    // property is answered from the turn history when the game keeps it.
    const std::optional<QList<Server_Card *>> storedCards =
        source ? storedMemoryCards(library, source, controller->getGame()) : std::nullopt;
    if (storedCards) {
        QList<rules::CardFacts> remembered;
        for (const Server_Card *card : *storedCards) {
            if (!card) {
                continue;
            }
            const Server_AbstractPlayer *cardController = card->getZone() ? card->getZone()->getPlayer() : nullptr;
            rules::CardFacts facts =
                factsOf(library, card, cardController && cardController->getPlayerId() == controller->getPlayerId(),
                        card == source);
            if (board.turnHistory && !board.turnHistory->castsTruncated) {
                facts.castThisTurnKnown = true;
                for (const rules::TurnCast &cast : board.turnHistory->casts) {
                    if (cast.card == card->getSerial()) {
                        facts.castThisTurn = true;
                        break;
                    }
                }
            }
            remembered.append(facts);
        }
        board.remembered = remembered;
        // The stored memory keeps its players with its cards; `Count$RememberedSize` counts the whole set.
        board.rememberedPlayerCount = static_cast<int>(source->getRememberedPlayers().size());
    }
    if (source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        board.sourceKey = qMakePair(source->getSerial(), source->getZoneChanges());
    }
    // The X the server charged when the source was cast (`Count$xPaid`, Ravenous): kept while it is on the battlefield,
    // and read from a spell on the stack by its own `if you do` cast trigger.
    if (source && source->getZone() &&
        (source->getZone()->getName() == QLatin1String(ZoneNames::TABLE) ||
         source->getZone()->getName() == QLatin1String(ZoneNames::STACK)) &&
        source->getXPaid() >= 0) {
        board.xPaid = source->getXPaid();
    }
    if (source) {
        board.sourceIdentity = source->getSerial(); // `CastSaSource` in cast-history counts
    }
    if (source) {
        const rules::CardFacts own = factsOf(library, source, true, true);
        if (own.powerKnown) {
            board.sourcePower = own.power;
            board.sourceToughness = own.toughness;
        }
        if (own.countersKnown) {
            board.sourceCounters = own.counters;
        }
        board.sourceStoredRolls = source->getStoredDice();
    }
    // The card the event was about (the creature that entered), for `Condition$ Evolve`: it compares this card with
    // the source. A caller that doesn't have it leaves the condition Unknown, never false.
    if (triggeredCard) {
        const Server_AbstractPlayer *cardController =
            triggeredCard->getZone() ? triggeredCard->getZone()->getPlayer() : nullptr;
        board.triggeredCard = factsOf(library, triggeredCard,
                                      cardController && cardController->getPlayerId() == controller->getPlayerId(),
                                      triggeredCard == source);
        if (board.triggeredCard) {
            addPaidXToManaValue(library, triggeredCard, *board.triggeredCard);
        } // a spell cast with X (CR 202.3e)
    }
    // The mana spent to cast the source (`CastSA>Count$Adamant_N`): known only when CostPayer recorded it. A card
    // moved onto the battlefield with nothing recorded may be an uncast put-in or a cast made by hand, and the server
    // cannot tell the two apart, so the mana stays unknown (and the trigger is still offered).
    if (source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
        !source->getManaSpent().isEmpty()) {
        board.manaSpent = source->getManaSpent();
    }
    // TriggeredPlayer$ in a Phase gate is the player whose phase began: the turn player.
    for (const Server_Player *turnPlayer : players) {
        if (turnPlayer->getPlayerId() != game->turn().getActivePlayer()) {
            continue;
        }
        board.triggeredPlayerId = turnPlayer->getPlayerId();
        if (const Server_CardZone *hand = turnPlayer->getZones().value(ZoneNames::HAND)) {
            board.triggeredPlayerHand = static_cast<int>(hand->getCards().size());
        }
        if (const Server_Counter *life = turnPlayer->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
            board.triggeredPlayerLife = life->getCount();
        }
    }
    board.playerCount = static_cast<int>(players.size());
    board.opponentCount =
        static_cast<int>(players.size()) - (players.contains(const_cast<Server_Player *>(controller)) ? 1 : 0);
    return condition.evaluate(condition.measure(board, face.svars));
}

/// True when any face-up permanent has a that adds, removes or sets types. Then no type test
/// on a battlefield card can be trusted, and what relies on one is left manual.
bool isGrantingTypes()
{
    return grantingTypes;
}

bool readingHalfway()
{
    return keywordRemovalWalkActive() || checkingPair || matchingNameStatic;
}

KeepableRead::KeepableRead() : missesBefore(rules::boardReadMissCount())
{
}

bool KeepableRead::keep() const
{
    return !readingHalfway() && !(fillingPowerExtremes && rules::boardReadMissCount() != missesBefore);
}

int factsWalkFlags()
{
    if (RefCardsScope::current() || TriggeredObjectsScope::current()) {
        return -1;
    }
    return factsWalkFlagsBesideResolveObjects();
}

int factsCacheWalk()
{
    constexpr int fillingPowerExtremesBit = 256; // as factsWalkFlagsBesideResolveObjects() sets it
    return factsWalkFlagsBesideResolveObjects() & ~fillingPowerExtremesBit;
}

FactsKey factsKey(const Server_Card *card)
{
    return FactsKey{card, factsCacheWalk()};
}

int factsWalkFlagsBesideResolveObjects()
{
    return (abilityLossWalkActive() ? 1 : 0) | (keywordWalkActive() ? 2 : 0) | (grantingTypes ? 4 : 0) |
           (judgingAbilityChanges ? 8 : 0) | (keywordRemovalWalkActive() ? 16 : 0) | (checkingPair ? 32 : 0) |
           (goadFillActive ? 64 : 0) | (matchingNameStatic ? 128 : 0) | (fillingPowerExtremes ? 256 : 0) |
           (unscopedAbilityRead ? 512 : 0);
}

quint64 factsBuiltCount()
{
    return factsBuilt;
}

quint64 boardsBuiltCount()
{
    return boardsBuilt;
}

bool boardStaticMayCarry(Server_Game *game, const rules::CardScriptLibrary &library, const QString &key)
{
    const auto faceMay = [&key](const rules::CardFace *face) {
        return face && std::any_of(face->statics.cbegin(), face->statics.cend(), [&](const rules::ScriptAbility &line) {
                   return rules::staticMayCarry(*face, line, key);
               });
    };
    if (BoardEvalCache *cache = activeEvalCache(game, library)) {
        ensureStaticIndex(*cache);
        for (const BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
            if (faceMay(ref.printedFace)) {
                return true;
            }
        }
        for (const BoardEvalCache::OffBoardStaticRef &ref : cache->offBoardStaticCards) {
            if (faceMay(ref.printedFace)) {
                return true;
            }
        }
    } else {
        for (const Server_Player *player : livePlayers(game)) {
            for (const char *name :
                 {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::COMMAND, ZoneNames::STACK}) {
                const Server_CardZone *zone = player->getZones().value(name, nullptr);
                for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                    if (!card->getFaceDown() && exists(card) && faceMay(textBoxFaceOf(library, card))) {
                        return true;
                    }
                }
            }
        }
    }
    const QList<EffectStaticSource> effects =
        effectStaticSources(game, library) + scopedEffectStaticSources(game, library);
    return std::any_of(effects.cbegin(), effects.cend(), [&key](const EffectStaticSource &effect) {
        return effect.face && rules::staticMayCarry(*effect.face, effect.ability, key);
    });
}

namespace
{
/// Whether the devotion of @p player can be counted: the mana cost of each of their permanents is known, and none that
/// raises devotion may have lost its abilities. Reads the same sources as buildFacts, without its types, so
/// anyTypeChangingStatic can ask it.
bool devotionCostsKnown(const Server_Player *player, const rules::CardScriptLibrary &library)
{
    for (const Server_Card *card : permanentsOf(player)) {
        const bool scriptToken = !card->getTokenScript().isEmpty();
        if (card->getFaceDown()) {
            continue; // no mana cost (CR 708.2a)
        }
        if (!card->getManualTypes().isEmpty() && !scriptToken && card->getCopyOf().isEmpty()) {
            if (!card->getDestroyOnZoneChange()) {
                return false;
            }
            continue; // a manual token has no mana cost
        }
        const rules::CardFace *face = printedFaceOf(library, card);
        if (!face) {
            if (!scriptToken) {
                return false;
            }
            continue;
        }
        const QString cost = card->getCopyMods().noManaCost ? QString() : face->manaCost.trimmed();
        if (!cost.isEmpty() && cost != QLatin1String("no cost") && !rules::ManaCost::parse(cost).valid) {
            return false;
        }
        const rules::CardFace *textBox = textBoxFaceOf(library, card);
        const bool raisesDevotion =
            textBox && std::any_of(textBox->statics.cbegin(), textBox->statics.cend(), [](const auto &line) {
                return line.kind == QLatin1String("Mode") && line.api == QLatin1String("Devotion");
            });
        if (raisesDevotion) {
            // Whether it lost the ability can itself wait on a type, which is what is being asked here.
            const BoardEvalScope scope(player->getGame(), library);
            BoardEvalCache *cache = activeEvalCache(player->getGame(), library);
            if (!cache) {
                return false;
            }
            ensureStaticIndex(*cache);
            if (cache->anyRemoveAllAbilities) {
                return false;
            }
        }
    }
    return true;
}

/// Whether anything but its own devotion line could change the types of @p god: a line of another permanent, of a card
/// in the command zone or of an Effect, or a buff on it. Only a line that can't reach it is let through: one about its
/// own permanent, one about what it is attached to, one for lands alone.
bool otherTypeChangeMayReach(const Server_Card *god,
                             const QList<Server_Player *> &players,
                             const rules::CardScriptLibrary &library)
{
    Server_Game *game = players.isEmpty() ? nullptr : players.first()->getGame();
    const rules::CardFace *godFace = printedFaceOf(library, god);
    if (!game || !godFace) {
        return true;
    }
    QStringList godTypes = godFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    god->getCopyMods().applyToTypes(godTypes);
    const bool land = godTypes.contains(QStringLiteral("Land"));
    const auto mayReach = [&](const rules::ScriptAbility &ability, const QMap<QString, QString> &svars,
                              const Server_Card *from) {
        if (!rules::changesTypes(ability)) {
            return false;
        }
        if (from == god) {
            return !typeGrantOf(ability, svars).decidedByDevotion(ability, svars);
        }
        const QString defined = rules::RulesSupportLinkSpec(ability).affectedDefined().trimmed();
        if (from && defined == QLatin1String("Self")) {
            return false;
        }
        if (from && (defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped"))) {
            return from->getParentCard() == god;
        }
        const QStringList terms = rules::RulesSupportLinkSpec(ability).affected().split(QLatin1Char(','));
        const bool landsOnly = std::all_of(terms.cbegin(), terms.cend(), [](const QString &term) {
            return term.section(QLatin1Char('.'), 0, 0).trimmed() == QLatin1String("Land");
        });
        return land || !defined.isEmpty() || !landsOnly;
    };
    const auto faceMayReach = [&](const rules::CardFace *face, const Server_Card *from, bool command) {
        return face && std::any_of(face->statics.cbegin(), face->statics.cend(), [&](const auto &ability) {
                   return (!command || rules::effectZoneNames(ability, QStringLiteral("Command"))) &&
                          mayReach(ability, face->svars, from);
               });
    };
    for (const Server_Player *player : players) {
        for (const Server_Card *card : permanentsOf(player)) {
            const rules::CardFace *face = card->getFaceDown() ? nullptr : textBoxFaceOf(library, card);
            if (faceMayReach(face, card, false) ||
                (!face && !card->getFaceDown() && card->getParentCard() == god)) { // an Aura the server can't read
                return true;
            }
        }
        if (const Server_CardZone *command = player->getZones().value(ZoneNames::COMMAND, nullptr)) {
            for (const Server_Card *card : command->getCards()) {
                if (!card->getFaceDown() && faceMayReach(textBoxFaceOf(library, card), card, true)) {
                    return true;
                }
            }
        }
    }
    for (const EffectStaticSource &effect : effectStaticSources(game, library)) {
        if (mayReach(effect.ability, effect.face ? effect.face->svars : QMap<QString, QString>(), nullptr)) {
            return true;
        }
    }
    const int godPlayer =
        god->getZone() && god->getZone()->getPlayer() ? god->getZone()->getPlayer()->getPlayerId() : -1;
    const QList<EndOfTurnBuff> &buffs = game->buffs().getEotBuffs();
    return std::any_of(buffs.cbegin(), buffs.cend(), [&](const EndOfTurnBuff &buff) {
        return buff.targetPlayerId == godPlayer && buff.targetCardId == god->getId() &&
               (!buff.addTypes.isEmpty() || !buff.removeTypes.isEmpty() || buff.removeCardTypes ||
                buff.removeSubTypes || buff.removeCreatureTypes || buff.removeLandTypes || buff.allCreatureTypes);
    });
}
} // namespace

bool typeSettledByDevotion(const rules::ScriptAbility &ability,
                           const QMap<QString, QString> &svars,
                           const Server_Card *source,
                           const Server_Player *controller,
                           const QList<Server_Player *> &players,
                           const rules::CardScriptLibrary &library)
{
    return source && controller && typeGrantOf(ability, svars).decidedByDevotion(ability, svars) &&
           devotionCostsKnown(controller, library) && !otherTypeChangeMayReach(source, players, library);
}

bool anyTypeChangingStatic(const QList<Server_Player *> &players, const rules::CardScriptLibrary &library)
{
    BoardEvalCache *cache = !players.isEmpty() && players.first()->getGame()
                                ? activeEvalCache(players.first()->getGame(), library)
                                : nullptr;
    if (cache && cache->typesMutable) {
        return *cache->typesMutable;
    }
    auto finish = [cache](bool found) {
        if (cache) {
            cache->typesMutable = found;
        }
        return found;
    };
    // @p source and @p controller are null for an Effect's line.
    auto checkAbility = [&](const rules::ScriptAbility &ability, const QMap<QString, QString> &svars,
                            const Server_Card *source, const Server_Player *controller) {
        {
            // A plain AddType$ of subtypes only (a land type, Angel) is read by grantedTypesOf, which feeds
            // factsOf, so it leaves card-type tests (Creature, Land ...) answerable. A card type, or anything else,
            // does not. A removal never does either: whether it applies now can be unknown (its gate).
            if (rules::changesTypes(ability)) {
                const rules::TypeGrant grant = typeGrantOf(ability, svars);
                static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                                      "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
                bool subtypesOnly = grant.supported() && !grant.removal.any();
                for (const QString &type : grant.types) {
                    subtypesOnly = subtypesOnly && !cardTypes.contains(type);
                }
                if (subtypesOnly) {
                    return false;
                }
                // typeGrantsOf applies a supported, ungated line whose selector reads no type exactly, in
                // layer order, so factsOf already holds the changed types and the type tests stay answerable.
                if (grant.decidedInLayerOrder(ability)) {
                    return false;
                }
                // A Theros God: typeGrantsOf counts the devotion itself, so whether it is a creature is settled.
                if (typeSettledByDevotion(ability, svars, source, controller, players, library)) {
                    return false;
                }
                return true;
            }
        }
        return false;
    };
    auto checkFace = [&](const rules::CardFace *face, const Server_Card *source, const Server_Player *controller) {
        for (const rules::ScriptAbility &ability : face->statics) {
            if (checkAbility(ability, face->svars, source, controller)) {
                return true;
            }
        }
        return false;
    };
    // An Effect's `AddType$` line counts the same as a permanent's.
    if (!players.isEmpty() && players.first()->getGame()) {
        const QList<EffectStaticSource> effects = effectStaticSources(players.first()->getGame(), library);
        if (std::any_of(effects.cbegin(), effects.cend(), [&](const EffectStaticSource &e) {
                return e.face && checkAbility(e.ability, e.face->svars, nullptr, nullptr);
            })) {
            return finish(true);
        }
    }
    if (cache) {
        ensureStaticIndex(*cache);
        for (const BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
            if (checkFace(ref.printedFace, ref.card, ref.player)) {
                return finish(true);
            }
        }
        return finish(false);
    }
    for (const Server_Player *player : players) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        if (!table) {
            continue;
        }
        for (const Server_Card *card : table->getCards()) {
            const rules::CardFace *face = (card->getFaceDown() || !serverrules::exists(card))
                                              ? nullptr
                                              : serverrules::printedFaceOf(library, card);
            if (!face) {
                continue;
            }
            if (checkFace(face, card, player)) {
                return finish(true);
            }
        }
    }
    return finish(false);
}

bool controllerIsCorrupted(const Server_Player *player)
{
    const Server_Counter *poison =
        player ? player->getCounters().value(player->getPoisonCounterId(), nullptr) : nullptr;
    return poison && poison->getCount() >= 3;
}

int countControlledPermanents(const Server_Player *player)
{
    int count = 0;
    for (const Server_Card *card : permanentsOf(player)) {
        if (!card->isOfferedTrigger()) {
            ++count;
        }
    }
    return count;
}

namespace
{

/// The permanents @p who controls of @p type, counted with the types they have now. Unset when the board can't be
/// read: no game, a type-changing static, or a permanent whose types are hidden (face-down) or mutable.
std::optional<int>
countPermanentsOfType(const rules::CardScriptLibrary &library, const Server_Player *who, const QString &type)
{
    if (!who) {
        return std::nullopt;
    }
    Server_Game *game = who->getGame();
    // Scope the board read so the per-card facts are computed once, unless a caller already scoped it.
    std::unique_ptr<BoardEvalScope> evalScope;
    if (game && !evalScopeOpen(game, library)) {
        evalScope = std::make_unique<BoardEvalScope>(game, library);
    }
    // A static that may add, remove or set types makes every type test unreadable: a permanent could be one (or
    // stop being one). factsOf alone does not carry that flag, so ask the board.
    const QList<Server_Player *> players = game ? livePlayers(game) : QList<Server_Player *>();
    if (!game || anyTypeChangingStatic(players, library)) {
        return std::nullopt;
    }
    int count = 0;
    for (const Server_Card *card : permanentsOf(who)) {
        const rules::CardFacts facts = factsOf(library, card, true, false, false, card, false);
        if (!facts.typesKnown || facts.typesMutable) {
            return std::nullopt; // a face-down permanent, or a static may change types: never guess
        }
        // A changeling is every creature type (CR 702.73a), matching the `Player.withMostType<Type>` resolver.
        const bool hasType = facts.types.contains(type) || (facts.changeling && rules::isCreatureTypeWord(type));
        count += hasType ? 1 : 0;
    }
    return count;
}

/// The creature cards in @p who's graveyard. Unset when a card's types can't be read.
std::optional<int> countCreatureCardsInYard(const rules::CardScriptLibrary &library, const Server_Player *who)
{
    if (!who) {
        return std::nullopt;
    }
    const Server_CardZone *grave = who->getZones().value(ZoneNames::GRAVE);
    if (!grave) {
        return 0;
    }
    int count = 0;
    for (const Server_Card *card : grave->getCards()) {
        const rules::CardFacts facts = factsOf(library, card, false, false, false, nullptr, false);
        if (!facts.typesKnown || facts.typesMutable) {
            return std::nullopt;
        }
        count += facts.types.contains(QLatin1String("Creature")) ? 1 : 0;
    }
    return count;
}

} // namespace

std::optional<bool>
controlsMoreLandsThanYou(const rules::CardScriptLibrary &library, const Server_Player *player, const Server_Player *you)
{
    const std::optional<int> yours = countPermanentsOfType(library, you, QStringLiteral("Land"));
    const std::optional<int> theirs = countPermanentsOfType(library, player, QStringLiteral("Land"));
    if (!yours || !theirs) {
        return std::nullopt;
    }
    return *theirs > *yours;
}

std::optional<bool> controlsMostPermanents(const Server_Player *player)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game) {
        return std::nullopt;
    }
    const int mine = countControlledPermanents(player);
    for (const Server_Player *other : livePlayers(game)) {
        if (other != player && countControlledPermanents(other) >= mine) {
            return false; // tied or behind: not "more than each other player"
        }
    }
    return true;
}

std::optional<bool> playerCompareHolds(const rules::CardScriptLibrary &library,
                                       rules::PlayerSpec::CompareCount count,
                                       bool fewer,
                                       const Server_Player *player,
                                       const Server_Player *reference)
{
    using C = rules::PlayerSpec::CompareCount;
    if (!player || !reference || count == C::None) {
        return std::nullopt;
    }
    const auto read = [&](const Server_Player *who) -> std::optional<int> {
        switch (count) {
            case C::Creatures:
                return countPermanentsOfType(library, who, QStringLiteral("Creature"));
            case C::Lands:
                return countPermanentsOfType(library, who, QStringLiteral("Land"));
            case C::Life: {
                const Server_Counter *life = who->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
                return life ? std::optional<int>(life->getCount()) : std::nullopt;
            }
            case C::CardsInHand: {
                const Server_CardZone *hand = who->getZones().value(ZoneNames::HAND);
                return hand ? std::optional<int>(static_cast<int>(hand->getCards().size())) : std::nullopt;
            }
            case C::CreatureCardsInYard:
                return countCreatureCardsInYard(library, who);
            case C::None:
                break;
        }
        return std::nullopt;
    };
    const std::optional<int> mine = read(player);
    const std::optional<int> theirs = read(reference);
    if (!mine || !theirs) {
        return std::nullopt;
    }
    return fewer ? *mine < *theirs : *mine > *theirs;
}

void checkPermanentAscend(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges)
{
    if (!game || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    QList<int> toBless;
    {
        BoardEvalScope evalScope(game, library);
        for (const Server_Player *player : livePlayers(game)) {
            const int pid = player->getPlayerId();
            if (game->hasCitysBlessing(pid) || countControlledPermanents(player) < 10) {
                continue;
            }
            for (const Server_Card *card : permanentsOf(player)) {
                if (card->getFaceDown() || card->isOfferedTrigger()) {
                    continue;
                }
                const rules::CardFace *printed = printedFaceOf(library, card);
                if (!printed || !printed->keywords.contains(QStringLiteral("Ascend"))) {
                    continue;
                }
                const rules::CardFace *face = faceOf(library, card);
                if (face && face->keywords.contains(QStringLiteral("Ascend")) &&
                    abilityLossOf(game, library, card).kind == AbilityLossKind::None) {
                    toBless.append(pid);
                    break;
                }
            }
        }
    }
    if (!toBless.isEmpty()) {
        for (int pid : toBless) {
            game->grantDesignation(Command_SetDesignation::CITYS_BLESSING, pid, ges); // records in the active resolve
        }
        invalidateActiveEvalCache(game);
    }
}

VanishedTarget
targetFacts(Server_Game *game, const Server_Card *spell, Server_ArrowTarget *target, const Server_CardZone *leftZone)
{
    VanishedTarget gone;
    if (qobject_cast<Server_Player *>(target)) {
        gone.player = true;
        gone.known = true;
    } else if (const auto *card = qobject_cast<Server_Card *>(target)) {
        const rules::CardScriptLibrary *library = game && game->getRoom() && game->getRoom()->getServer()
                                                      ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                      : nullptr;
        const Server_CardZone *zone = card->getZone() ? card->getZone() : leftZone;
        const Server_CardZone *spellZone = spell->getZone();
        if (library && zone && zone->getPlayer() && spellZone && spellZone->getPlayer()) {
            const bool youControl = zone->getPlayer() == spellZone->getPlayer();
            gone.facts = factsOf(*library, card, youControl);
            if (zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                gone.facts.ownerKnown = true; // every other zone belongs to its owner
                gone.facts.youOwn = youControl;
            }
            gone.zone = zone->getName();
            gone.controllerId = zone->getPlayer()->getPlayerId();
            gone.known = true;
        }
    }
    return gone;
}

void noteTargetVanished(Server_Game *game, const Server_Arrow *arrow, const Server_CardZone *leftZone)
{
    Server_Card *spell = arrow->getStartCard();
    spell->setVanishedTargets(spell->getVanishedTargets() + 1);
    VanishedTarget gone = targetFacts(game, spell, arrow->getTargetItem(), leftZone);
    gone.arrowId = arrow->getId();
    gone.linksKnown = arrow->getDrawnLegality() == Server_Arrow::DrawnLegality::Legal;
    gone.legalLinks = arrow->getDrawnLegalLinks();
    QList<VanishedTarget> all = spell->getVanishedFacts();
    all.append(gone);
    spell->setVanishedFacts(all);
}

rules::Match staticConditionMatch(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const rules::StaticCondition &condition,
                                  const rules::CardFace &face,
                                  Server_Player *controller,
                                  const Server_Card *source)
{
    if (!condition.conditional) {
        return rules::Match::Yes;
    }
    if (!game || !controller || !condition.measurable(face.svars)) {
        return rules::Match::Unknown;
    }
    const std::shared_ptr<const rules::BoardView> board =
        buildBoardSharedForGame(game, players, library, controller, source, anyTypeChangingStatic(players, library));
    return condition.evaluate(condition.measure(*board, face.svars));
}

} // namespace serverrules
