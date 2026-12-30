// Mana (SP$ Mana / DB$ Mana): the resolve side. The support side is libcockatrice/rules/effects/mana.cpp. The
// receiver's pool gets the mana; mana with a RestrictValid$ also becomes lots in the receiver's restricted-mana ledger
// (as ManaTapper does for a mana ability), and undo takes both back while the mana is still unspent.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mana.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QVariantMap>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/mana_provenance.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;

Q_DECLARE_METATYPE(ManaRecord) // ActivateAbility: a forced mana tap rides in its undo step

namespace
{

const QString kFamily = QStringLiteral("Mana");

void addToPool(Server_Player *player, int counterId, int delta, GameEventStorage &ges)
{
    Server_Counter *counter = player->getCounters().value(counterId, nullptr);
    if (counter && counter->incrementCount(delta)) {
        Event_SetCounter event;
        event.set_counter_id(counterId);
        event.set_value(counter->getCount());
        ges.enqueueGameEvent(event, player->getPlayerId());
    }
}

QVariantMap lotToVariant(const rules::ManaLot &lot)
{
    QVariantMap map;
    map.insert(QStringLiteral("type"), lot.type);
    map.insert(QStringLiteral("count"), lot.count);
    map.insert(QStringLiteral("restriction"), lot.restriction.text());
    map.insert(QStringLiteral("sourceName"), lot.sourceName);
    map.insert(QStringLiteral("chosenType"), lot.chosenType);
    map.insert(QStringLiteral("chosenColor"), lot.chosenColor);
    return map;
}

QList<rules::ManaLot> lotsOf(const ResolveUndoStep &step)
{
    QList<rules::ManaLot> lots;
    for (const QVariant &entry : step.data.value(QStringLiteral("lots")).toList()) {
        const QVariantMap map = entry.toMap();
        rules::ManaLot lot;
        lot.type = map.value(QStringLiteral("type")).toInt();
        lot.count = map.value(QStringLiteral("count")).toInt();
        lot.restriction = rules::ManaRestriction::parse(map.value(QStringLiteral("restriction")).toString());
        lot.sourceName = map.value(QStringLiteral("sourceName")).toString();
        lot.chosenType = map.value(QStringLiteral("chosenType")).toString();
        lot.chosenColor = map.value(QStringLiteral("chosenColor")).toString();
        lots.append(lot);
    }
    return lots;
}

QVariantMap provToVariant(const rules::ProvenanceLot &lot)
{
    QVariantMap map;
    map.insert(QStringLiteral("type"), lot.type);
    map.insert(QStringLiteral("count"), lot.count);
    map.insert(QStringLiteral("facts"), lot.facts);
    map.insert(QStringLiteral("sourceId"), lot.sourceId);
    map.insert(QStringLiteral("sourceZoneChanges"), lot.sourceZoneChanges);
    map.insert(QStringLiteral("keywords"), lot.keywords);
    map.insert(QStringLiteral("keywordValid"), lot.keywordValid);
    map.insert(QStringLiteral("keywordPermanent"), lot.keywordPermanent);
    return map;
}

QList<rules::ProvenanceLot> provLotsOf(const ResolveUndoStep &step)
{
    QList<rules::ProvenanceLot> lots;
    for (const QVariant &entry : step.data.value(QStringLiteral("provLots")).toList()) {
        const QVariantMap map = entry.toMap();
        rules::ProvenanceLot lot;
        lot.type = map.value(QStringLiteral("type")).toInt();
        lot.count = map.value(QStringLiteral("count")).toInt();
        lot.facts = map.value(QStringLiteral("facts")).toInt();
        lot.sourceId = map.value(QStringLiteral("sourceId")).toInt();
        lot.sourceZoneChanges = map.value(QStringLiteral("sourceZoneChanges")).toInt();
        lot.keywords = map.value(QStringLiteral("keywords")).toStringList();
        lot.keywordValid = map.value(QStringLiteral("keywordValid")).toString();
        lot.keywordPermanent = map.value(QStringLiteral("keywordPermanent")).toBool();
        lots.append(lot);
    }
    return lots;
}

struct KeywordRider
{
    QStringList keywords;
    QString valid;
    bool permanent = false;
    int sourceFacts = 0;
    int sourceId = -1;
    int sourceZoneChanges = 0;
};

class AddManaEffect : public PlannedEffect
{
public:
    AddManaEffect(Server_Player *_player,
                  QString _letters,
                  QString _restrictedBy = QString(),
                  QString _restriction = QString(),
                  QString _chosenType = QString(),
                  QString _chosenColor = QString(),
                  Server_Card *_chooser = nullptr,
                  int _chosenAmount = 0,
                  std::function<std::optional<int>(const QString &)> _deferredAmount = {},
                  KeywordRider _keywordRider = {},
                  Server_Game *_game = nullptr,
                  Server_Card *_source = nullptr)
        : player(_player), letters(std::move(_letters)), restrictedBy(std::move(_restrictedBy)),
          restriction(std::move(_restriction)), chosenType(std::move(_chosenType)),
          chosenColor(std::move(_chosenColor)), chooser(_chooser), chosenAmount(_chosenAmount),
          deferredAmount(std::move(_deferredAmount)), keywordRider(std::move(_keywordRider)), game(_game),
          source(_source)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (chooser) {
            // MANA-CHOSEN: `Produced$ Chosen`, read as the mana is added (a ChooseColor link ahead of this one has run
            // by now). One colour only; nothing chosen, or several, adds nothing and says so.
            static const QHash<QString, QChar> byName = {
                {"White", 'W'}, {"Blue", 'U'}, {"Black", 'B'}, {"Red", 'R'}, {"Green", 'G'}};
            const QString stored = chooser->getChosenColor().trimmed();
            const QString name = stored.left(1).toUpper() + stored.mid(1).toLower();
            const QChar letter = byName.value(name, QChar());
            if (letter.isNull()) {
                if (chosenAmount > 0) {
                    rules::reportGap(QStringLiteral("manual:mana-chosen"), stored);
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                    notice.set_card_name(effecthandlers::nameOf(chooser).toStdString());
                    notice.set_value(1);
                    notice.set_reason(QStringLiteral("no single colour is chosen, so no mana was added; add it by hand")
                                          .toStdString());
                    ges.enqueueGameEvent(notice, player->getPlayerId());
                }
                return;
            }
            if (deferredAmount) {
                // `Amount$` of `Count$Devotion.Chosen`: counted for the colour just read, on the board as planned.
                const std::optional<int> counted = deferredAmount(QString(letter));
                if (!counted) {
                    rules::reportGap(QStringLiteral("manual:mana-chosen-amount"), stored);
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                    notice.set_card_name(effecthandlers::nameOf(chooser).toStdString());
                    notice.set_value(1);
                    notice.set_reason(
                        QStringLiteral("how much mana to add can't be counted; add it by hand").toStdString());
                    ges.enqueueGameEvent(notice, player->getPlayerId());
                    return;
                }
                chosenAmount = *counted;
            }
            letters = QString(chosenAmount, letter);
            if (!restrictedBy.isNull()) {
                chosenColor = stored;
            }
        }
        QMap<int, int> deltas;
        for (const QChar letter : letters) {
            const int id = ManaTapper::counterIdFor(player, letter);
            if (id >= 0) {
                deltas[id] += 1;
            }
        }
        if (deltas.isEmpty()) {
            return;
        }
        // The lots the receiver gets, made now: the source may leave or change before the mana is spent.
        QVariantList lotList;
        QList<rules::ManaLot> lots;
        if (!restrictedBy.isNull()) {
            for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
                rules::ManaLot lot;
                lot.type = i;
                lot.count = static_cast<int>(letters.count(rules::ManaPool::letter(i)));
                lot.restriction = rules::ManaRestriction::parse(restriction);
                lot.sourceName = restrictedBy;
                lot.chosenType = chosenType;
                lot.chosenColor = chosenColor;
                if (lot.count > 0 && deltas.contains(ManaTapper::counterIdFor(player, rules::ManaPool::letter(i)))) {
                    lots.append(lot);
                    lotList << lotToVariant(lot);
                }
            }
        }
        QVariantList provLotList;
        QList<rules::ProvenanceLot> provLots;
        if (!keywordRider.keywords.isEmpty()) {
            for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
                rules::ProvenanceLot lot;
                lot.type = i;
                lot.count = static_cast<int>(letters.count(rules::ManaPool::letter(i)));
                lot.facts = keywordRider.sourceFacts;
                lot.sourceId = keywordRider.sourceId;
                lot.sourceZoneChanges = keywordRider.sourceZoneChanges;
                lot.keywords = keywordRider.keywords;
                lot.keywordValid = keywordRider.valid;
                lot.keywordPermanent = keywordRider.permanent;
                if (lot.count > 0 && deltas.contains(ManaTapper::counterIdFor(player, rules::ManaPool::letter(i)))) {
                    provLots.append(lot);
                    provLotList << provToVariant(lot);
                }
            }
        }
        if (!lots.isEmpty() || !provLots.isEmpty()) {
            player->syncRestrictedMana(); // before the counters rise: lots a hook-less change left must not revive
        }
        QVariantList flat;
        for (auto it = deltas.cbegin(); it != deltas.cend(); ++it) {
            addToPool(player, it.key(), it.value(), ges);
            flat << it.key() << it.value();
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("pool"), flat);
        if (!lotList.isEmpty()) {
            step.data.insert(QStringLiteral("lots"), lotList);
        }
        if (!provLotList.isEmpty()) {
            step.data.insert(QStringLiteral("provLots"), provLotList);
        }
        undoSteps.append(step);
        // A permanent's non-mana ability added the mana (CR 605.1a): note ManaAdded with the ability marked non-mana.
        if (game && source && source->getZone() && source->getZone()->getName() == ZoneNames::TABLE) {
            game->noteTappedForMana(source, player->getPlayerId(), letters, true);
        }
        for (const rules::ManaLot &lot : lots) {
            player->restrictedMana().add(lot);
        }
        for (const rules::ProvenanceLot &lot : provLots) {
            player->restrictedMana().addProvenance(lot);
        }
        // Only a restriction the server can't read is left to the players; a readable one is enforced by the ledger.
        if (!restrictedBy.isNull() && !rules::ManaRestriction::parse(restriction).isReadable()) {
            // The gap detail is the raw restriction; none for a face-down source, so nothing of its face shows.
            rules::reportGap(QStringLiteral("manual:mana-restriction"), restriction);
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            notice.set_card_name(restrictedBy.isEmpty() ? std::string("Mana") : restrictedBy.toStdString());
            notice.set_value(1);
            const QString spendOnly =
                restriction.isEmpty() ? QStringLiteral("as the card says")
                                      : QStringLiteral("on ") + rules::ManaRestriction::parse(restriction).describe();
            notice.set_reason(
                QStringLiteral("the mana was added; spend it only %1 (the server does not check this yet)")
                    .arg(spendOnly)
                    .toStdString());
            ges.enqueueGameEvent(notice, player->getPlayerId());
        }
    }

private:
    Server_Player *player;
    QString letters;
    QString restrictedBy; ///< null: unrestricted mana; otherwise the source's name for the restriction notice
    QString restriction;  ///< the raw `RestrictValid$`; empty when the source is face down
    QString chosenType, chosenColor; ///< the source's choices, copied when the effect runs
    Server_Card *chooser = nullptr;  ///< `Produced$ Chosen`: the permanent whose chosen colour is the mana's colour
    int chosenAmount = 0;
    std::function<std::optional<int>(const QString &)> deferredAmount; ///< counts for the colour read at execute
    KeywordRider keywordRider;                                         ///< MANA-ADDKEYWORDS rider carried in the pool
    Server_Game *game = nullptr;                                       ///< where a ManaAdded event is noted
    Server_Card *source = nullptr; ///< the permanent whose non-mana ability resolves
};

class DrainManaEffect : public PlannedEffect
{
public:
    /// @p _gainer: `DrainMana$ True` -- who adds the mana the player loses (null: nobody does).
    explicit DrainManaEffect(Server_Player *_player, Server_Player *_gainer = nullptr)
        : player(_player), gainer(_gainer)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (gainer == player) {
            return; // the player loses their mana and adds it right back: the pool is unchanged
        }
        // Every pool counter goes to zero, one event per counter; undo puts the exact amounts back.
        QVariantList pool;
        QList<QPair<int, int>> lost; ///< pool type index, amount: what `DrainMana$ True` hands to the gainer
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            const int counterId = ManaTapper::counterIdFor(player, rules::ManaPool::letter(i));
            Server_Counter *counter = player->getCounters().value(counterId, nullptr);
            if (!counter || counter->getCount() <= 0) {
                continue;
            }
            const int amount = counter->getCount();
            addToPool(player, counterId, -amount, ges);
            pool << counterId << -amount;
            lost.append({i, amount});
        }
        QVariantList lotList;
        for (const rules::ManaLot &lot : player->restrictedMana().lots()) {
            lotList << lotToVariant(lot);
        }
        player->restrictedMana().clear();
        // Persistent mana records which part of the pool survives the step: none of it does after this drain, and
        // undo restores the record together with the counters.
        QVariantList persistent;
        const rules::ManaPool keptPersistent = player->getPersistentMana();
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            if (keptPersistent.at(i) > 0) {
                persistent << i << keptPersistent.at(i);
            }
        }
        QVariantList combat;
        const rules::ManaPool keptCombat = player->getCombatMana();
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            if (keptCombat.at(i) > 0) {
                combat << i << keptCombat.at(i);
            }
        }
        player->clearPersistentMana();
        if (pool.isEmpty() && lotList.isEmpty() && persistent.isEmpty()) {
            return;
        }
        const QVariantList drainedLots = lotList;
        const QVariantList drainedPool = pool;
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("drain"), true);
        step.data.insert(QStringLiteral("pool"), pool);
        if (!lotList.isEmpty()) {
            step.data.insert(QStringLiteral("lots"), lotList);
        }
        if (!persistent.isEmpty()) {
            step.data.insert(QStringLiteral("persistent"), persistent);
        }
        if (!combat.isEmpty()) {
            step.data.insert(QStringLiteral("combat"), combat);
        }
        undoSteps.append(step);
        if (!gainer || drainedPool.isEmpty()) {
            return;
        }
        // `DrainMana$ True`: the caster adds what was lost (the counters, and the restricted lots that were among
        // them; mana that was only kept for a step or the combat is gone). The undo step is the one a Mana link
        // records, so undo takes it back out before the drained player's pool is restored.
        QVariantList gained;
        if (!drainedLots.isEmpty()) {
            gainer->syncRestrictedMana(); // before the counters rise: lots a hook-less change left must not revive
        }
        for (const auto &[type, amount] : lost) {
            const int counterId = ManaTapper::counterIdFor(gainer, rules::ManaPool::letter(type));
            if (counterId < 0) {
                continue;
            }
            addToPool(gainer, counterId, amount, ges);
            gained << counterId << amount;
        }
        if (gained.isEmpty()) {
            return;
        }
        ResolveUndoStep gain;
        gain.kind = ResolveUndoStep::Handler;
        gain.handler = kFamily;
        gain.playerId = gainer->getPlayerId();
        gain.data.insert(QStringLiteral("pool"), gained);
        if (!drainedLots.isEmpty()) {
            gain.data.insert(QStringLiteral("lots"), drainedLots);
            for (const rules::ManaLot &lot : lotsOf(step)) {
                gainer->restrictedMana().add(lot);
            }
        }
        undoSteps.append(gain);
    }

private:
    Server_Player *player;
    Server_Player *gainer;
};

/// ActivateAbility (`Type$ Land | ManaAbility$ True`): the player taps each land they control for mana, as the
/// ManaTapper does for a mana ability, and each tap's record rides in its undo step.
class ActivateManaAbilitiesEffect : public PlannedEffect
{
public:
    ActivateManaAbilitiesEffect(Server_Game *_game,
                                Server_Player *_player,
                                const rules::CardScriptLibrary *_library,
                                QList<int> _cardIds)
        : game(_game), player(_player), library(_library), cardIds(std::move(_cardIds))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            return;
        }
        const ManaTapper tapper(game, player, *library);
        for (const int id : cardIds) {
            Server_Card *card = table->getCard(id);
            if (!card) {
                continue;
            }
            ManaTapResult result = tapper.tap(card, -1, {}, ges);
            if (result.status != ManaTapResult::Done) {
                continue;
            }
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Handler;
            step.handler = kFamily;
            step.playerId = player->getPlayerId();
            step.cardId = id;
            step.data.insert(QStringLiteral("tap"), QVariant::fromValue(result.record));
            undoSteps.append(step);
        }
    }

private:
    Server_Game *game;
    Server_Player *player;
    const rules::CardScriptLibrary *library;
    QList<int> cardIds;
};

class ManaHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Mana"), QStringLiteral("ManaReflected"), QStringLiteral("DrainMana"),
                QStringLiteral("ActivateAbility")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ManaReflected")) {
            // t8-1060: `Valid$ Defined.Imprinted` (Omnath, Locus of All): the colours of the cards this resolve (or the
            // source permanent) imprinted, offered as `Produced$ Combo <colours>`. No coloured card: no mana.
            if (!ctx.library) {
                return QStringLiteral("the imprinted colours can't be read here; add the mana by hand");
            }
            QList<Server_Card *> cards = ctx.remembered ? ctx.remembered->imprinted : QList<Server_Card *>();
            if (ctx.sourcePermanent) {
                for (Server_Card *card : ctx.sourcePermanent->getImprintedCards()) {
                    if (!cards.contains(card)) {
                        cards.append(card);
                    }
                }
            }
            QString colours;
            for (const Server_Card *card : cards) {
                if (!card || card->getFaceDown()) {
                    continue;
                }
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
                if (!facts.colorsKnown) {
                    return QStringLiteral("the colours of the imprinted card can't be read; add the mana by hand");
                }
                for (const auto &c : {std::pair<const char *, QChar>{"White", 'W'},
                                      {"Blue", 'U'},
                                      {"Black", 'B'},
                                      {"Red", 'R'},
                                      {"Green", 'G'}}) {
                    if (facts.colors.contains(QString::fromLatin1(c.first)) && !colours.contains(c.second)) {
                        colours.append(c.second);
                    }
                }
            }
            if (colours.isEmpty()) {
                return {};
            }
            QString ordered;
            for (const QChar c : QStringLiteral("WUBRG")) {
                if (colours.contains(c)) {
                    ordered.append(c);
                }
            }
            rules::ScriptAbility mana;
            mana.kind = link.kind;
            mana.api = QStringLiteral("Mana");
            mana.params = {
                {QStringLiteral("Produced"),
                 QStringLiteral("Combo ") + ordered.split(QString(), Qt::SkipEmptyParts).join(QLatin1Char(' '))},
                {QStringLiteral("Amount"), link.param(QStringLiteral("Amount"), QStringLiteral("1"))}};
            for (const char *key : {"Defined", "RestrictValid"}) {
                if (link.has(QString::fromLatin1(key))) {
                    mana.params.append({QString::fromLatin1(key), link.param(QString::fromLatin1(key))});
                }
            }
            return plan(mana, ctx, out);
        }
        if (link.api == QLatin1String("ActivateAbility")) {
            if (link.param(QStringLiteral("Type")).trimmed() != QLatin1String("Land") ||
                link.param(QStringLiteral("ManaAbility")).trimmed() != QLatin1String("True")) {
                return QStringLiteral("only a land's mana ability can be activated here; do it by hand");
            }
            if (!ctx.game || !ctx.library) {
                return QStringLiteral("the lands can't be tapped here; do it by hand");
            }
            QList<Server_Player *> who;
            if (ctx.targeted && !link.has(QStringLiteral("Defined"))) {
                if (!ctx.targetPlayer || ctx.targets.size() > 1) {
                    return QStringLiteral("ActivateAbility needs exactly one target player; do it by hand");
                }
                who.append(ctx.targetPlayer);
            } else {
                if (!ctx.definedPlayers) {
                    return QStringLiteral("who activates this can't be worked out here; do it by hand");
                }
                who = ctx.definedPlayers(link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed());
            }
            for (Server_Player *activator : who) {
                const ManaTapper tapper(ctx.game, activator, *ctx.library);
                QList<int> ids;
                for (Server_Card *card : serverrules::permanentsOf(activator)) {
                    if (card->getTapped() || card->getFaceDown()) {
                        continue;
                    }
                    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
                    if (!facts.typesKnown || !facts.types.contains(QStringLiteral("Land"))) {
                        continue;
                    }
                    // A land the player would have to choose a colour for (or one the server can't tap) is left to
                    // the players; one with no usable mana ability is simply not activated.
                    const ManaTapResult checked = tapper.checkAny(card, {});
                    if (checked.status == ManaTapResult::NeedsChoice ||
                        (checked.unsupported && checked.status != ManaTapResult::Done)) {
                        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:activate"), card->getName(), {},
                                               QStringLiteral("ActivateAbility"), checked.reason,
                                               QStringLiteral("mana"));
                        return QStringLiteral("%1 needs a choice of mana; activate the mana abilities by hand")
                            .arg(card->getName());
                    }
                    if (checked.status == ManaTapResult::Done) {
                        ids.append(card->getId());
                    }
                }
                out.effects.append(
                    std::make_shared<ActivateManaAbilitiesEffect>(ctx.game, activator, ctx.library, ids));
            }
            return {};
        }
        if (link.api == QLatin1String("DrainMana")) {
            // DrainMana: the named players lose their whole pool, counters and restricted lots alike. With
            // `DrainMana$ True` the caster adds the mana they lost.
            Server_Player *gainer =
                link.param(QStringLiteral("DrainMana")).trimmed() == QLatin1String("True") ? ctx.caster : nullptr;
            const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
            if (!ctx.definedPlayers) {
                return QStringLiteral("who loses this mana can't be worked out here; resolve it by hand");
            }
            for (Server_Player *loser : ctx.definedPlayers(defined)) {
                out.effects.append(std::make_shared<DrainManaEffect>(loser, gainer));
            }
            return {};
        }
        if (ctx.targeted && (!ctx.targetPlayer || ctx.targets.size() > 1)) {
            return QStringLiteral("Mana needs exactly one target player; add the mana by hand");
        }
        const bool receiverIsTarget =
            ctx.targeted && (!link.has(QStringLiteral("Defined")) ||
                             link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted"));
        const QString produced = link.param(QStringLiteral("Produced")).trimmed();
        const QStringList tokens = produced.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        int amount = 1;
        std::function<std::optional<int>(const QString &)> deferredAmount;
        if (tokens == QStringList{QStringLiteral("Chosen")}) {
            // `Count$Devotion.Chosen`: counted as the mana is added, once the chosen colour is stored.
            deferredAmount = effectsupport::chosenColorAmount(link.param(QStringLiteral("Amount")), ctx);
        }
        if (!deferredAmount &&
            !effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1"))) {
            return QStringLiteral("how much mana this adds can't be counted; add it by hand");
        }
        QString letters;
        Server_Card *chooser = nullptr;
        if (tokens == QStringList{QStringLiteral("Chosen")}) {
            // MANA-CHOSEN: the letters are worked out when the effect runs (see AddManaEffect::execute).
            chooser = ctx.sourcePermanent;
            if (!chooser) {
                return QStringLiteral("whose chosen colour this uses can't be told here; add it by hand");
            }
        } else if (tokens == QStringList{QStringLiteral("Any")}) {
            // One colour for all of it: the caster picks it (not asked when no mana is added).
            QString colour;
            if (amount > 0) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickMode;
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("Choose a color of mana to add");
                if (receiverIsTarget && ctx.targetPlayer) {
                    prompt.responderId = ctx.targetPlayer->getPlayerId(); // the player adding the mana chooses
                }
                const QList<QPair<QString, QString>> colours = {
                    {"W", "White"}, {"U", "Blue"}, {"B", "Black"}, {"R", "Red"}, {"G", "Green"}};
                for (const auto &c : colours) {
                    PromptOption o;
                    o.key = c.first;
                    o.label = c.second;
                    prompt.options.append(o);
                }
                QStringList keys;
                if (!ctx.ask) {
                    return QStringLiteral("the colour of this mana can't be asked here; add it by hand");
                }
                if (!ctx.ask(prompt, keys)) {
                    return {};
                }
                colour = keys.value(0);
            }
            for (int i = 0; i < amount; ++i) {
                letters += colour;
            }
        } else if (tokens.size() >= 2 && tokens.first() == QLatin1String("Combo")) {
            // `Combo Any` / `Combo B G`: the caster splits the amount among the colours (one mana: just picks one).
            const QString colours = tokens.mid(1) == QStringList{QStringLiteral("Any")} ? QStringLiteral("WUBRG")
                                                                                        : tokens.mid(1).join(QString());
            static const QMap<QChar, QString> names = {{'W', "White"}, {'U', "Blue"},  {'B', "Black"},
                                                       {'R', "Red"},   {'G', "Green"}, {'C', "Colorless"}};
            if (amount > 0 && !ctx.ask) {
                return QStringLiteral("the colours of this mana can't be asked here; add it by hand");
            }
            if (amount > 0) {
                PromptSpec prompt;
                prompt.kind = amount == 1 ? PromptSpec::PickMode : PromptSpec::Divide;
                prompt.min = amount == 1 ? 1 : 0;
                prompt.max = amount == 1 ? 1 : amount;
                prompt.total = amount;
                if (receiverIsTarget && ctx.targetPlayer) {
                    prompt.responderId = ctx.targetPlayer->getPlayerId();
                }
                prompt.text = amount == 1 ? QStringLiteral("Choose a color of mana to add")
                                          : QStringLiteral("Divide %1 mana among the colors").arg(amount);
                for (const QChar c : colours) {
                    PromptOption o;
                    o.key = QString(c);
                    o.label = names.value(c);
                    o.suggested = prompt.options.isEmpty() ? amount : 0;
                    prompt.options.append(o);
                }
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {};
                }
                if (amount == 1) {
                    letters = keys.value(0);
                } else {
                    for (int i = 0; i < colours.size() && i < keys.size(); ++i) {
                        letters += QString(keys[i].toInt(), colours[i]);
                    }
                }
            }
        } else {
            for (int i = 0; i < qMax(0, amount); ++i) {
                letters += tokens.join(QString());
            }
        }
        if (ctx.sourcePermanent && ctx.game && ctx.library && ctx.caster) {
            // MANA-PRODUCE-GATE: mana a permanent's ability or trigger makes is made by a mana ability; an
            // `Event$ ProduceMana` line that could apply changes it, so nothing is added and the player does it.
            // A spell's own mana (Dark Ritual) is not made by a mana ability and is never held back.
            const QString replacer =
                manareplace::producingReplacer(ctx.game, *ctx.library, ctx.sourcePermanent, ctx.caster,
                                               deferredAmount ? std::nullopt : std::optional<int>(amount));
            if (!replacer.isEmpty()) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:mana"), ctx.sourcePermanent->getName(), {},
                                       QStringLiteral("Mana"), QStringLiteral("ProduceMana"), QStringLiteral("mana"));
                return QStringLiteral("%1 may change the mana this makes; add it by hand").arg(replacer);
            }
        }
        QList<Server_Player *> receivers;
        if (receiverIsTarget) {
            receivers.append(ctx.targetPlayer); // W23-3: "target player adds {mana}"
        } else if (link.has(QStringLiteral("Defined")) &&
                   link.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
            if (!ctx.definedPlayers) {
                return QStringLiteral("who gets this mana can't be worked out here; add it by hand");
            }
            receivers = ctx.definedPlayers(link.param(QStringLiteral("Defined")).trimmed());
        } else {
            receivers.append(ctx.caster);
        }
        for (Server_Player *receiver : receivers) {
            for (const QChar c : letters) {
                if (ManaTapper::counterIdFor(receiver, c) < 0) {
                    return QStringLiteral("this player has no %1 mana counter").arg(c);
                }
            }
        }
        QString restrictedBy, restriction, chosenType, chosenColor;
        if (link.has(QStringLiteral("RestrictValid"))) {
            const Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            restrictedBy = source ? effecthandlers::nameOf(source) : QStringLiteral("");
            if (!source || !source->getFaceDown()) {
                restriction = link.param(QStringLiteral("RestrictValid")).trimmed();
            }
            if (source) {
                chosenType = source->getChosenType();
                chosenColor = source->getChosenColor();
            }
        }
        KeywordRider keywordRider;
        if (link.has(QStringLiteral("AddsKeywords"))) {
            for (const QString &word :
                 link.param(QStringLiteral("AddsKeywords")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (!word.trimmed().isEmpty()) {
                    keywordRider.keywords.append(word.trimmed());
                }
            }
            keywordRider.valid = link.param(QStringLiteral("AddsKeywordsValid")).trimmed();
            keywordRider.permanent = link.param(QStringLiteral("AddsKeywordsUntil")).trimmed().isEmpty();
            const Server_Card *source = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            if (source) {
                keywordRider.sourceId = source->getId();
                keywordRider.sourceZoneChanges = source->getZoneChanges();
                if (ctx.library) {
                    const rules::CardFacts own = serverrules::factsOf(*ctx.library, source, true);
                    if (own.typesKnown) {
                        static const QStringList words = {"Treasure", "Artifact", "Creature", "Snow", "Cave", "Desert"};
                        for (int f = 0; f < words.size(); ++f) {
                            if (own.types.contains(words.at(f))) {
                                keywordRider.sourceFacts |= rules::ManaOrigin::bitOf(f);
                            }
                        }
                    }
                }
            }
        }
        for (Server_Player *receiver : receivers) {
            out.effects.append(std::make_shared<AddManaEffect>(receiver, letters, restrictedBy, restriction, chosenType,
                                                               chosenColor, chooser, qMax(0, amount), deferredAmount,
                                                               keywordRider, ctx.game, ctx.sourcePermanent));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *player = findLivePlayer(game, step.playerId);
        if (!player) {
            return QStringLiteral("the player is no longer in the game");
        }
        if (step.data.contains(QStringLiteral("tap"))) {
            // The same checks undo makes before it changes anything (spent mana, sacrificed sources, costs).
            ManaRecord record = step.data.value(QStringLiteral("tap")).value<ManaRecord>();
            if (record.payers.isEmpty()) {
                ManaRecord::Payer own;
                own.playerId = player->getPlayerId();
                record.payers.append(own);
            }
            if (step.data.value(QStringLiteral("drainedLater"), false).toBool()) {
                // A later drain's undo gives the mana back before this runs, so the pool is not checked here.
                for (ManaRecord::Payer &entry : record.payers) {
                    entry.counterDeltas.clear();
                }
                record.lotsAdded.clear();
            } else {
                // The later taps of this resolve come off the pool before this one does: it has to hold them all.
                for (const QVariant &later : step.data.value(QStringLiteral("laterTaps")).toList()) {
                    const ManaRecord other = later.value<ManaRecord>();
                    for (const ManaRecord::Payer &otherPayer : other.payers) {
                        for (auto it = otherPayer.counterDeltas.cbegin(); it != otherPayer.counterDeltas.cend(); ++it) {
                            record.payers.first().counterDeltas[it.key()] += it.value();
                        }
                    }
                    record.lotsAdded += other.lotsAdded;
                }
            }
            GameEventStorage unused;
            return ManaTapper::undo(game, player, record, unused, true);
        }
        if (step.data.value(QStringLiteral("drain"), false).toBool()) {
            // The drained counters must still be empty: mana added since would make undo give back too much.
            const QVariantList flat = step.data.value(QStringLiteral("pool")).toList();
            for (int i = 0; i + 1 < flat.size(); i += 2) {
                const Server_Counter *counter = player->getCounters().value(flat[i].toInt(), nullptr);
                if (!counter || counter->getCount() != 0) {
                    return QStringLiteral("the mana pool changed since; undo by hand");
                }
            }
            return {};
        }
        const QVariantList flat = step.data.value(QStringLiteral("pool")).toList();
        for (int i = 0; i + 1 < flat.size(); i += 2) {
            const Server_Counter *counter = player->getCounters().value(flat[i].toInt(), nullptr);
            if (!counter || counter->getCount() < flat[i + 1].toInt()) {
                return QStringLiteral("the mana is no longer in the pool");
            }
        }
        const QList<rules::ManaLot> lots = lotsOf(step);
        if (!lots.isEmpty()) {
            // The restricted mana this effect made must still be in the ledger, or undo would take free mana instead.
            rules::RestrictedMana after = player->restrictedMana();
            if (!after.remove(lots)) {
                return QStringLiteral("the mana is no longer in the pool");
            }
        }
        const QList<rules::ProvenanceLot> provLots = provLotsOf(step);
        if (!provLots.isEmpty()) {
            QList<rules::ProvenanceLot> after = player->restrictedMana().provenance();
            for (const rules::ProvenanceLot &lot : provLots) {
                int need = lot.count;
                for (rules::ProvenanceLot &have : after) {
                    if (need > 0 && have.sameKind(lot)) {
                        const int cut = qMin(need, have.count);
                        have.count -= cut;
                        need -= cut;
                    }
                }
                if (need > 0) {
                    return QStringLiteral("the mana is no longer in the pool");
                }
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *player = findLivePlayer(game, step.playerId);
        if (step.data.contains(QStringLiteral("tap"))) {
            // checkUndo ran the same checks, so a failure here is not expected.
            ManaTapper::undo(game, player, step.data.value(QStringLiteral("tap")).value<ManaRecord>(), ges);
            return;
        }
        if (step.data.value(QStringLiteral("drain"), false).toBool()) {
            const QVariantList flat = step.data.value(QStringLiteral("pool")).toList();
            for (int i = 0; i + 1 < flat.size(); i += 2) {
                addToPool(player, flat[i].toInt(), -flat[i + 1].toInt(), ges);
            }
            for (const rules::ManaLot &lot : lotsOf(step)) {
                player->restrictedMana().add(lot); // after the counters are back, so the ledger fits under them
            }
            const QVariantList persistent = step.data.value(QStringLiteral("persistent")).toList();
            for (int i = 0; i + 1 < persistent.size(); i += 2) {
                player->addPersistentMana(persistent[i].toInt(), persistent[i + 1].toInt());
            }
            const QVariantList combat = step.data.value(QStringLiteral("combat")).toList();
            for (int i = 0; i + 1 < combat.size(); i += 2) {
                player->addCombatMana(combat[i].toInt(), combat[i + 1].toInt());
            }
            return;
        }
        const QVariantList flat = step.data.value(QStringLiteral("pool")).toList();
        player->restrictedMana().remove(lotsOf(step)); // checked above; before the counters fall and clamp the ledger
        player->restrictedMana().removeProvenance(provLotsOf(step));
        for (int i = 0; i + 1 < flat.size(); i += 2) {
            addToPool(player, flat[i].toInt(), -flat[i + 1].toInt(), ges);
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeManaHandler()
{
    return std::make_shared<ManaHandler>();
}
