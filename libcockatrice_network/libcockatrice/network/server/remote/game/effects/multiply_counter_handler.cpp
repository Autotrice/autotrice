// MultiplyCounter ("double the number of each kind of counter on target permanent"): the resolve side. The support
// side is libcockatrice/rules/effects/multiply_counter.cpp. The subject comes from the link's arrows or from Defined$
// (Self when absent). Multiplier$ N (2 when absent) raises each kind (or only CounterType$) to N times its count, that
// is, it puts (N - 1) times the current count on the permanent. The counters added go through the COUNTER-REPLACE
// layer like any other placement ("one more", doubling, "one fewer" apply to the added amount). The counts are read
// when the effect runs, so two links on one permanent agree. Each change is recorded as a resolver CardCounter undo
// step. Generic over every card: it never reads a card name.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_player.h"
#include "server_response_containers.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("MultiplyCounter");

/// The kinds of counter @p card holds that a link with `CounterType$` @p type (empty: every kind) multiplies.
QStringList kindsOn(const Server_Card *card, const QString &type)
{
    if (!type.isEmpty()) {
        return {type};
    }
    QStringList kinds;
    const QMap<int, int> counters = card->getCounters();
    for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
        if (it.value() > 0) {
            kinds.append(effectsupport::counterKindOf(card, it.key()));
        }
    }
    return kinds;
}

struct Subject
{
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr;
};

class MultiplyCounterEffect : public PlannedEffect
{
public:
    MultiplyCounterEffect(QList<Subject> _subjects,
                          QString _type,
                          int _multiplier,
                          const rules::CardScriptLibrary *_library,
                          QList<Server_Player *> _players,
                          const Server_Player *_caster)
        : subjects(std::move(_subjects)), type(std::move(_type)), multiplier(_multiplier), library(_library),
          players(std::move(_players)), caster(_caster)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Subject &subject : subjects) {
            Server_CardZone *table = subject.controller->getZones().value(ZoneNames::TABLE);
            if (!table || table->getCard(subject.card->getId()) != subject.card) {
                continue; // it left the battlefield since the plan
            }
            // The kinds to multiply, read from the live card: the named one, or every kind it has.
            QList<int> ids;
            if (type.isEmpty()) {
                const QMap<int, int> counters = subject.card->getCounters();
                for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
                    ids.append(it.key());
                }
            } else {
                const int id = subject.card->counterIdForType(type);
                if (id >= 0) {
                    ids.append(id);
                }
            }
            for (const int id : ids) {
                const int before = subject.card->getCounter(id);
                if (before <= 0) {
                    continue;
                }
                const QString kind = effectsupport::counterKindOf(subject.card, id);
                int added = (multiplier - 1) * before;
                if (library && !kind.isEmpty()) {
                    added = effectsupport::replacedCounterCount(*library, players, subject.card, subject.controller,
                                                                kind, added, caster);
                }
                if (added <= 0) {
                    continue;
                }
                Command_SetCardCounter cmd;
                cmd.set_zone(ZoneNames::TABLE);
                cmd.set_card_id(subject.card->getId());
                cmd.set_counter_id(id);
                cmd.set_counter_value(before + added);
                ResponseContainer rc(0);
                subject.controller->cmdSetCardCounter(cmd, rc, ges);
                const int delta = subject.card->getCounter(id) - before;
                if (delta != 0) {
                    ResolveUndoStep undoStep;
                    undoStep.kind = ResolveUndoStep::CardCounter;
                    undoStep.playerId = subject.controller->getPlayerId();
                    undoStep.cardId = subject.card->getId();
                    undoStep.counterId = id;
                    undoStep.counterType = Server_Card::normalizeCounterType(kind);
                    undoStep.delta = delta;
                    undoSteps.append(undoStep);
                }
            }
        }
    }

private:
    QList<Subject> subjects;
    QString type; ///< empty: every kind
    int multiplier;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
    const Server_Player *caster; ///< REPLACE-QW-2: who puts the counters (`ValidSource$ You`)
};

class MultiplyCounterHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("MultiplyCounter")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        int multiplier = 2;
        if (link.has(QStringLiteral("Multiplier"))) {
            bool ok = false;
            multiplier = link.param(QStringLiteral("Multiplier")).trimmed().toInt(&ok);
            if (!ok || multiplier < 1) {
                return QStringLiteral("this effect has no multiplier the server can read");
            }
        }
        const QString type = link.param(QStringLiteral("CounterType")).trimmed();

        QList<Subject> subjects;
        if (ctx.targeted) {
            QList<EffectTarget> named = effectsupport::linkTargets(ctx, true);
            for (const EffectTarget &each : named) {
                if (!each.card || !each.controller) {
                    return QStringLiteral("this effect targets a player, not a permanent");
                }
                if (ctx.isLeaving && ctx.isLeaving(each.card)) {
                    return QStringLiteral("%1 is leaving the battlefield; change the counters by hand")
                        .arg(nameOf(each.card));
                }
                subjects.append({each.card, each.controller});
            }
        } else {
            const QString defined =
                link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self");
            QList<EffectTarget> named;
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, named);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : named) {
                subjects.append({each.card, each.controller});
            }
        }
        if (!type.isEmpty()) {
            for (const Subject &subject : subjects) {
                if (subject.card->counterIdForType(type) < 0) {
                    return QStringLiteral("%1 can't hold that kind of counter (%2); change the counters by hand")
                        .arg(nameOf(subject.card), type);
                }
            }
        }
        if (!subjects.isEmpty() && multiplier > 1) {
            if (ctx.library) {
                for (const Subject &subject : std::as_const(subjects)) {
                    for (const QString &kind : kindsOn(subject.card, type)) {
                        if (const Server_Card *replacer = effectsupport::counterBlocker(
                                *ctx.library, ctx.players,
                                effectsupport::CounterPlacement::onCard(subject.card, subject.controller, kind,
                                                                        ctx.caster, ctx.spell))) {
                            return QStringLiteral("%1 changes how this happens; resolve it by hand")
                                .arg(nameOf(replacer));
                        }
                    }
                }
            }
            out.effects.append(std::make_shared<MultiplyCounterEffect>(subjects, type, multiplier, ctx.library,
                                                                       ctx.players, ctx.caster));
        }
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // the counters are undone by the resolver's own CardCounter steps
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeMultiplyCounterHandler()
{
    return std::make_shared<MultiplyCounterHandler>();
}
