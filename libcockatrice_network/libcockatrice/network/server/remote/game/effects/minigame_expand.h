#ifndef COCKATRICE_EFFECTS_MINIGAME_EXPAND_H
#define COCKATRICE_EFFECTS_MINIGAME_EXPAND_H

// MINIGAMES-2: Clash (CR 701.30) and TwoPiles (Fact or Fiction style separation).
//
// Both are expanded while the resolver plans the chain, like Vote (vote_expand.h): the players' answers are prompt
// answers, so planning again replays them and nothing new is stored.
//
// Clash: the caster picks the opponent (asked only when there are several), both players reveal their top card, the
// higher mana value wins, then each player answers a top/bottom prompt. WinSubAbility$ (or OtherwiseSubAbility$) is
// spliced in after the clash link; the clash link itself only announces the reveal and moves the bottomed cards.
//
// TwoPiles: the cards an earlier link remembered (`DefinedCards$ Remembered`) are separated by the Separator$ player
// (a PICK_CARDS prompt: the cards picked make pile 1, the rest pile 2) and the Chooser$ player picks a pile. The chain
// becomes marker links around the two sub-abilities, so each of them sees its own pile as the remembered cards:
//   TwoPiles(Split) TwoPiles(Chosen) <ChosenPile> TwoPiles(Unchosen) <UnchosenPile> TwoPiles(Restore)
//
// The handlers are registered here, the first time one of these links is expanded, so that this slice does not need
// the registration files other open PRs edit (effect_handler.cpp, effect_registry.*, CMake lists).

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"
#include "server_response_containers.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>

namespace minigames
{

inline QString playerName(const Server_Player *p)
{
    return QString::fromStdString(p->getUserInfo()->name());
}

inline int libraryPosition(const Server_CardZone *deck, int cardId)
{
    const auto &cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards.at(i)->getId() == cardId) {
            return i;
        }
    }
    return -1;
}

inline void announce(GameEventStorage &ges, Server_Player *who, const QString &what, const QString &reason, int value)
{
    effecthandlers::notice(ges, who->getPlayerId(), Event_GameLogNotice::LIBRARY_LOOKED, what, reason, value,
                           effecthandlers::kNoticeCardIdUnset, ZoneNames::DECK);
}

inline bool moveLibraryCard(Server_Player *player, GameEventStorage &ges, int cardId, bool toBottom)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const int pos = deck ? libraryPosition(deck, cardId) : -1;
    if (pos < 0) {
        return false;
    }
    CardToMove move;
    move.set_card_id(pos);
    return mutators::moveCard(player, ges, deck, {&move}, deck, toBottom ? deck->getCards().size() - 1 : 0, 0, false) ==
           Response::RespOk;
}

// ---------------------------------------------------------------------------------------------------- Clash

/// Links that change the top of a library. A Clash planned after one of them would read a library that is not the one
/// it will meet, so it is refused rather than guessed. Besides the library APIs, any link whose origin or destination
/// is a library counts (Memory Lapse's `Counter | Destination$ TopOfLibrary`, a `ChangeZone | LibraryPosition$ 0`): a
/// ChangeZone only counts when its Origin$ names the library, All or Any, and any link's Destination$ /
/// DestinationZone$ / DestinationAlternative$ word names it (Library, TopOfLibrary, BottomOfLibrary,
/// ShuffleIntoLibrary). A graveyard-to-hand or stack-to-hand ChangeZone leaves the library alone and does not count.
/// So does any link naming the top card of a library the way the manifest handler reads it (`Defined$ ValidLibrary
/// Card.TopLibrary+ControlledBy P`, PlayerSpec::topOfLibraryPlayer), whatever its API. The APIs whose default source
/// is the top of a library (Manifest, ManifestDread and Cloak with no Defined$) or that draw (Connive, Recruit, Learn)
/// or reveal and bottom it (Ripple) are listed, as the script carries no word.
inline bool changesLibraryTop(const rules::ScriptAbility &link)
{
    static const QSet<QString> apis = {
        "Draw",     "Mill",          "Dig",   "DigUntil", "Shuffle", "Scry",   "Surveil",    "Cascade",
        "Discover", "Explore",       "Seek",  "Play",     "Clash",   "Repeat", "RepeatEach", "RearrangeTopOfLibrary",
        "Manifest", "ManifestDread", "Cloak", "Connive",  "Recruit", "Learn",  "Ripple"};
    if (apis.contains(link.api) || link.has(QStringLiteral("LibraryPosition"))) {
        return true;
    }
    const QString library = rules::forgeWordOf(QString::fromLatin1(ZoneNames::DECK));
    if (link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) {
        // A ChangeZone only changes a library's top when one of its ends is the library (or its origin is
        // unrestricted): a graveyard-to-hand or stack-to-hand move leaves the library alone.
        for (const QString &word : link.param(QStringLiteral("Origin")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString origin = word.trimmed();
            if (origin == library || origin == QLatin1String("All") || origin == QLatin1String("Any")) {
                return true;
            }
        }
    }
    for (const auto &param : link.params) {
        if (!rules::PlayerSpec::topOfLibraryPlayer(param.second).isEmpty()) {
            return true;
        }
    }
    for (const char *key : {"Destination", "DestinationZone", "DestinationAlternative"}) {
        for (const QString &word : link.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (word.trimmed().endsWith(library)) {
                return true;
            }
        }
    }
    return false;
}

/// Whether @p link moves cards out of a hand. Which card goes, and so whether a replacement line of its own sends it to
/// a library, is hidden while the chain is planned.
inline bool movesHandCards(const rules::ScriptAbility &link)
{
    return link.api == QLatin1String("Discard") || link.api == QLatin1String("Balance") ||
           link.param(QStringLiteral("Origin")).contains(QLatin1String("Hand"));
}

/// #4403: whether the clash @p link waits until the links before it in @p chain have run, because one of them moves
/// cards out of a hand. It then reads the libraries as they really are, and nothing is refused (or shown) up front
/// because of a card in a hand.
inline bool clashWaitsForHandMove(const rules::ScriptAbility &link, const QList<rules::ScriptAbility> &chain)
{
    return link.api == QLatin1String("Clash") && std::any_of(chain.cbegin(), chain.cend(), movesHandCards);
}

/// Whether @p link may take a permanent off the battlefield or a spell off the stack, which a replacement line may then
/// send into a library. Only APIs that move neither are left out; any other counts.
inline bool mayMovePublicCards(const rules::ScriptAbility &link)
{
    static const QSet<QString> still = {"Draw",       "GainLife", "LoseLife",      "Fog",       "PreventDamage",
                                        "Protection", "Token",    "Tap",           "TapAll",    "Untap",
                                        "UntapAll",   "Cleanup",  "Nothing",       "BlankLine", "TargetOnly",
                                        "StoreSVar",  "Reveal",   "PeekAndReveal", "RevealHand"};
    return !still.contains(link.api);
}

/// Whether a live replacement line may send a card an earlier link moves into a library instead (Gravebane Zombie's "if
/// it would die, put it on top of its owner's library instead"). Then a link that destroys, sacrifices, counters or
/// kills a card may change a library's top before the Clash reveals it. Reads public cards only (#4403): the lines of
/// the face-up permanents and command-zone cards (the replacement index), the effects', and, when @p fromStack (a link
/// counters a spell), the own lines of the face-up cards on the stack. A face-down card has no such line (CR 708.2),
/// and a card in a hand is not read: a clash after a link that moves one waits (clashWaitsForHandMove). Granted lines,
/// which this does not read, count. A line the move verdict can't apply already refuses the move.
inline bool boardRedirectsMovesToLibrary(Server_Game *game, const rules::CardScriptLibrary &library, bool fromStack)
{
    if (!game) {
        return false;
    }
    serverrules::BoardEvalScope scope(game, library);
    const QString libraryWord = rules::forgeWordOf(QString::fromLatin1(ZoneNames::DECK));
    auto toLibrary = [&](const rules::CardFace &face, const QList<rules::ScriptAbility> &lines) {
        for (const rules::ScriptAbility &line : lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
            if (spec.kind == rules::ReplacementSpec::Inert || !(spec.events & rules::ReplacementSpec::MoveEvent)) {
                continue;
            }
            if ((spec.redirect.present && spec.redirect.newDestination == libraryWord) ||
                (spec.moveBody.present && spec.moveBody.newDestination == libraryWord)) {
                return true;
            }
        }
        return false;
    };
    serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library);
    if (!cache || cache->anyReplacementGrantor) {
        return true; // granted lines are not read here
    }
    serverrules::ensureReplacementIndex(*cache);
    if (cache->replacementEventsMask & rules::ReplacementSpec::MoveEvent) {
        for (const serverrules::BoardEvalCache::ReplacementRef &ref : cache->cardsWithReplacements) {
            if (!ref.card || !(ref.events & rules::ReplacementSpec::MoveEvent) || ref.zone.isEmpty()) {
                continue; // effects are read below
            }
            if (ref.card->getFaceDown()) {
                continue; // the index lists its printed lines, which don't work and which nobody may learn of
            }
            const rules::CardFace *printed = serverrules::textBoxFaceOf(library, ref.card);
            const rules::CardFace *face = serverrules::faceOf(library, ref.card);
            if ((printed && toLibrary(*printed, printed->replacements)) ||
                (face && toLibrary(*face, face->replacements))) {
                return true;
            }
        }
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(game, library)) {
            if (!source.face || toLibrary(*source.face, source.lines)) {
                return true;
            }
        }
    }
    for (Server_Player *player : fromStack ? serverrules::livePlayers(game) : QList<Server_Player *>()) {
        const Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
        for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            const rules::CardFace *printed = card->getFaceDown() ? nullptr : serverrules::textBoxFaceOf(library, card);
            if (printed && !printed->replacements.isEmpty() && toLibrary(*printed, printed->replacements)) {
                return true;
            }
        }
    }
    return false;
}

class ClashEffect : public PlannedEffect
{
public:
    ClashEffect(QList<Server_Player *> _players,
                QList<int> _cardIds,
                QList<bool> _bottom,
                QString _log,
                QString _name,
                QList<Server_Player *> _clashers,
                QList<bool> _won,
                Server_Game *_game)
        : players(std::move(_players)), cardIds(std::move(_cardIds)), bottom(std::move(_bottom)), log(std::move(_log)),
          name(std::move(_name)), clashers(std::move(_clashers)), won(std::move(_won)), game(_game)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        announce(ges, players.value(0), name, log, players.size());
        for (int i = 0; i < players.size(); ++i) {
            if (!bottom.value(i) || cardIds.value(i) < 0) {
                continue;
            }
            if (moveLibraryCard(players.at(i), ges, cardIds.at(i), true)) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Handler;
                step.handler = QStringLiteral("Clash");
                step.playerId = players.at(i)->getPlayerId();
                step.data.insert(QStringLiteral("card"), cardIds.at(i));
                undoSteps.append(step);
            }
        }
        // CLASHED-TRIGGER: Mode$ Clashed, once per clasher, after the reveal and the top/bottom moves are known.
        if (game) {
            for (int i = 0; i < clashers.size(); ++i) {
                game->notePlayerEvent(rules::TriggerSpec::Event::Clashed, clashers.at(i)->getPlayerId(),
                                      won.value(i) ? 1 : 0);
            }
        }
    }

private:
    QList<Server_Player *> players;
    QList<int> cardIds;
    QList<bool> bottom;
    QString log;
    QString name;
    QList<Server_Player *> clashers;
    QList<bool> won;
    Server_Game *game;
};

class ClashHandler : public EffectHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("Clash");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("Clash")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // ClashMoves$ "playerId:cardId:top|bottom,..." and ClashLog$ were written by minigames::expand.
        QList<Server_Player *> players;
        QList<int> ids;
        QList<bool> bottom;
        for (const QString &part : link.param(QStringLiteral("ClashMoves")).split(',', Qt::SkipEmptyParts)) {
            const QStringList f = part.split(':');
            Server_Player *p = f.size() == 3 ? effecthandlers::findLivePlayer(ctx.game, f.at(0).toInt()) : nullptr;
            if (!p) {
                return QStringLiteral("a player in this clash has left the game; resolve it by hand");
            }
            players.append(p);
            ids.append(f.at(1).toInt());
            bottom.append(f.at(2) == QLatin1String("bottom"));
        }
        if (players.isEmpty()) {
            return QStringLiteral("this clash has no players; resolve it by hand");
        }
        // ClashResults$ "playerId:1|0,..." (1 = that player won) was also written by minigames::expand.
        QList<Server_Player *> clashers;
        QList<bool> won;
        for (const QString &part : link.param(QStringLiteral("ClashResults")).split(',', Qt::SkipEmptyParts)) {
            const QStringList f = part.split(':');
            Server_Player *p = f.size() == 2 ? effecthandlers::findLivePlayer(ctx.game, f.at(0).toInt()) : nullptr;
            if (!p) {
                return QStringLiteral("a player in this clash has left the game; resolve it by hand");
            }
            clashers.append(p);
            won.append(f.at(1) == QLatin1String("1"));
        }
        // EFFECT-REMEMBERS-WHAT-IT-MOVED: `RememberClasher$ True` keeps the opposing clasher in this resolve's
        // remembered-player set, which a later link of the chain reads (`Defined$ Remembered`, Captivating Glance's
        // `NewController$ Remembered`). The branch is spliced after this link, so it is recorded at plan time.
        if (link.param(QStringLiteral("RememberClasher")).trimmed() == QLatin1String("True") && ctx.remembered) {
            for (Server_Player *clasher : clashers) {
                if (clasher != ctx.caster && !ctx.remembered->players.contains(clasher)) {
                    ctx.remembered->players.append(clasher);
                    ctx.remembered->playersProduced = true;
                }
            }
        }
        out.effects.append(std::make_shared<ClashEffect>(players, ids, bottom, link.param(QStringLiteral("ClashLog")),
                                                         effecthandlers::nameOf(ctx.spell), clashers, won, ctx.game));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck || deck->getCards().isEmpty() ||
            deck->getCards().last()->getId() != step.data.value(QStringLiteral("card")).toInt()) {
            return QStringLiteral("a card clashed to the bottom of a library has moved since");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (Server_Player *p = effecthandlers::findLivePlayer(game, step.playerId)) {
            moveLibraryCard(p, ges, step.data.value(QStringLiteral("card")).toInt(), false);
        }
    }
};

// -------------------------------------------------------------------------------------------------- TwoPiles

struct PileState
{
    QList<Server_Card *> all;
    QList<Server_Card *> chosen;
    QList<Server_Card *> unchosen;
    /// The pool was gathered by ValidCards$, so it is not itself part of the remembered set.
    bool gathered = false;
    QList<Server_Card *> before; ///< remembered before the split
    bool producedBefore = false;
};

class PileNoteEffect : public PlannedEffect
{
public:
    PileNoteEffect(Server_Player *_who, QString _text, QString _name)
        : who(_who), text(std::move(_text)), name(std::move(_name))
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        announce(ges, who, name, text, 2);
    }

private:
    Server_Player *who;
    QString text;
    QString name;
};

inline QString pileLabel(const QList<Server_Card *> &cards, bool hidden = false)
{
    if (hidden) {
        // Hidden pile: only its size is shown, never the names.
        const int n = int(cards.size());
        return n == 1 ? QStringLiteral("1 face-down card") : QStringLiteral("%1 face-down cards").arg(n);
    }
    QStringList names;
    for (const Server_Card *c : cards) {
        names.append(effecthandlers::nameOf(c)); // a face-down permanent is never named
    }
    return names.isEmpty() ? QStringLiteral("(no cards)") : names.join(QStringLiteral(", "));
}

/// Whether a card of a DefinedPiles$ pile will lie face down in exile when the piles are looked at.
inline bool liesFaceDown(const Server_Card *c, const RememberedCards &remembered)
{
    return !remembered.turnedFaceUp.contains(c) &&
           (remembered.exiledFaceDown.contains(c) ||
            (c->getZone() && c->getZone()->getName() == ZoneNames::EXILE && c->getFaceDown()));
}

/// Whether it lies face up in exile: turned up by an earlier link of this plan, or already so.
inline bool liesFaceUp(const Server_Card *c, const RememberedCards &remembered)
{
    return remembered.turnedFaceUp.contains(c) || (!remembered.exiledFaceDown.contains(c) && c->getZone() &&
                                                   c->getZone()->getName() == ZoneNames::EXILE && !c->getFaceDown());
}

class TwoPilesHandler : public EffectHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("TwoPiles");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("TwoPiles")};
    }

    /// Defined$, which defaults to the targeted player when the link targets (Forge reads the target players first).
    static QString definedWordOf(const rules::ScriptAbility &link)
    {
        const QString word = link.param(QStringLiteral("Defined"));
        return word.isEmpty() && link.has(QStringLiteral("ValidTgts")) ? QStringLiteral("Targeted") : word;
    }

    /// The player a Defined$/Separator$/Chooser$ word names. A lone opponent is chosen without a question; with several
    /// the caster is asked. Returns false when a question is open (plan must stop) or the word is unsupported (@p why).
    static bool
    playerFor(const QString &word, const EffectPlanContext &ctx, Server_Player *&out, QString &why, bool &waiting)
    {
        waiting = false;
        if (word.isEmpty() || word == QLatin1String("You")) {
            out = ctx.caster;
            return true;
        }
        if (word == QLatin1String("Targeted") || word == QLatin1String("TargetedPlayer")) {
            // ACTOR-FROM-TARGET: the one player this link (or its parent) targeted.
            const QList<Server_Player *> targeted = effecthandlers::targetedPlayers(ctx);
            if (targeted.size() != 1) {
                why = QStringLiteral("there is no single targeted player; resolve it by hand");
                return false;
            }
            out = targeted.first();
            return true;
        }
        if (word != QLatin1String("Opponent")) {
            // A RepeatEach pass frames its player (`RepeatEachPlayer[:id]`, rewritten from `Remembered`), and the
            // chain's own player lookup resolves it; a word that names exactly one player is read the same way.
            const QList<Server_Player *> named =
                ctx.definedPlayers ? ctx.definedPlayers(word) : QList<Server_Player *>();
            if (named.size() == 1) {
                out = named.first();
                return true;
            }
            why = QStringLiteral("this effect names its player as %1; resolve it by hand").arg(word);
            return false;
        }
        QList<Server_Player *> opponents;
        for (Server_Player *p : ctx.players) {
            if (p != ctx.caster) {
                opponents.append(p);
            }
        }
        if (opponents.isEmpty()) {
            why = QStringLiteral("there is no opponent to separate or choose");
            return false;
        }
        if (opponents.size() == 1) {
            out = opponents.first();
            return true;
        }
        PromptSpec spec;
        spec.kind = PromptSpec::PickPlayer;
        spec.text = QStringLiteral("Choose an opponent (%1)").arg(word);
        for (Server_Player *p : opponents) {
            spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()), playerName(p), p->getPlayerId()});
        }
        QStringList keys;
        if (!ctx.ask(spec, keys)) {
            waiting = true;
            return false;
        }
        out = effecthandlers::findLivePlayer(ctx.game, keys.first().mid(1).toInt());
        return out != nullptr;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString step = link.param(QStringLiteral("PileStep"));
        if (!ctx.remembered) {
            return QStringLiteral("this effect has nowhere to keep its piles; resolve it by hand");
        }
        if (step == QLatin1String("Split")) {
            return planSplit(link, ctx, out);
        }
        const auto it = states.constFind(ctx.remembered);
        if (it == states.constEnd()) {
            return QStringLiteral("these piles were not separated; resolve it by hand");
        }
        if (step == QLatin1String("Chosen")) {
            ctx.remembered->cards = it->chosen;
        } else if (step == QLatin1String("Unchosen")) {
            ctx.remembered->cards = it->unchosen;
        } else {
            const bool rememberChosen = link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True");
            // KeepRemembered$ True: what was remembered before the piles stays (a second TwoPiles reads it again).
            const bool keep = link.param(QStringLiteral("KeepRemembered")).trimmed() == QLatin1String("True");
            if (it->gathered || keep) {
                // The ValidCards$ pool was only gathered for the split (or KeepRemembered$ asks for it): what was
                // remembered before stays, and RememberChosen$ True adds the chosen pile to it (each RepeatEach pass
                // adds its own).
                ctx.remembered->cards = it->before;
                if (rememberChosen) {
                    for (Server_Card *card : it->chosen) {
                        if (!ctx.remembered->cards.contains(card)) {
                            ctx.remembered->cards.append(card);
                        }
                    }
                    // An empty pile is still a known set, also after the pass is over.
                    ctx.remembered->producedExplicitly = true;
                }
                ctx.remembered->produced = it->producedBefore || rememberChosen;
            } else {
                // TWOPILES-ZONES: RememberChosen$ True keeps just the chosen pile for the links after the piles.
                ctx.remembered->cards = rememberChosen ? it->chosen : it->all;
                ctx.remembered->produced = true;
            }
            states.remove(ctx.remembered);
            return {};
        }
        ctx.remembered->produced = true;
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }
    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }

private:
    QString planSplit(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        PileState state;
        state.before = ctx.remembered->cards;
        state.producedBefore = ctx.remembered->produced;
        Server_Player *definedHolder = nullptr; // the player Defined$ names, asked for once
        const bool fromTargets = link.param(QStringLiteral("DefinedCards")).trimmed() == QLatin1String("Targeted");
        bool fromPiles = false; // DefinedPiles$: the piles are already made
        if (fromTargets) {
            // TWOPILES-ZONES: the cards an earlier targeted link chose, still in the zone Zone$ names.
            const QString zoneName = link.param(QStringLiteral("Zone")).trimmed() == QLatin1String("Graveyard")
                                         ? QString::fromLatin1(ZoneNames::GRAVE)
                                         : QString::fromLatin1(ZoneNames::TABLE);
            QList<Server_Card *> cards;
            for (const EffectTarget &t : ctx.parentTargets) {
                if (t.card && t.card->getZone() && t.card->getZone()->getName() == zoneName &&
                    !cards.contains(t.card)) {
                    cards.append(t.card);
                }
            }
            ctx.remembered->cards = cards;
            ctx.remembered->produced = true;
        } else if (link.has(QStringLiteral("DefinedPiles"))) {
            // t8-762: pile 1 is what an earlier link remembered, pile 2 what an earlier link imprinted (this resolve's
            // memory only). Nobody separates; the Defined$ player (or the chooser) picks a pile.
            if (link.param(QStringLiteral("DefinedPiles")).trimmed() != QLatin1String("Remembered,Imprinted") ||
                !ctx.remembered->produced) {
                return QStringLiteral("the two piles are not known here; resolve it by hand");
            }
            state.chosen = ctx.remembered->cards;
            state.unchosen = ctx.remembered->imprinted;
            for (Server_Card *c : std::as_const(state.unchosen)) {
                if (state.chosen.contains(c)) {
                    return QStringLiteral("a card is in both piles; resolve it by hand");
                }
            }
            fromPiles = true;
        } else if (link.has(QStringLiteral("ValidCards")) && link.param(QStringLiteral("DefinedCards")).isEmpty()) {
            // ValidCards$ + Zone$: every card of that zone the selector names, whoever holds it. A pass of a
            // RepeatEach frames its player as the remembered one, so `RememberedPlayerCtrl` reads that player's cards.
            const QString zoneWord = link.param(QStringLiteral("Zone")).trimmed();
            const rules::ValidSelector selector =
                rules::ValidSelector::parse(link.param(QStringLiteral("ValidCards")).trimmed());
            const char *zoneName = zoneWord == QLatin1String("Graveyard")     ? ZoneNames::GRAVE
                                   : zoneWord == QLatin1String("Battlefield") ? ZoneNames::TABLE
                                                                              : nullptr;
            if (!zoneName || !selector.isSupported() || !ctx.library) {
                return QStringLiteral("the cards to separate can't be picked by the server; resolve it by hand");
            }
            // The piles are made of the cards of the player Defined$ names (Fight or Flight, Death or Glory). A
            // selector that names the pass's player itself (`RememberedPlayerCtrl`) looks at every player's cards.
            QList<Server_Player *> holders = ctx.players;
            if (!link.param(QStringLiteral("ValidCards")).contains(QLatin1String("RememberedPlayer"))) {
                QString why;
                bool waiting = false;
                if (!playerFor(definedWordOf(link), ctx, definedHolder, why, waiting)) {
                    return waiting ? QString() : why;
                }
                holders = {definedHolder};
            }
            QList<Server_Card *> cards;
            for (Server_Player *player : std::as_const(holders)) {
                Server_CardZone *zone = player->getZones().value(QString::fromLatin1(zoneName));
                for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                    // CR 702.26b: a phased-out permanent is treated as though it doesn't exist.
                    if (!serverrules::exists(card) || card->isOfferedTrigger() ||
                        (ctx.isLeaving && ctx.isLeaving(card))) {
                        continue;
                    }
                    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, player == ctx.caster, false,
                                                                  false, ctx.sourcePermanent);
                    // The pass frame holds the iteration's player among the remembered ones.
                    effectsupport::applyRememberedPlayers(facts, ctx.remembered, player);
                    if (zoneWord == QLatin1String("Graveyard")) {
                        facts.offBattlefield = true;
                        facts.ownerKnown = true; // a graveyard card is in its owner's zone
                        facts.ownerId = player->getPlayerId();
                        facts.youOwn = player == ctx.caster;
                    }
                    const rules::Match m = selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is one of the cards to separate; resolve it by "
                                              "hand")
                            .arg(effecthandlers::nameOf(card));
                    }
                    if (m == rules::Match::Yes) {
                        cards.append(card);
                    }
                }
            }
            ctx.remembered->cards = cards;
            ctx.remembered->produced = true;
            state.gathered = true;
        } else if (!ctx.remembered->produced) {
            return QStringLiteral("the cards to separate are not known here; resolve it by hand");
        }
        Server_Player *chooserDefault = definedHolder;
        Server_Player *separator = nullptr;
        Server_Player *chooser = nullptr;
        QString why;
        bool waiting = false;
        // Forge: Defined$ is the player who puts the piles to use (and chooses unless Chooser$ says otherwise).
        if (!chooserDefault && !playerFor(definedWordOf(link), ctx, chooserDefault, why, waiting)) {
            return waiting ? QString() : why;
        }
        if (!fromPiles && !playerFor(link.param(QStringLiteral("Separator")), ctx, separator, why, waiting)) {
            return waiting ? QString() : why;
        }
        const QString chooserWord = link.param(QStringLiteral("Chooser"));
        if (chooserWord.isEmpty()) {
            chooser = chooserDefault;
        } else if (!playerFor(chooserWord, ctx, chooser, why, waiting)) {
            return waiting ? QString() : why;
        }
        state.all = fromPiles ? state.chosen + state.unchosen : ctx.remembered->cards;
        // FaceDown$ One hides pile 1 (the picked cards) and True hides both: a hidden pile is named by its size
        // only, in the chooser's prompt and in the note everyone reads. The separator sees the cards in the split
        // prompt, so they are told which pile will be face down.
        const QString faceDown = link.param(QStringLiteral("FaceDown")).trimmed();
        // DefinedPiles$: the first pile is normally the face-down one (Abstract Performance exiles it face down), so it
        // is named by its size unless FaceDown$ says otherwise or all of it is face up.
        bool hidePile1 = faceDown == QLatin1String("One") || faceDown == QLatin1String("True");
        bool hidePile2 = faceDown == QLatin1String("True");
        if (fromPiles && faceDown.isEmpty()) {
            // A pile an earlier link turned face up is named; a second pile that lies face down is not.
            const auto all = [&](const QList<Server_Card *> &pile, auto &&test) {
                return !pile.isEmpty() && std::all_of(pile.begin(), pile.end(),
                                                      [&](const Server_Card *c) { return test(c, *ctx.remembered); });
            };
            hidePile1 = !all(state.chosen, liesFaceUp);
            hidePile2 = all(state.unchosen, liesFaceDown);
        }
        const int n = int(state.all.size());
        if (n > 0 && !fromPiles) {
            PromptSpec split;
            split.kind = PromptSpec::PickCards;
            split.responderId = separator->getPlayerId();
            split.min = 0;
            split.max = n;
            split.text =
                QStringLiteral("Separate the cards into two piles: pick the cards for pile 1, the rest make pile 2");
            if (hidePile1) {
                split.text += hidePile2 ? QStringLiteral(" (both piles will be face down)")
                                        : QStringLiteral(" (pile 1 will be face down)");
            }
            for (Server_Card *c : state.all) {
                auto *holder = qobject_cast<Server_Player *>(c->getZone()->getPlayer());
                PromptOption o;
                o.key = QStringLiteral("%1:%2").arg(holder->getPlayerId()).arg(c->getId());
                o.label = effecthandlers::nameOf(c);
                o.playerId = holder->getPlayerId();
                o.zoneName = c->getZone()->getName();
                o.cardId = c->getZone()->getName() == QLatin1String(ZoneNames::DECK)
                               ? libraryPosition(c->getZone(), c->getId())
                               : c->getId();
                split.options.append(o);
            }
            QStringList picked;
            if (!ctx.ask(split, picked)) {
                return {};
            }
            for (Server_Card *c : state.all) {
                auto *holder = qobject_cast<Server_Player *>(c->getZone()->getPlayer());
                const bool inFirst =
                    picked.contains(QStringLiteral("%1:%2").arg(holder->getPlayerId()).arg(c->getId()));
                (inFirst ? state.chosen : state.unchosen).append(c);
            }
        }
        if (n > 0) {
            // state.chosen holds pile 1 until the chooser answers.
            const QString pile1Label = pileLabel(state.chosen, hidePile1);
            const QString pile2Label = pileLabel(state.unchosen, hidePile2);
            PromptSpec pick;
            pick.kind = PromptSpec::PickMode;
            pick.responderId = chooser->getPlayerId();
            pick.text = separator ? QStringLiteral("Choose a pile (%1 separated them)").arg(playerName(separator))
                                  : QStringLiteral("Choose a pile");
            // The caster choosing between two DefinedPiles$ with no FaceDown$ or Chooser$ exiled both piles and
            // looks through them (Forge shows them the cards): the prompt, theirs alone, names every card. The
            // public note keeps the labels above.
            const bool looks = fromPiles && faceDown.isEmpty() && chooserWord.isEmpty() && chooser == ctx.caster;
            pick.options = {{QStringLiteral("pile1"),
                             QStringLiteral("Pile 1: %1").arg(looks ? pileLabel(state.chosen) : pile1Label)},
                            {QStringLiteral("pile2"),
                             QStringLiteral("Pile 2: %1").arg(looks ? pileLabel(state.unchosen) : pile2Label)}};
            pick.min = 1;
            pick.max = 1;
            QStringList answer;
            if (!ctx.ask(pick, answer)) {
                return {};
            }
            const bool pickedPile2 = answer.value(0) == QLatin1String("pile2");
            if (pickedPile2) {
                std::swap(state.chosen, state.unchosen);
            }
            out.effects.append(std::make_shared<PileNoteEffect>(
                ctx.caster,
                separator ? QStringLiteral("%1 separated the cards into two piles and %2 chose: %3 (the other: %4)")
                                .arg(playerName(separator), playerName(chooser), pickedPile2 ? pile2Label : pile1Label,
                                     pickedPile2 ? pile1Label : pile2Label)
                          : QStringLiteral("%1 chose a pile: %2 (the other: %3)")
                                .arg(playerName(chooser), pickedPile2 ? pile2Label : pile1Label,
                                     pickedPile2 ? pile1Label : pile2Label),
                effecthandlers::nameOf(ctx.spell)));
        }
        states.insert(ctx.remembered, state);
        return {};
    }

    mutable QHash<const RememberedCards *, PileState> states;
};

inline void ensureHandlers()
{
    static bool done = false;
    if (done) {
        return;
    }
    done = true;
    EffectHandlerRegistry &registry = EffectHandlerRegistry::instance();
    if (!registry.find(QStringLiteral("Clash"))) {
        registry.add(std::make_shared<ClashHandler>());
    }
    if (!registry.find(QStringLiteral("TwoPiles"))) {
        registry.add(std::make_shared<TwoPilesHandler>());
    }
}

// ------------------------------------------------------------------------------------------------- expansion

/// Expands @p link when it is a Clash or a TwoPiles: appends its marker links to @p chain and hands the sub-ability
/// SVars to @p spliceLink. Returns false (doing nothing) for any other API. @p ask is the resolver's prompt function;
/// when it returns false the plan stops there, as for every other prompt.
template <typename Ask, typename Splice, typename DefinedPlayers>
bool expand(const rules::ScriptAbility &link,
            const rules::CardFace &face,
            const rules::CardScriptLibrary &library,
            Server_Player *caster,
            const QList<Server_Player *> &players,
            QList<rules::ScriptAbility> &chain,
            Ask &&ask,
            Splice &&spliceLink,
            DefinedPlayers &&definedPlayers,
            bool &halted,
            QString &refusal)
{
    const bool clash = link.api == QLatin1String("Clash");
    if (!clash && link.api != QLatin1String("TwoPiles")) {
        return false;
    }
    ensureHandlers();
    auto subLink = [&](const QString &key, rules::ScriptAbility &sub) {
        const QString name = link.param(key).trimmed();
        if (name.isEmpty()) {
            return false;
        }
        sub = rules::ScriptAbility::parse(face.svars.value(name));
        if (!sub.isValid()) {
            halted = true;
            refusal = QStringLiteral("this effect's sub-ability %1 can't be read; resolve it by hand").arg(name);
        }
        return sub.isValid();
    };
    auto marker = [&](const QString &step) {
        rules::ScriptAbility m = link;
        if (step != QLatin1String("Split")) {
            // Only the split reads the targeted player; a copy that kept ValidTgts$ would count as a target more.
            m.params.removeIf([](const auto &pair) {
                return pair.first == QLatin1String("ValidTgts") || pair.first == QLatin1String("TgtPrompt");
            });
        }
        m.params.append({QStringLiteral("PileStep"), step});
        chain.append(m);
    };

    if (!clash) {
        marker(QStringLiteral("Split"));
        marker(QStringLiteral("Chosen"));
        rules::ScriptAbility sub;
        if (link.has(QStringLiteral("ChosenPile")) && subLink(QStringLiteral("ChosenPile"), sub)) {
            spliceLink(sub);
        }
        if (halted) {
            return true;
        }
        marker(QStringLiteral("Unchosen"));
        if (link.has(QStringLiteral("UnchosenPile")) && subLink(QStringLiteral("UnchosenPile"), sub)) {
            spliceLink(sub);
        }
        if (halted) {
            return true;
        }
        marker(QStringLiteral("Restore"));
        return true;
    }

    // Every earlier library-changing link must be a Draw of a fixed size by the caster; the clash then reveals the
    // card just below the ones drawn (the caster's library is offset by the sum, the opponent's is not).
    // An earlier link may also move a card that a replacement line then puts into a library instead. No earlier link
    // moves cards out of a hand here: such a clash waits for it (clashWaitsForHandMove).
    int casterDrawn = 0;
    const bool counters = std::any_of(chain.cbegin(), chain.cend(), [](const rules::ScriptAbility &earlier) {
        return earlier.api == QLatin1String("Counter");
    });
    const bool redirected = caster && std::any_of(chain.cbegin(), chain.cend(), mayMovePublicCards) &&
                            boardRedirectsMovesToLibrary(caster->getGame(), library, counters);
    for (const rules::ScriptAbility &earlier : chain) {
        if (!(redirected && mayMovePublicCards(earlier)) && !changesLibraryTop(earlier)) {
            continue;
        }
        bool fixed = earlier.api == QLatin1String("Draw");
        if (fixed) {
            const QString who = earlier.param(QStringLiteral("Defined")).trimmed();
            fixed = (who.isEmpty() || who == QLatin1String("You")) && !earlier.has(QStringLiteral("ValidTgts")) &&
                    !earlier.has(QStringLiteral("Optional")) && !earlier.has(QStringLiteral("Unless")) &&
                    !earlier.has(QStringLiteral("UnlessCost"));
        }
        int n = 1;
        if (fixed && earlier.has(QStringLiteral("NumCards"))) {
            const QString num = earlier.param(QStringLiteral("NumCards")).trimmed();
            n = num.toInt(&fixed);
            fixed = fixed && n >= 0;
        }
        if (!fixed) {
            halted = true;
            refusal = QStringLiteral(
                "an earlier effect of this spell changes the library the clash reveals; resolve the clash by hand");
            return true;
        }
        casterDrawn += n;
    }
    // CLASH-DEFINED: Defined$ (e.g. TriggeredDefendingPlayer, the player an attack trigger is naming) picks the
    // clashing opponent directly; without it the caster clashes with their only opponent, or is asked when there
    // are several.
    const QString definedWord = link.param(QStringLiteral("Defined")).trimmed();
    Server_Player *opponent = nullptr;
    QStringList keys;
    if (!definedWord.isEmpty()) {
        const QList<Server_Player *> named = definedPlayers(definedWord);
        if (named.isEmpty()) {
            halted = true;
            refusal = QStringLiteral("this clash's opponent (%1) can't be found; resolve it by hand").arg(definedWord);
            return true;
        }
        opponent = named.first();
    } else {
        QList<Server_Player *> opponents;
        for (Server_Player *p : players) {
            if (p != caster) {
                opponents.append(p);
            }
        }
        if (opponents.isEmpty()) {
            halted = true;
            refusal = QStringLiteral("there is no opponent to clash with");
            return true;
        }
        opponent = opponents.first();
        if (opponents.size() > 1) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickPlayer;
            spec.text = QStringLiteral("Clash with which opponent?");
            for (Server_Player *p : opponents) {
                spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()), playerName(p), p->getPlayerId()});
            }
            if (!ask(spec, keys)) {
                return true;
            }
            opponent = nullptr;
            for (Server_Player *p : opponents) {
                if (QStringLiteral("p%1").arg(p->getPlayerId()) == keys.value(0)) {
                    opponent = p;
                }
            }
            if (!opponent) {
                halted = true;
                refusal = QStringLiteral("that opponent is no longer in the game");
                return true;
            }
        }
    }
    const QList<Server_Player *> clashers = {caster, opponent};
    QList<int> values;
    QList<Server_Card *> tops;
    for (Server_Player *p : clashers) {
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        const int offset = p == caster ? casterDrawn : 0;
        if (offset > 0 && (!deck || deck->getCards().size() <= offset)) {
            halted = true;
            refusal = QStringLiteral("the library is too short to know what the clash reveals after the draw; "
                                     "resolve the clash by hand");
            return true;
        }
        Server_Card *top = deck && !deck->getCards().isEmpty() ? deck->getCards().value(offset) : nullptr;
        tops.append(top);
        int value = -1; // no card to reveal: it can't beat anything
        if (top) {
            const rules::CardFacts facts = serverrules::factsOf(library, top, p == caster, false);
            if (!facts.cmcKnown) {
                halted = true;
                refusal = QStringLiteral("the server can't read the mana value of %1; resolve the clash by hand")
                              .arg(top->getName());
                return true;
            }
            value = facts.cmc;
        }
        values.append(value);
    }
    const bool won = values.at(0) > values.at(1);
    QStringList moves;
    for (int i = 0; i < clashers.size(); ++i) {
        if (!tops.at(i)) {
            continue;
        }
        PromptSpec spec = twoOptionPrompt(
            PromptSpec::PickMode, clashers.at(i)->getPlayerId(),
            QStringLiteral("Clash: %1 revealed %2 (mana value %3) and %4 revealed %5 (mana value %6). Put %7 "
                           "on the top or the bottom of your library?")
                .arg(playerName(caster), tops.at(0) ? tops.at(0)->getName() : QStringLiteral("nothing"))
                .arg(values.at(0))
                .arg(playerName(opponent), tops.at(1) ? tops.at(1)->getName() : QStringLiteral("nothing"))
                .arg(values.at(1))
                .arg(tops.at(i)->getName()),
            QStringLiteral("top"), QStringLiteral("bottom"), QStringLiteral("Top"), QStringLiteral("Bottom"));
        spec.min = 1;
        spec.max = 1;
        if (!ask(spec, keys)) {
            return true;
        }
        moves.append(
            QStringLiteral("%1:%2:%3")
                .arg(clashers.at(i)->getPlayerId())
                .arg(tops.at(i)->getId())
                .arg(keys.value(0) == QLatin1String("bottom") ? QStringLiteral("bottom") : QStringLiteral("top")));
    }
    rules::ScriptAbility clashed = link;
    clashed.params.append({QStringLiteral("ClashMoves"),
                           moves.isEmpty() ? QStringLiteral("%1:-1:top").arg(caster->getPlayerId()) : moves.join(',')});
    // CLASHED-TRIGGER: who clashed and whether each of them won, for Mode$ Clashed (fired as ClashEffect executes).
    // A tie leaves both players not winning.
    clashed.params.append({QStringLiteral("ClashResults"), QStringLiteral("%1:%2,%3:%4")
                                                               .arg(caster->getPlayerId())
                                                               .arg(won ? 1 : 0)
                                                               .arg(opponent->getPlayerId())
                                                               .arg(values.at(1) > values.at(0) ? 1 : 0)});
    clashed.params.append(
        {QStringLiteral("ClashLog"),
         QStringLiteral("Clash: %1 revealed %2 (%3), %4 revealed %5 (%6); %7")
             .arg(playerName(caster), tops.at(0) ? tops.at(0)->getName() : QStringLiteral("nothing"))
             .arg(values.at(0))
             .arg(playerName(opponent), tops.at(1) ? tops.at(1)->getName() : QStringLiteral("nothing"))
             .arg(values.at(1))
             .arg(won ? QStringLiteral("%1 won").arg(playerName(caster))
                      : QStringLiteral("%1 did not win").arg(playerName(caster)))});
    chain.append(clashed);
    rules::ScriptAbility sub;
    if (subLink(won ? QStringLiteral("WinSubAbility") : QStringLiteral("OtherwiseSubAbility"), sub)) {
        spliceLink(sub);
    } else if (!won && face.svars.value(link.param(QStringLiteral("WinSubAbility")).trimmed())
                           .contains(QLatin1String("Remember"))) {
        // T8-675: the branch that would have remembered did not run, so later links read a known empty set.
        chain.append(rules::ScriptAbility::parse(QStringLiteral("DB$ Cleanup | EmptyRemembered$ True")));
    }
    return true;
}

} // namespace minigames

#endif
