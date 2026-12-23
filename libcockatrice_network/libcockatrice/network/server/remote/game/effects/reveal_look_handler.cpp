// RearrangeTopOfLibrary and RevealHand: the resolve side. The support side is
// libcockatrice/rules/effects/rearrange_top.cpp. RearrangeTopOfLibrary: the caster is shown the top N cards of a
// library (their own, or a targeted player's) through the prompt protocol, which sends the card names only to the
// caster, puts them back in the order they pick, and may shuffle the library instead. The planned top cards are
// rechecked when the effect runs; if the library moved on the effect is skipped and a notice says so. Undo restores the
// first order; a shuffle can't be undone. RevealHand: each named player's hand is shown to everyone in a notice, or
// (`Look$ True`) to the caster only through a prompt. The cards can be remembered for the links after it. Nothing
// moves, so there is nothing to undo. Reveal: the named player picks cards from their hand matching RevealValid$ and
// every player is told which; `RevealDefined$` shows the cards a Defined set names wherever they are and
// `RevealAllValid$` every card of the named player matching a selector; they can be remembered for the links after
// it. Also nothing to undo.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "choice_handlers.h"

#include <QHash>
#include <QRandomGenerator>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("RevealLook");
constexpr int kMaxRearrange = 20;
constexpr int kRankKeyStride = 100000; // card ids are per player
constexpr int kMaxRank = 1000000;

bool isTrue(const rules::ScriptAbility &link, const QString &key)
{
    return link.param(key).trimmed() == QLatin1String("True");
}

QVariantList toVariants(const QList<int> &ids)
{
    QVariantList list;
    for (int id : ids) {
        list.append(id);
    }
    return list;
}

QList<int> fromVariants(const QVariant &value)
{
    QList<int> ids;
    for (const QVariant &v : value.toList()) {
        ids.append(v.toInt());
    }
    return ids;
}

QList<int> topIds(const Server_CardZone *deck, int n)
{
    QList<int> ids;
    for (const Server_Card *card : deck->getCards().mid(0, n)) {
        ids.append(card->getId());
    }
    return ids;
}

/// Puts the library cards @p ids on top in the order given, first on top. The library is addressed by position.
void arrangeTop(Server_Player *player, GameEventStorage &ges, const QList<int> &ids)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    if (topIds(deck, ids.size()) == ids) {
        return;
    }
    for (int i = ids.size() - 1; i >= 0; --i) {
        const QList<Server_Card *> &cards = deck->getCards();
        for (int pos = 0; pos < cards.size(); ++pos) {
            if (cards[pos]->getId() == ids[i]) {
                CardToMove move;
                move.set_card_id(pos);
                mutators::moveCard(player, ges, deck, {&move}, deck, 0, 0);
                break;
            }
        }
    }
}

QList<int> idsOf(const Server_CardZone *zone)
{
    QList<int> ids;
    for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
        ids.append(card->getId());
    }
    return ids;
}

/// Puts @p zone into the order @p ids gives (first at position 0), by moving each card in turn, so every client
/// gets the exact moves. The caller has already checked the zone holds exactly those cards. A public zone addresses
/// its cards by id (a hidden one would use the position).
void applyOrder(Server_Player *owner, GameEventStorage &ges, Server_CardZone *zone, const QList<int> &ids)
{
    for (int i = ids.size() - 1; i >= 0; --i) {
        CardToMove move;
        move.set_card_id(ids[i]);
        mutators::moveCard(owner, ges, zone, {&move}, zone, 0, 0);
    }
}

/// The players a link names: its target when it has `ValidTgts$`, else its `Defined$` players (default You).
QString namedPlayers(const rules::ScriptAbility &link, const EffectPlanContext &ctx, QList<Server_Player *> &players)
{
    QString reason;
    if (link.has(QStringLiteral("ValidTgts"))) {
        if (ctx.targetPlayer) {
            players.append(ctx.targetPlayer);
            return {};
        }
        reason = QStringLiteral("%1 needs a player target, and there is none; resolve it by hand").arg(link.api);
    } else {
        players = ctx.definedPlayers
                      ? ctx.definedPlayers(link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed())
                      : QList<Server_Player *>();
        if (!players.isEmpty()) {
            return {};
        }
        reason = QStringLiteral("%1 names no player the server can find; resolve it by hand").arg(link.api);
    }
    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                      QStringLiteral("resolve"));
    return reason;
}

class RearrangeEffect : public PlannedEffect
{
public:
    RearrangeEffect(Server_Player *_caster,
                    Server_Player *_owner,
                    QList<int> _looked,
                    QList<int> _ordered,
                    bool _shuffle,
                    QString _spellName)
        : caster(_caster), owner(_owner), looked(std::move(_looked)), ordered(std::move(_ordered)), shuffle(_shuffle),
          spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *deck = owner->getZones().value(ZoneNames::DECK);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        if (!deck || topIds(deck, looked.size()) != looked) {
            rules::reportGap(QStringLiteral("manual:library-changed"), spellName);
            notice.set_value(0);
            notice.set_reason(
                QStringLiteral("rearranging the top of %1's library was skipped because it changed; do it by hand")
                    .arg(owner->getPlayerName())
                    .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
            return;
        }
        arrangeTop(owner, ges, ordered);
        if (shuffle) {
            Command_Shuffle command;
            command.set_zone_name(ZoneNames::DECK);
            ResponseContainer shuffleRc(0);
            owner->cmdShuffle(command, shuffleRc, ges);
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = owner->getPlayerId();
        step.data.insert(QStringLiteral("looked"), toVariants(looked));
        step.data.insert(QStringLiteral("ordered"), toVariants(ordered));
        step.data.insert(QStringLiteral("shuffled"), shuffle);
        undoSteps.append(step);
        notice.set_value(looked.size());
        notice.set_reason((shuffle ? QStringLiteral("looked at the top %1 card(s) of %2's library and shuffled it")
                                   : QStringLiteral("looked at the top %1 card(s) of %2's library and put them back"))
                              .arg(looked.size())
                              .arg(owner->getPlayerName())
                              .toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Player *caster;
    Server_Player *owner;
    QList<int> looked;
    QList<int> ordered;
    bool shuffle;
    QString spellName;
};

class RevealHandEffect : public PlannedEffect
{
public:
    RevealHandEffect(Server_Player *_caster, Server_Player *_owner, QStringList _names, bool _look, QString _spellName)
        : caster(_caster), owner(_owner), names(std::move(_names)), look(_look), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        // Nothing moves, so there is nothing to undo; the notice is the whole effect.
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::HAND);
        notice.set_value(names.size());
        QString reason;
        if (look) {
            reason = QStringLiteral("looked at %1's hand").arg(owner->getPlayerName());
        } else if (names.isEmpty()) {
            reason = QStringLiteral("%1 revealed a hand with no cards in it").arg(owner->getPlayerName());
        } else {
            reason = QStringLiteral("%1 revealed their hand: %2")
                         .arg(owner->getPlayerName(), names.join(QStringLiteral(", ")));
        }
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Player *caster;
    Server_Player *owner;
    QStringList names;
    bool look;
    QString spellName;
};

class RevealCardsEffect : public PlannedEffect
{
public:
    RevealCardsEffect(Server_Player *_caster, Server_Player *_owner, QList<Server_Card *> _cards, QString _spellName)
        : caster(_caster), owner(_owner), cards(std::move(_cards)), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        // The cards stay where they are, so the notices are the whole effect and there is nothing to undo. One
        // notice per zone: a Defined set may name cards in a hand, a graveyard and a library at once.
        QList<QPair<QString, QStringList>> groups; // zone name -> card names, in the order the cards were found
        for (const Server_Card *card : cards) {
            const QString zone = card && card->getZone() ? card->getZone()->getName() : QString();
            auto group = std::find_if(groups.begin(), groups.end(),
                                      [&zone](const QPair<QString, QStringList> &each) { return each.first == zone; });
            if (group == groups.end()) {
                groups.append({zone, {card ? card->getName() : QString()}});
            } else {
                group->second.append(card ? card->getName() : QString());
            }
        }
        for (const auto &[zone, names] : groups) {
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
            notice.set_card_name(spellName.toStdString());
            notice.set_zone_name(zone.toStdString());
            notice.set_value(names.size());
            notice.set_reason(QStringLiteral("%1 revealed %2: %3")
                                  .arg(owner->getPlayerName(), wherePhrase(zone), names.join(QStringLiteral(", ")))
                                  .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
        }
    }

private:
    /// The cards' zone in words; the hand keeps the wording of the RevealValid reveal.
    static QString wherePhrase(const QString &zone)
    {
        if (zone == QLatin1String(ZoneNames::HAND)) {
            return QStringLiteral("from their hand");
        }
        if (zone == QLatin1String(ZoneNames::GRAVE)) {
            return QStringLiteral("from their graveyard");
        }
        if (zone == QLatin1String(ZoneNames::EXILE)) {
            return QStringLiteral("from exile");
        }
        if (zone == QLatin1String(ZoneNames::DECK)) {
            return QStringLiteral("from their library");
        }
        if (zone == QLatin1String(ZoneNames::STACK)) {
            return QStringLiteral("from the stack");
        }
        if (zone == QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("from the battlefield");
        }
        if (zone == QLatin1String(ZoneNames::COMMAND)) {
            return QStringLiteral("from the command zone");
        }
        return QStringLiteral("from their cards");
    }

    Server_Player *caster;
    Server_Player *owner;
    QList<Server_Card *> cards;
    QString spellName;
};

/// Shows cards to the caster alone (LookAt). Nothing moves, so there is nothing to undo.
class LookEffect : public PlannedEffect
{
public:
    LookEffect(Server_Player *_caster, Server_AbstractPlayer *_owner, QString _zone, QList<Server_Card *> _cards)
        : caster(_caster), owner(_owner), zone(std::move(_zone)), cards(std::move(_cards))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        QList<int> ids;
        for (const Server_Card *card : cards) {
            ids.append(card->getId());
        }
        owner->revealCards(owner->getZones().value(zone), cards, ids, true, caster->getPlayerId(), false, ges);
    }

private:
    Server_Player *caster;
    Server_AbstractPlayer *owner;
    QString zone;
    QList<Server_Card *> cards;
};

/// Puts a zone into a new order (ReorderZone). The order is rechecked when it runs; undo puts the old order back.
class ReorderZoneEffect : public PlannedEffect
{
public:
    ReorderZoneEffect(Server_Player *_owner,
                      QString _zoneName,
                      QList<int> _before,
                      QList<int> _after,
                      bool _random,
                      QString _spellName)
        : owner(_owner), zoneName(std::move(_zoneName)), before(std::move(_before)), after(std::move(_after)),
          random(_random), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = owner->getZones().value(zoneName);
        if (!zone || idsOf(zone) != before) {
            rules::reportGap(QStringLiteral("manual:zone-changed"), spellName);
            return;
        }
        QList<int> final = after;
        if (random) {
            final = before;
            std::shuffle(final.begin(), final.end(), *QRandomGenerator::global());
        }
        if (final == before) {
            return;
        }
        applyOrder(owner, ges, zone, final);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = owner->getPlayerId();
        step.data.insert(QStringLiteral("zoneOrder"), true);
        step.data.insert(QStringLiteral("zoneName"), zoneName);
        step.data.insert(QStringLiteral("before"), toVariants(before));
        step.data.insert(QStringLiteral("after"), toVariants(final));
        undoSteps.append(step);
    }

private:
    Server_Player *owner;
    QString zoneName;
    QList<int> before;
    QList<int> after;
    bool random;
    QString spellName;
};

class RevealLookHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("RearrangeTopOfLibrary"), QStringLiteral("RevealHand"), QStringLiteral("Reveal"),
                QStringLiteral("LookAt"), QStringLiteral("ReorderZone")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("RevealHand")) {
            return planRevealHand(link, ctx, out);
        }
        if (link.api == QLatin1String("Reveal")) {
            return planReveal(link, ctx, out);
        }
        if (link.api == QLatin1String("LookAt")) {
            return planLookAt(link, ctx, out);
        }
        if (link.api == QLatin1String("ReorderZone")) {
            return planReorderZone(link, ctx, out);
        }
        return planRearrange(link, ctx, out);
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (step.data.contains(QStringLiteral("zoneOrder"))) {
            Server_CardZone *zone =
                p ? p->getZones().value(step.data.value(QStringLiteral("zoneName")).toString()) : nullptr;
            if (!zone) {
                return QStringLiteral("the zone that was reordered is no longer in the game");
            }
            const QList<int> after = fromVariants(step.data.value(QStringLiteral("after")));
            // Cards that arrived since (the resolving spell itself moved to the graveyard after the effect) are
            // left out: what was reordered must still be in the recorded order.
            QList<int> kept;
            for (int id : idsOf(zone)) {
                if (after.contains(id)) {
                    kept.append(id);
                }
            }
            if (kept != after) {
                return QStringLiteral("%1's zone has been reordered since").arg(p->getPlayerName());
            }
            return {};
        }
        if (step.data.value(QStringLiteral("shuffled")).toBool()) {
            return QStringLiteral("a shuffle can't be undone: the old order is not kept");
        }
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck) {
            return QStringLiteral("the player whose library was rearranged is no longer in the game");
        }
        const QList<int> ordered = fromVariants(step.data.value(QStringLiteral("ordered")));
        if (topIds(deck, ordered.size()) != ordered) {
            return QStringLiteral("%1's library has been reordered or drawn from since the look")
                .arg(p->getPlayerName());
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p) {
            return;
        }
        if (step.data.contains(QStringLiteral("zoneOrder"))) {
            if (Server_CardZone *zone = p->getZones().value(step.data.value(QStringLiteral("zoneName")).toString())) {
                applyOrder(p, ges, zone, fromVariants(step.data.value(QStringLiteral("before"))));
            }
            return;
        }
        arrangeTop(p, ges, fromVariants(step.data.value(QStringLiteral("looked"))));
    }

private:
    static PromptOption optionFor(const Server_Card *c, int playerId, const QString &zone, int cardId)
    {
        PromptOption o;
        o.key = QStringLiteral("c%1").arg(c->getId());
        o.label = c->getName();
        o.playerId = playerId;
        o.zoneName = zone;
        o.cardId = cardId;
        return o;
    }

    static QString planRearrange(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        // RearrangePlayer$: the player who orders the cards. Only the targeted player is read (Tahngarth's Glare:
        // the opponent looks at your library); their prompt is the one answered instead of the caster's.
        Server_Player *responder = ctx.caster;
        if (link.has(QStringLiteral("RearrangePlayer"))) {
            const rules::PlayerSpec who = rules::PlayerSpec::parse(link.param(QStringLiteral("RearrangePlayer")));
            if (who.kind != rules::PlayerSpec::Kind::TargetedPlayer || !ctx.targetPlayer) {
                return QStringLiteral("someone else rearranging the cards; resolve it by hand");
            }
            responder = ctx.targetPlayer;
        }
        int count = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("NumCards"), ctx, &count) || count < 1) {
            return QStringLiteral(
                "RearrangeTopOfLibrary needs a number of cards the server can read; resolve it by hand");
        }
        if (count > kMaxRearrange) {
            return QStringLiteral("RearrangeTopOfLibrary %1 is more than the server looks at (%2); resolve it by hand")
                .arg(count)
                .arg(kMaxRearrange);
        }
        QList<Server_Player *> players;
        if (const QString why = namedPlayers(link, ctx, players); !why.isEmpty()) {
            return why;
        }
        const bool mayShuffle = isTrue(link, QStringLiteral("MayShuffle"));
        for (Server_Player *p : players) {
            Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
            if (!deck) {
                return QStringLiteral("%1's library is unavailable").arg(p->getPlayerName());
            }
            const int n = qMin(count, int(deck->getCards().size()));
            if (n == 0) {
                continue; // nothing to look at
            }
            const QList<Server_Card *> looked = deck->getCards().mid(0, n);
            QHash<QString, Server_Card *> byKey;
            QList<PromptOption> options;
            QList<int> lookedIds;
            for (int i = 0; i < looked.size(); ++i) {
                lookedIds.append(looked[i]->getId());
                // The option's card id is the card's place in the library: the prompt looks cards up in the hidden
                // library by position. The key is the card's id, which stays valid for the stored answers.
                options.append(optionFor(looked[i], p->getPlayerId(), ZoneNames::DECK, i));
                byKey.insert(options.last().key, looked[i]);
            }
            const QString whose =
                p == ctx.caster ? QStringLiteral("your") : QStringLiteral("%1's").arg(p->getPlayerName());
            PromptSpec spec;
            spec.responderId = responder->getPlayerId();
            spec.options = options;
            if (n >= 2) {
                spec.kind = PromptSpec::OrderCards;
                spec.min = n;
                spec.max = n;
                spec.text = QStringLiteral("Put the top %1 cards of %2 library back in any order (first is on top)")
                                .arg(n)
                                .arg(whose);
            } else {
                spec.kind = PromptSpec::PickCards;
                spec.min = 0;
                spec.max = 0;
                spec.text = QStringLiteral("Look at the top card of %1 library. It stays on top.").arg(whose);
            }
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
            QList<int> ordered = lookedIds;
            if (n >= 2) {
                ordered.clear();
                for (const QString &key : keys) {
                    if (Server_Card *c = byKey.value(key)) {
                        ordered.append(c->getId());
                    }
                }
                if (ordered.size() != n) {
                    return QStringLiteral("the order given doesn't match the cards looked at; resolve it by hand");
                }
            }
            bool shuffle = false;
            if (mayShuffle) {
                PromptSpec confirm;
                confirm.kind = PromptSpec::Confirm;
                confirm.responderId = responder->getPlayerId();
                confirm.text = QStringLiteral("Shuffle %1 library?").arg(whose);
                confirm.options = {{QStringLiteral("yes"), QStringLiteral("Shuffle")},
                                   {QStringLiteral("no"), QStringLiteral("Keep this order")}};
                QStringList answer;
                if (!ctx.ask(confirm, answer)) {
                    return {};
                }
                shuffle = answer.value(0) == QLatin1String("yes");
            }
            out.effects.append(
                std::make_shared<RearrangeEffect>(ctx.caster, p, lookedIds, ordered, shuffle, nameOf(ctx.spell)));
        }
        return {};
    }

    /// @p count of @p candidates at random. Every card gets a random rank that is kept on the spell, so planning again
    /// after a prompt answer picks the same cards instead of drawing anew. The keys are negative: dice rolls count
    /// from 0.
    static QList<Server_Card *>
    pickAtRandom(Server_Card *spell, int playerId, const QList<Server_Card *> &candidates, int count)
    {
        QList<QPair<int, Server_Card *>> ranked;
        for (Server_Card *c : candidates) {
            const int key = -(playerId * kRankKeyStride + c->getId() + 1);
            std::optional<int> rank = spell->getRolledResult(key);
            if (!rank) {
                rank = static_cast<int>(rng->rand(0, kMaxRank));
                spell->setRolledResult(key, *rank);
            }
            ranked.append({*rank, c});
        }
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        QList<Server_Card *> picked;
        for (const auto &entry : ranked.mid(0, count)) {
            picked.append(entry.second);
        }
        return picked;
    }

    static QString planReveal(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        QList<Server_Player *> players;
        if (const QString why = namedPlayers(link, ctx, players); !why.isEmpty()) {
            return why;
        }
        const bool remember = isTrue(link, QStringLiteral("RememberRevealed"));
        if (remember && !ctx.remembered) {
            return QStringLiteral("this effect remembers cards and has nowhere to keep them; resolve it by hand");
        }
        if (link.has(QStringLiteral("RevealDefined"))) {
            return planRevealDefined(link, ctx, out, players, remember);
        }
        if (link.has(QStringLiteral("RevealAllValid"))) {
            return planRevealAllValid(link, ctx, out, players, remember);
        }
        const bool revealAll = isTrue(link, QStringLiteral("RevealAll"));
        const bool anyNumber = isTrue(link, QStringLiteral("AnyNumber"));
        const bool optional = isTrue(link, QStringLiteral("Optional"));
        const bool random = isTrue(link, QStringLiteral("Random"));
        int amount = 1;
        if (!revealAll && !anyNumber &&
            (!effectsupport::amountOf(link, QStringLiteral("NumCards"), ctx, &amount, QStringLiteral("1")) ||
             amount < 0)) {
            return QStringLiteral("Reveal needs a number of cards the server can read; resolve it by hand");
        }
        const bool anyCard = !link.has(QStringLiteral("RevealValid"));
        const rules::ValidSelector selector = rules::ValidSelector::parse(link.param(QStringLiteral("RevealValid")));
        if (remember) {
            ctx.remembered->produced = true; // even a reveal of nothing: Remembered$Amount is then 0
        }
        // CR 118.3: an unless-cost payment link (PayerIsYou$) judges "you" in RevealValid$ against the payer.
        const bool payerIsYou = link.param(QStringLiteral("PayerIsYou")).trimmed() == QLatin1String("True");
        for (Server_Player *p : players) {
            Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
            if (!hand) {
                return QStringLiteral("%1's hand is unavailable").arg(p->getPlayerName());
            }
            const bool yours = payerIsYou || p == ctx.caster;
            QList<Server_Card *> candidates;
            for (Server_Card *c : hand->getCards()) {
                const rules::Match m =
                    anyCard ? rules::Match::Yes
                            : selector.matches(serverrules::factsOf(*ctx.library, c, yours, c == ctx.sourcePermanent));
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether a card in %1's hand is %2; resolve it by hand")
                        .arg(p->getPlayerName(), link.param(QStringLiteral("RevealValid")));
                }
                if (m == rules::Match::Yes) {
                    candidates.append(c);
                }
            }
            if (candidates.isEmpty()) {
                continue; // no valid card in hand: nothing is revealed
            }
            const int most = revealAll || anyNumber ? int(candidates.size()) : qMin(amount, int(candidates.size()));
            if (most <= 0) {
                continue;
            }
            QList<Server_Card *> chosen = candidates;
            const bool free = !revealAll && (anyNumber || optional || most < candidates.size());
            if (random) {
                chosen = pickAtRandom(ctx.spell, p->getPlayerId(), candidates, most);
            } else if (free) {
                PromptSpec spec;
                spec.kind = PromptSpec::PickCards;
                spec.responderId = p->getPlayerId();
                spec.min = (anyNumber || optional) ? 0 : most;
                spec.max = most;
                spec.text = anyNumber ? QStringLiteral("Reveal any number of cards from your hand")
                                      : QStringLiteral("Reveal %1 card(s) from your hand").arg(most);
                for (const Server_Card *c : candidates) {
                    spec.options.append(optionFor(c, p->getPlayerId(), ZoneNames::HAND, c->getId()));
                }
                QStringList keys;
                if (!ctx.ask(spec, keys)) {
                    return {};
                }
                chosen.clear();
                for (const QString &key : keys) {
                    for (Server_Card *c : candidates) {
                        if (c->getId() == key.mid(1).toInt() && !chosen.contains(c)) {
                            chosen.append(c);
                        }
                    }
                }
            }
            if (chosen.isEmpty()) {
                continue;
            }
            if (remember) {
                for (Server_Card *c : chosen) {
                    if (!ctx.remembered->cards.contains(c)) {
                        ctx.remembered->cards.append(c);
                    }
                }
            }
            out.effects.append(std::make_shared<RevealCardsEffect>(ctx.caster, p, chosen, nameOf(ctx.spell)));
        }
        return {};
    }
    /// The cards a `RevealDefined$` set names, wherever they are: the shared Defined reader with no expected zone.
    static QString planRevealDefined(const rules::ScriptAbility &link,
                                     const EffectPlanContext &ctx,
                                     EffectPlan &out,
                                     const QList<Server_Player *> &players,
                                     bool remember)
    {
        QList<EffectTarget> named;
        const rules::DefinedSpec defined = rules::DefinedSpec::parse(link.param(QStringLiteral("RevealDefined")));
        if (const QString why = definedresolver::resolveCardsAnywhere(defined, ctx, named); !why.isEmpty()) {
            return why;
        }
        if (remember) {
            ctx.remembered->produced = true; // even a reveal of nothing: Remembered$Amount is then 0
            for (const EffectTarget &each : named) {
                if (each.card && !ctx.remembered->cards.contains(each.card)) {
                    ctx.remembered->cards.append(each.card);
                }
            }
        }
        if (named.isEmpty()) {
            return {};
        }
        QList<Server_Card *> cards;
        for (const EffectTarget &each : named) {
            cards.append(each.card);
        }
        for (Server_Player *p : players) {
            out.effects.append(std::make_shared<RevealCardsEffect>(ctx.caster, p, cards, nameOf(ctx.spell)));
        }
        return {};
    }

    /// Every card of the named player matching `RevealAllValid$`, from the hand, graveyard, exile or library. Like
    /// Forge, the selector sees the targeted player on the hand cards only (`TargetedPlayerCtrl` / `Own`), so a
    /// hand-centric selector never matches a library card; a zone test (`inZoneGraveyard`) matches where it says.
    static QString planRevealAllValid(const rules::ScriptAbility &link,
                                      const EffectPlanContext &ctx,
                                      EffectPlan &out,
                                      const QList<Server_Player *> &players,
                                      bool remember)
    {
        const QString valid = link.param(QStringLiteral("RevealAllValid")).trimmed();
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        if (!selector.isSupported() || !ctx.library) {
            return QStringLiteral("can't tell which cards are %1; resolve it by hand").arg(valid);
        }
        if (remember) {
            ctx.remembered->produced = true; // even a reveal of nothing: Remembered$Amount is then 0
        }
        for (Server_Player *p : players) {
            QList<Server_Card *> found;
            for (const char *zoneName : {ZoneNames::HAND, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::DECK}) {
                Server_CardZone *zone = p->getZones().value(zoneName);
                for (Server_Card *c : zone ? zone->getCards() : QList<Server_Card *>()) {
                    rules::CardFacts facts = serverrules::factsOf(
                        *ctx.library, c, p == ctx.caster, ctx.sourcePermanent && c == ctx.sourcePermanent,
                        ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == c);
                    const bool inHand = zoneName == QLatin1String(ZoneNames::HAND);
                    facts.offBattlefield = true;
                    facts.ownerKnown = true;
                    facts.youOwn = p == ctx.caster;
                    facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
                    facts.controlledByTarget = inHand && p == ctx.targetPlayer;
                    facts.ownedByTargetKnown = ctx.targetPlayer != nullptr;
                    facts.ownedByTarget = inHand && p == ctx.targetPlayer;
                    if (ctx.remembered) {
                        facts.rememberedKnown = ctx.remembered->produced;
                        facts.isRemembered = ctx.remembered->cards.contains(c);
                    }
                    const rules::Match m = selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(c), valid);
                    }
                    if (m == rules::Match::Yes) {
                        found.append(c);
                    }
                }
            }
            if (found.isEmpty()) {
                continue;
            }
            if (remember) {
                for (Server_Card *c : found) {
                    if (!ctx.remembered->cards.contains(c)) {
                        ctx.remembered->cards.append(c);
                    }
                }
            }
            out.effects.append(std::make_shared<RevealCardsEffect>(ctx.caster, p, found, nameOf(ctx.spell)));
        }
        return {};
    }

    static QString planRevealHand(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        QList<Server_Player *> players;
        if (const QString why = namedPlayers(link, ctx, players); !why.isEmpty()) {
            return why;
        }
        const bool look = isTrue(link, QStringLiteral("Look"));
        const bool remember = isTrue(link, QStringLiteral("RememberRevealed"));
        const bool imprint = isTrue(link, QStringLiteral("ImprintRevealed"));
        if ((remember || imprint) && !ctx.remembered) {
            return QStringLiteral("this effect remembers cards and has nowhere to keep them; resolve it by hand");
        }
        QList<Server_Card *> imprinted;
        // `Optional$ True` is the resolver's own "do you want to" confirm before this link runs.
        const bool rememberPlayers =
            isTrue(link, QStringLiteral("RememberRevealedPlayer")) || isTrue(link, QStringLiteral("RememberTargets"));
        if (rememberPlayers && !ctx.remembered) {
            return QStringLiteral("this effect remembers players and has nowhere to keep them; resolve it by hand");
        }
        if (rememberPlayers) {
            ctx.remembered->playersProduced = true; // even when nobody reveals
        }
        for (Server_Player *p : players) {
            Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
            if (!hand) {
                return QStringLiteral("%1's hand is unavailable").arg(p->getPlayerName());
            }
            if (rememberPlayers && !ctx.remembered->players.contains(p)) {
                ctx.remembered->players.append(p);
            }
            const QList<Server_Card *> cards = hand->getCards();
            if (ctx.remembered) {
                // The hand was shown, so a later count of this player's hand may look inside it.
                ctx.remembered->revealedHands.insert(p, cards);
            }
            QStringList names;
            for (const Server_Card *c : cards) {
                names.append(c->getName());
            }
            if (look && !cards.isEmpty()) {
                PromptSpec spec;
                spec.kind = PromptSpec::PickCards;
                spec.responderId = ctx.caster->getPlayerId();
                spec.min = 0;
                spec.max = 0;
                spec.text = QStringLiteral("Look at %1's hand. Nothing is moved.").arg(p->getPlayerName());
                for (const Server_Card *c : cards) {
                    spec.options.append(optionFor(c, p->getPlayerId(), ZoneNames::HAND, c->getId()));
                }
                QStringList keys;
                if (!ctx.ask(spec, keys)) {
                    return {};
                }
            }
            if (remember) {
                for (Server_Card *c : cards) {
                    ctx.remembered->cards.append(c);
                }
                ctx.remembered->produced = true;
            }
            if (imprint) {
                // CHOSEN-STATE: the revealed hand cards stay readable as `Imprinted` (on the source permanent, or in
                // this resolve's memory when the source is a spell).
                for (Server_Card *c : cards) {
                    if (!ctx.remembered->imprinted.contains(c)) {
                        ctx.remembered->imprinted.append(c);
                    }
                    if (!imprinted.contains(c)) {
                        imprinted.append(c);
                    }
                }
            }
            out.effects.append(std::make_shared<RevealHandEffect>(ctx.caster, p, names, look, nameOf(ctx.spell)));
        }
        if (!imprinted.isEmpty() && ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
            ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, imprinted));
        }
        return {};
    }

    /// LookAt: the target card or the Defined$ set is shown to the caster alone. Nothing moves.
    static QString planLookAt(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (!ctx.caster) {
            return QStringLiteral("nobody is looking at the cards; resolve it by hand");
        }
        QList<EffectTarget> named;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targetCard) {
                return QStringLiteral("LookAt needs a card target, and there is none; resolve it by hand");
            }
            EffectTarget each;
            each.card = ctx.targetCard;
            each.controller = ctx.targetController;
            named.append(each);
        } else {
            const rules::DefinedSpec defined =
                rules::DefinedSpec::parse(link.param(QStringLiteral("Defined"), QStringLiteral("You")));
            if (defined.kind == rules::DefinedSpec::Remembered && (!ctx.remembered || !ctx.remembered->produced)) {
                return {}; // nothing was remembered: there is nothing to look at
            }
            if (const QString why = definedresolver::resolveCardsAnywhere(defined, ctx, named); !why.isEmpty()) {
                return why;
            }
        }
        // One reveal per zone: revealCards takes the zone its cards are in.
        QMap<QString, QPair<Server_AbstractPlayer *, QString>> groupZone; // key -> (owner, zone name)
        QMap<QString, QList<Server_Card *>> groupCards;
        for (const EffectTarget &each : named) {
            Server_Card *card = each.card;
            Server_CardZone *zone = card ? card->getZone() : nullptr;
            Server_AbstractPlayer *owner = zone ? zone->getPlayer() : each.controller;
            if (!card || !zone || !owner) {
                continue;
            }
            const QString key = QStringLiteral("%1/%2").arg(owner->getPlayerId()).arg(zone->getName());
            groupZone.insert(key, {owner, zone->getName()});
            groupCards[key].append(card);
        }
        for (auto it = groupCards.cbegin(); it != groupCards.cend(); ++it) {
            const auto &[owner, zoneName] = groupZone.value(it.key());
            out.effects.append(std::make_shared<LookEffect>(ctx.caster, owner, zoneName, it.value()));
        }
        return {};
    }

    /// ReorderZone: the caster's graveyard is put in the order they choose, or shuffled when Random$ True.
    static QString planReorderZone(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (!ctx.caster) {
            return QStringLiteral("nobody is reordering the zone; resolve it by hand");
        }
        const QString zoneWord = link.param(QStringLiteral("Zone")).trimmed();
        // The support check reads only the graveyard; the Forge word names the server's zone "grave".
        const QString zoneName =
            zoneWord == QLatin1String("Graveyard") ? QString::fromLatin1(ZoneNames::GRAVE) : QString();
        Server_CardZone *zone = zoneName.isEmpty() ? nullptr : ctx.caster->getZones().value(zoneName);
        if (!zone) {
            return QStringLiteral("%1 is not a zone of %2").arg(zoneWord, ctx.caster->getPlayerName());
        }
        const QList<int> before = idsOf(zone);
        if (before.size() < 2) {
            return {};
        }
        const bool random = isTrue(link, QStringLiteral("Random"));
        QList<int> after = before;
        if (!random) {
            QHash<QString, int> byKey;
            PromptSpec spec;
            spec.kind = PromptSpec::OrderCards;
            spec.responderId = ctx.caster->getPlayerId();
            spec.min = before.size();
            spec.max = before.size();
            spec.text =
                QStringLiteral("Put the cards of your %1 in any order (first is on top)").arg(zoneName.toLower());
            for (Server_Card *card : zone->getCards()) {
                const PromptOption option = optionFor(card, ctx.caster->getPlayerId(), zoneName, card->getId());
                spec.options.append(option);
                byKey.insert(option.key, card->getId());
            }
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
            after.clear();
            for (const QString &key : keys) {
                after.append(byKey.value(key));
            }
            if (after.size() != before.size()) {
                return QStringLiteral("the order given doesn't match the cards in the zone; resolve it by hand");
            }
        }
        out.effects.append(
            std::make_shared<ReorderZoneEffect>(ctx.caster, zoneName, before, after, random, nameOf(ctx.spell)));
        return {};
    }
};

} // namespace

namespace effecthandlers
{

std::shared_ptr<const EffectHandler> makeRevealLookHandler()
{
    return std::make_shared<RevealLookHandler>();
}

} // namespace effecthandlers
