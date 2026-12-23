// ProtectionAll: the resolve side. The support side is libcockatrice/rules/effects/protection_all.cpp.
//
// Every permanent matching ValidCards$ gets protection from a colour until end of turn, as the same buff the single
// Protection effect uses (EndOfTurnBuff::addKeywords "Protection:Card.<Color>"). The matching permanents are read when
// the link is planned. `Gains$ Choice` asks the controller for one colour (PICK_MODE), `Gains$ ChosenColor` reads the
// colour the ability's permanent chose when the effect runs (none chosen leaves it to the player, with a notice),
// `Gains$ TargetedCardColor` reads the colours of the target while it is still where it was targeted, fixed colours
// grant each. `ValidPlayers$ You` puts the buff on the controller (card id -1), where damage prevention and player
// targeting read it. This handler does not enforce protection (combat and targeting already read the keyword).
// Permanents an earlier link of the same resolve makes are not seen (a resolve that plans tokens first stays manual).
// At most 200 permanents are changed; the rest stay manual. Undo removes the buffs.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("ProtectionAll");
constexpr int kMaxCards = 200;
constexpr int kPlayerBuff = -1; ///< EndOfTurnBuff::targetCardId of a buff on the player

QString capitalized(const QString &color)
{
    return color.isEmpty() ? color : color.at(0).toUpper() + color.mid(1).toLower();
}

class ProtectionAllEffect : public PlannedEffect
{
public:
    struct Entry
    {
        Server_Player *controller;
        int cardId;
    };

    ProtectionAllEffect(Server_Game *_game,
                        QList<Entry> _entries,
                        QStringList _colors,
                        QString _sourceName,
                        Server_Card *_chooser,
                        bool _everything)
        : game(_game), entries(std::move(_entries)), colors(std::move(_colors)), sourceName(std::move(_sourceName)),
          chooser(_chooser), everything(_everything)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (chooser) {
            // A ChooseColor link ahead of this one has stored its color by now.
            colors = chooser->getChosenColor().split(QLatin1Char(','), Qt::SkipEmptyParts);
            if (colors.isEmpty()) {
                rules::reportGap(QStringLiteral("manual:protection-chosen-color"), nameOf(chooser));
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_card_name(nameOf(chooser).toStdString());
                notice.set_value(1);
                notice.set_reason("no color has been chosen; give protection by hand");
                ges.enqueueGameEvent(notice, entries.first().controller->getPlayerId());
                return;
            }
        }
        QList<EndOfTurnBuff> buffs;
        for (const Entry &entry : entries) {
            Server_CardZone *table = entry.controller->getZones().value(ZoneNames::TABLE);
            if (entry.cardId != kPlayerBuff && (!table || !table->getCard(entry.cardId))) {
                continue; // it left since the plan: skip, never refuse
            }
            EndOfTurnBuff buff;
            buff.targetPlayerId = entry.controller->getPlayerId();
            buff.targetCardId = entry.cardId;
            buff.sourceName = sourceName;
            if (everything) {
                buff.addKeywords.append(QString::fromLatin1(rules::kPlayerProtectionKeyword));
            }
            for (const QString &color : colors) {
                buff.addKeywords.append(QStringLiteral("Protection:Card.%1").arg(capitalized(color)));
            }
            buffs.append(buff);
        }
        if (buffs.isEmpty()) {
            return;
        }
        game->addEotBuffs(buffs);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = buffs.first().targetPlayerId;
        step.addedBuffs = buffs;
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<Entry> entries;
    QStringList colors;
    QString sourceName;
    bool everything;      ///< `Gains$ Everything`: players get protection from everything
    Server_Card *chooser; ///< `Gains$ ChosenColor`: the permanent whose chosen color is read when the effect runs
};

class ProtectionAllHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ProtectionAll")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString gains = link.param(QStringLiteral("Gains")).trimmed();
        const bool colorsOfTarget = gains == QLatin1String("TargetedCardColor");
        if ((ctx.targeted && !colorsOfTarget) || !ctx.library || !ctx.caster) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        if (ctx.tokensPlanned && *ctx.tokensPlanned > 0) {
            return QStringLiteral("tokens made earlier in this resolve may be affected; give protection by hand");
        }
        QStringList colors;
        Server_Card *chooser = nullptr;
        const bool everything = gains == QLatin1String("Everything");
        if (everything) {
            // Players only: the support side refuses Everything with ValidCards$.
        } else if (gains == QLatin1String("Choice")) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Choose a color for protection");
            for (const QString &color : {QStringLiteral("white"), QStringLiteral("blue"), QStringLiteral("black"),
                                         QStringLiteral("red"), QStringLiteral("green")}) {
                PromptOption o;
                o.key = color;
                o.label = capitalized(color);
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            colors = keys.mid(0, 1);
        } else if (gains == QLatin1String("ChosenColor")) {
            if (ctx.remembered && ctx.remembered->spellChosenColor && !ctx.sourcePermanent) {
                // An instant or sorcery's own ChooseColor: the colour lasts for this resolve.
                colors = {ctx.remembered->spellChosenColor->toLower()};
            } else if (!ctx.sourcePermanent) {
                return QStringLiteral("no color has been chosen; give protection by hand");
            } else {
                chooser = ctx.sourcePermanent;
            }
        } else if (colorsOfTarget) {
            if (!ctx.targetCard || !ctx.targetController) {
                return QStringLiteral("the target's colors can't be read; give protection by hand");
            }
            const rules::CardFacts facts =
                serverrules::factsOf(*ctx.library, ctx.targetCard, ctx.targetController == ctx.caster);
            if (!facts.colorsKnown) {
                return QStringLiteral("can't tell the colors of %1; give protection by hand")
                    .arg(nameOf(ctx.targetCard));
            }
            if (facts.colors.isEmpty()) {
                return {}; // a colorless target: there is no color to gain protection from
            }
            colors = facts.colors;
        } else {
            for (const QString &part : gains.split(QLatin1Char(','))) {
                colors.append(part.trimmed());
            }
        }
        if (!everything && !chooser && (colors.isEmpty() || colors.first().isEmpty())) {
            return QStringLiteral("no color was chosen; give protection by hand");
        }
        const QString valid = link.param(QStringLiteral("ValidCards"));
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        QList<ProtectionAllEffect::Entry> entries;
        if (link.has(QStringLiteral("ValidPlayers"))) {
            const QString who = link.param(QStringLiteral("ValidPlayers")).trimmed();
            for (Server_Player *p : ctx.players) {
                if (who == QLatin1String("Player") || (who == QLatin1String("You")) == (p == ctx.caster)) {
                    entries.append({p, kPlayerBuff});
                }
            }
        }
        int omitted = 0;
        for (Server_Player *p : valid.isEmpty() ? QList<Server_Player *>() : ctx.players) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                if (!serverrules::exists(permanent) || permanent->getFaceDown() ||
                    (ctx.isLeaving && ctx.isLeaving(permanent))) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, permanent, p == ctx.caster, ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                effectsupport::applyRememberedPlayers(facts, ctx.remembered, p);
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(permanent), valid);
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                if (entries.size() >= kMaxCards) {
                    ++omitted;
                } else {
                    entries.append({p, permanent->getId()});
                }
            }
        }
        if (omitted > 0) {
            rules::reportGap(QStringLiteral("manual:capped"), QString::number(omitted));
        }
        if (entries.isEmpty()) {
            return {};
        }
        out.effects.append(std::make_shared<ProtectionAllEffect>(
            ctx.game, entries, colors, ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString(),
            chooser, everything));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &added : step.addedBuffs) {
            bool found = false;
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                found = found || buff == added;
            }
            if (!found) {
                return QStringLiteral("the protection has already ended");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeProtectionAllHandler()
{
    return std::make_shared<ProtectionAllHandler>();
}
