// TimeTravel: the resolve side. The support side is libcockatrice/rules/effects/time_travel.cpp.
//
// CR 701.56: for each suspended card the caster owns (a face-up card in their exile with a suspend ability and a time
// counter) and each permanent they control with a time counter, they may add one time counter or remove one. The caster
// answers one PICK_MODE prompt per object, in battlefield-then-exile order, offering add, remove and "leave it". Add
// and remove are always both legal here, since only objects with at least one time counter are asked about. The undo
// step lists every counter changed with the value it reached and refuses when one has changed since.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_replacement_gates.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"

#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/time_travel_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("TimeTravel");
const QString kTime = QStringLiteral("time");
const QString kAdd = QStringLiteral("add");
const QString kRemove = QStringLiteral("remove");
const QString kLeave = QStringLiteral("leave");

/// Most objects one resolve asks about; a bigger board is left for the players.
constexpr int kMaxObjects = 30;

int timeCounters(const Server_Card *card)
{
    return qMax(0, card->getCounter(card->counterIdForType(kTime)));
}

/// CR 702.62b: a card is suspended when it is in exile with a suspend ability on it (the time counter is checked
/// by the caller). A card exiled with time counters by anything else is not suspended.
bool suspended(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return false;
    }
    for (const QString &keyword : face->keywords) {
        if (keyword.startsWith(QLatin1String("Suspend"))) {
            return true;
        }
    }
    return false;
}

class TimeTravelEffect : public PlannedEffect
{
public:
    struct Change
    {
        Server_Player *holder; ///< whose zone the card is in
        QString zoneName;
        int cardId;
        int delta; ///< -1, or how many counters land when one is added
    };

    TimeTravelEffect(QList<Change> _changes, Server_Player *_caster) : changes(std::move(_changes)), caster(_caster)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // Several passes may change one card's counters: apply them together, so the undo step holds one entry per
        // card and the whole resolve reverts as one unit.
        struct Total
        {
            Server_Player *holder;
            QString zoneName;
            int cardId;
            int delta;
        };
        QList<Total> totals;
        for (const Change &change : changes) {
            auto found = std::find_if(totals.begin(), totals.end(), [&](const Total &total) {
                return total.cardId == change.cardId && total.holder == change.holder &&
                       total.zoneName == change.zoneName;
            });
            if (found == totals.end()) {
                totals.append({change.holder, change.zoneName, change.cardId, change.delta});
            } else {
                found->delta += change.delta;
            }
        }
        QVariantList done; // flattened (player id, zone, card id, delta, value after)
        for (const Total &total : std::as_const(totals)) {
            Server_CardZone *zone = total.holder->getZones().value(total.zoneName);
            Server_Card *card = zone ? zone->getCard(total.cardId) : nullptr;
            if (!card) {
                continue; // it left since the question was asked: skip, never refuse
            }
            const int before = timeCounters(card);
            const int after = qMax(0, before + total.delta);
            if (after == before) {
                continue;
            }
            if (after < before) {
                (void)effecthandlers::removeCounters(ges, total.holder, zone, card, kTime, before - after);
            } else if (total.zoneName == QLatin1String(ZoneNames::TABLE)) {
                // The plan already ran the counter replacements on the delta (a put it shows and nets against the
                // removals), so addCounters must not apply them again.
                (void)effecthandlers::addCounters(ges, total.holder, zone, card, kTime, after - before,
                                                  {caster, cause.ability}, nullptr, false, false, true);
            } else {
                // A suspended card is not a permanent: the counter lines do not read it (CR 614.1), so it gets one.
                (void)mutators::setCardCounterByType(ges, total.holder->getPlayerId(), zone, card, kTime, after);
            }
            const int landed = timeCounters(card);
            if (landed == before) {
                continue;
            }
            done << total.holder->getPlayerId() << total.zoneName << card->getId() << (landed - before) << landed;
        }
        if (done.isEmpty()) {
            return;
        }
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), -1);
        step.data.insert(QStringLiteral("changes"), done);
        undoSteps.append(step);
    }

private:
    QList<Change> changes;
    Server_Player *caster;
};

class TimeTravelHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("TimeTravel")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const CauseScope causeScope(ctx, out);
        const auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        if (ctx.targeted) {
            return refuse(QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api));
        }
        // Amount$ N repeats the pass N times ("time travel three times"); the support check reads the same cap
        // (rules/effects/time_travel.cpp).
        constexpr int kMaxPasses = 10;
        int passes = 1;
        if (rules::TimeTravelLinkSpec(link).hasAmount()) {
            bool ok = false;
            passes = rules::TimeTravelLinkSpec(link).amount().trimmed().toInt(&ok);
            if (!ok || passes < 1 || passes > kMaxPasses) {
                return refuse(QStringLiteral("time traveling %1 times can't be planned; resolve it by hand")
                                  .arg(rules::TimeTravelLinkSpec(link).amount()));
            }
        }
        struct Object
        {
            Server_Player *holder;
            QString zoneName;
            Server_Card *card;
        };
        // What earlier passes plan to change, so a later pass asks about the counters each object will have then.
        QHash<const Server_Card *, int> plannedDelta;
        QList<TimeTravelEffect::Change> changes;
        for (int pass = 0; pass < passes; ++pass) {
            const auto countersNow = [&](const Server_Card *card) {
                return qMax(0, timeCounters(card) + plannedDelta.value(card));
            };
            QList<Object> objects;
            // Permanents the caster controls with a time counter, then suspended cards they own (face-up in exile).
            if (Server_CardZone *table = ctx.caster->getZones().value(ZoneNames::TABLE)) {
                for (Server_Card *card : table->getCards()) {
                    if (!serverrules::exists(card)) {
                        continue;
                    }
                    if (countersNow(card) > 0) {
                        objects.append({ctx.caster, ZoneNames::TABLE, card});
                    }
                }
            }
            if (Server_CardZone *exile = ctx.caster->getZones().value(ZoneNames::EXILE)) {
                for (Server_Card *card : exile->getCards()) {
                    if (!card->getFaceDown() && suspended(*ctx.library, card) && countersNow(card) > 0) {
                        objects.append({ctx.caster, ZoneNames::EXILE, card});
                    }
                }
            }
            if (objects.isEmpty()) {
                break; // nothing left to time travel
            }
            if (objects.size() > kMaxObjects) {
                return refuse(QStringLiteral("too many objects with time counters to ask about; time travel by hand"));
            }
            for (const Object &object : objects) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickMode;
                prompt.responderId = ctx.caster->getPlayerId();
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("Time travel: add or remove a time counter on %1 (now %2)")
                                  .arg(nameOf(object.card))
                                  .arg(countersNow(object.card));
                PromptOption add;
                add.key = kAdd;
                add.label = QStringLiteral("Add a time counter");
                PromptOption remove;
                remove.key = kRemove;
                remove.label = QStringLiteral("Remove a time counter");
                PromptOption leave;
                leave.key = kLeave;
                leave.label = QStringLiteral("Leave it as it is");
                for (PromptOption *o : {&add, &remove, &leave}) {
                    o->playerId = object.holder->getPlayerId();
                    o->zoneName = object.zoneName;
                    o->cardId = object.card->getId();
                }
                prompt.options = {add, remove, leave};
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {}; // the resolver reports the question, or why the stored answer no longer fits
                }
                const QString key = keys.value(0);
                if (key == kAdd || key == kRemove) {
                    int delta = -1;
                    if (key == kAdd) {
                        delta = 1;
                        if (object.zoneName == QLatin1String(ZoneNames::TABLE)) {
                            // The board's counter lines say how many land. They are about permanents, so a suspended
                            // card always gets one.
                            const effectsupport::EventGateResult gate = effectsupport::counterGate(
                                ctx.game, *ctx.library, ctx.players,
                                effectsupport::CounterPlacement::onCard(object.card, object.holder, kTime, ctx.caster,
                                                                        ctx.spell),
                                nameOf(ctx.spell), link.api);
                            if (!gate.allowed()) {
                                return gate.reason;
                            }
                            delta = effectsupport::replacedCounterCount(*ctx.library, ctx.players, object.card,
                                                                        object.holder, kTime, 1, ctx.caster);
                        }
                    }
                    if (delta == 0) {
                        continue; // no counter lands
                    }
                    plannedDelta[object.card] += delta;
                    changes.append({object.holder, object.zoneName, object.card->getId(), delta});
                }
            }
        }
        if (!changes.isEmpty()) {
            out.effects.append(std::make_shared<TimeTravelEffect>(changes, ctx.caster));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const QVariantList changes = step.data.value(QStringLiteral("changes")).toList();
        for (int i = 0; i + 4 < changes.size(); i += 5) {
            Server_Player *p = findLivePlayer(game, changes[i].toInt());
            Server_CardZone *zone = p ? p->getZones().value(changes[i + 1].toString()) : nullptr;
            const Server_Card *card = zone ? zone->getCard(changes[i + 2].toInt()) : nullptr;
            if (!card) {
                return QStringLiteral("a card that changed its time counters is no longer where it was");
            }
            if (timeCounters(card) != changes[i + 4].toInt()) {
                return QStringLiteral("the time counters on %1 have changed since the resolve").arg(nameOf(card));
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        const QVariantList changes = step.data.value(QStringLiteral("changes")).toList();
        for (int i = 0; i + 4 < changes.size(); i += 5) {
            Server_Player *p = findLivePlayer(game, changes[i].toInt());
            Server_CardZone *zone = p ? p->getZones().value(changes[i + 1].toString()) : nullptr;
            Server_Card *card = zone ? zone->getCard(changes[i + 2].toInt()) : nullptr;
            if (card) {
                (void)mutators::setCardCounterByType(ges, p->getPlayerId(), zone, card, kTime,
                                                     qMax(0, changes[i + 4].toInt() - changes[i + 3].toInt()));
            }
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeTimeTravelHandler()
{
    return std::make_shared<TimeTravelHandler>();
}
