#include "damage_counter_removal.h"

#include "../effect_handler.h"
#include "../effect_support_damage.h"
#include "../server_card.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "replacement_body.h"

#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace damagecounters
{

namespace
{

using Removal = rules::ReplacementSpec::DamageCounterRemoval;

int countersOn(const Server_Card *card, const QString &type)
{
    const int id = card->counterIdForType(type);
    return id < 0 ? 0 : card->getCounter(id);
}

struct Active
{
    rules::ReplacementSpec spec;
    const rules::CardFace *face = nullptr;
};

std::optional<Active> activeLine(const rules::CardScriptLibrary &library, const Server_Card *card, int alreadyRemoved)
{
    if (!card || card->getFaceDown() || card->isOfferedTrigger() || !serverrules::exists(card)) {
        return std::nullopt;
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
        if (spec.kind == rules::ReplacementSpec::DamageCounterRemovalLine &&
            (!spec.damageRemoval.needsCounter ||
             countersOn(card, spec.damageRemoval.counterType) - alreadyRemoved > 0)) {
            return Active{spec, face};
        }
    }
    return std::nullopt;
}

/// What the shields in @p pool can stop of hit number @p hit.
int shieldFor(const QList<Shield> &pool, int hit)
{
    qint64 total = 0;
    for (const Shield &shield : pool) {
        if (shield.covers.isEmpty() || shield.covers.contains(hit)) {
            total += shield.left;
        }
    }
    return int(qMin<qint64>(total, EndOfTurnBuff::kPreventAll));
}

/// Takes @p used off the shields for hit number @p hit, in the order effectsupport::usePreventShields takes it: one
/// with something left goes to the back, one that lasts the whole event to the front.
void spendShields(QList<Shield> &pool, int hit, int used)
{
    QList<Shield> front;
    QList<Shield> untouched;
    QList<Shield> back;
    for (Shield shield : std::as_const(pool)) {
        if (used <= 0 || (!shield.covers.isEmpty() && !shield.covers.contains(hit))) {
            untouched.append(shield);
            continue;
        }
        const int taken = qMin(used, shield.left);
        used -= taken;
        if (shield.wholeEvent) {
            front.append(shield);
        } else if (!shield.once && shield.left > taken) {
            shield.left -= taken;
            back.append(shield);
        }
    }
    pool = front + untouched + back;
}

} // namespace

bool lineActive(const rules::CardScriptLibrary &library, const Server_Card *card, int alreadyRemoved)
{
    return activeLine(library, card, alreadyRemoved).has_value();
}

Outcome decide(Server_Game *game,
               const rules::CardScriptLibrary &library,
               const Server_Player *victim,
               const Server_Card *card,
               const QList<Hit> &hits,
               bool combat,
               int shield,
               int alreadyRemoved,
               const std::function<bool(const PromptSpec &, QStringList &)> &ask,
               const QList<Shield> &shields)
{
    Outcome out;
    const std::optional<Active> active = activeLine(library, card, alreadyRemoved);
    if (!active) {
        return out;
    }
    // CR 616.1: when another line turns this damage into counters, this removal line and that one are both
    // replacements of the same event; leave the order to the players instead of applying both arbitrarily.
    for (const Hit &hit : hits) {
        int toCounters = 0;
        QString counterBy;
        QString counterRefusal;
        effectsupport::replacedDamageAmount(game, library, hit.source, hit.sourceControllerId, victim, card, hit.amount,
                                            combat, nullptr, &counterBy, &toCounters, nullptr, 0, nullptr,
                                            hit.unpreventable, &counterRefusal);
        if (!counterRefusal.isEmpty()) {
            out.refusal = counterRefusal;
            return out;
        }
        if (toCounters > 0) {
            out.refusal =
                counterBy.isEmpty()
                    ? QStringLiteral("%1 has a counter-removal line and another effect turns this damage into "
                                     "counters; resolve it by hand")
                          .arg(effecthandlers::nameOf(card))
                    : QStringLiteral("%1 has a counter-removal line and %2 turns this damage into counters; "
                                     "resolve it by hand")
                          .arg(effecthandlers::nameOf(card), counterBy);
            return out;
        }
    }
    const Removal &line = active->spec.damageRemoval;
    int preventable = 0;   // what the other lines leave for this one to prevent
    int unpreventable = 0; // what is dealt whatever it says
    int afterShield = 0;   // the preventable part when the shield goes first
    int shieldUsed = 0;
    QList<Shield> pool = shields;
    if (pool.isEmpty() && shield > 0) {
        pool.append(Shield{shield});
    }
    bool amountDependsOnOrder = false;
    for (int i = 0; i < hits.size(); ++i) {
        const Hit &hit = hits.at(i);
        int stopped = 0;
        const int rest = effectsupport::replacedDamageAmount(game, library, hit.source, hit.sourceControllerId, victim,
                                                             card, hit.amount, combat, &stopped, nullptr, nullptr,
                                                             nullptr, 0, nullptr, hit.unpreventable);
        amountDependsOnOrder = amountDependsOnOrder || rest != hit.amount - stopped;
        if (hit.unpreventable ||
            effectsupport::damageCantBePrevented(game, library, hit.source, hit.sourceControllerId, combat, card)) {
            unpreventable += rest;
            continue;
        }
        preventable += rest;
        int used = 0;
        afterShield += effectsupport::replacedDamageAmount(game, library, hit.source, hit.sourceControllerId, victim,
                                                           card, hit.amount, combat, nullptr, nullptr, nullptr, nullptr,
                                                           shieldFor(pool, i), &used);
        spendShields(pool, i, used);
        shieldUsed += used;
    }
    if (preventable + unpreventable <= 0) {
        return out; // the other lines stop it all, so this one has nothing to replace
    }
    if (line.thatMany && amountDependsOnOrder) {
        out.refusal =
            QStringLiteral("how many counters %1 loses depends on what else changes the damage; resolve it by "
                           "hand")
                .arg(effecthandlers::nameOf(card));
        return out;
    }
    out.applies = true;
    out.counterType = line.counterType;
    const int held = qMax(0, countersOn(card, line.counterType) - alreadyRemoved);
    auto lost = [&](int damage) { return damage <= 0 ? 0 : qMin(held, line.thatMany ? damage : line.count); };
    out.removed = lost(preventable + unpreventable);
    const int lostWithShield = lost(afterShield + unpreventable);
    // The tail runs after the counters come off and reads the removed count; it waits for the shield choice.
    const auto planTail = [&]() -> bool {
        // "for each" reads the damage this line still replaces: what the shield stopped first is not part of it.
        const int replaced = (out.useShield ? afterShield : preventable) + unpreventable;
        if (!line.tail.isValid() || replaced <= 0) {
            return true;
        }
        EffectPlanContext outer;
        outer.game = game;
        outer.library = &library;
        outer.players = serverrules::livePlayers(game);
        outer.ask = ask;
        rules::ReplacementSpec tailSpec;
        tailSpec.runChain = rules::ReplacementSpec::RunChain{QStringLiteral("SubAbility"), line.tail, false};
        effecthandlers::ReplacementBodyRequest request{outer,
                                                       const_cast<Server_Card *>(card),
                                                       const_cast<Server_Player *>(victim),
                                                       const_cast<Server_Player *>(victim),
                                                       *active->face,
                                                       tailSpec};
        request.replacedAmount = replaced;
        request.seededRememberedAmount = out.removed;
        request.enforceAllowList = false; // the line's parser judged the tail with damageChainOk
        QList<std::shared_ptr<PlannedEffect>> effects;
        if (const QString reason = effecthandlers::planReplacementBody(request, effects); !reason.isEmpty()) {
            out.refusal = reason;
            return false;
        }
        out.followUp = effects;
        return true;
    };
    if (shieldUsed <= 0 || lostWithShield >= out.removed) {
        planTail(); // nothing to spend the shield on (or it would be spent for nothing): remove the counters
        return out;
    }

    const QString name = effecthandlers::nameOf(card);
    const QString id = QStringLiteral(":%1:%2").arg(victim->getPlayerId()).arg(card->getId());
    PromptSpec spec;
    spec.kind = PromptSpec::PickMode;
    spec.responderId = victim->getPlayerId();
    spec.min = 1;
    spec.max = 1;
    spec.text = QStringLiteral("Choose what prevents the damage to %1").arg(name);
    PromptOption shieldFirst;
    shieldFirst.key = QStringLiteral("shield") + id;
    shieldFirst.label = QStringLiteral("Use up %1 of its prevention shield").arg(shieldUsed);
    if (lostWithShield > 0) {
        shieldFirst.label += QStringLiteral(" and remove %1 %2 counter(s)").arg(lostWithShield).arg(out.counterType);
    }
    PromptOption counterFirst;
    counterFirst.key = QStringLiteral("counter") + id;
    counterFirst.label =
        QStringLiteral("Remove %1 %2 counter(s) and keep the shield").arg(out.removed).arg(out.counterType);
    for (PromptOption *option : {&shieldFirst, &counterFirst}) {
        option->playerId = victim->getPlayerId();
        option->zoneName = ZoneNames::TABLE;
        option->cardId = card->getId();
        spec.options.append(*option);
    }
    QStringList keys;
    if (!ask(spec, keys)) {
        out.asking = true;
        return out;
    }
    if (keys.value(0) == shieldFirst.key) {
        out.useShield = true;
        out.removed = lostWithShield;
    }
    planTail();
    return out;
}

} // namespace damagecounters
