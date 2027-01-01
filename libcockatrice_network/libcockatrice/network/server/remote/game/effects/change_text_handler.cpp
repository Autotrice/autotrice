// ChangeText (CHANGE-TEXT): the resolve side. The support side is libcockatrice/rules/effects/change_text.cpp.
//
// "Change the text of target spell or permanent by replacing all instances of one colour word with another" (or one
// basic land type, or one creature type), lasting indefinitely. The caster picks the word to replace, then the word
// that takes its place; the change is recorded as a "Text change: A -> B" line in the card's annotation (replicated to
// every client through the ordinary annotation event, and kept as long as the object stays where it is). The server
// does not rewrite the card's own keywords or selectors: the annotation tells the players what to read differently.
// Undo puts the annotation back as it was.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_specs/change_text_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("ChangeText");
const QString kBeforeNote = QStringLiteral("beforeNote");
const QString kAfterNote = QStringLiteral("afterNote");
const QString kZone = QStringLiteral("zone");
const QString kPrefix = QStringLiteral("Text change: ");

const QStringList &kColors = rules::wubrgLowerNames();
const QStringList kLandTypes = {"Plains", "Island", "Swamp", "Mountain", "Forest"};

QString withChange(const QString &note, const QString &from, const QString &to)
{
    const QString line = kPrefix + from + QStringLiteral(" -> ") + to;
    return note.isEmpty() ? line : note + QLatin1Char('\n') + line;
}

class ChangeTextEffect : public PlannedEffect
{
public:
    ChangeTextEffect(Server_Card *_card, QString _from, QString _to)
        : card(_card), from(std::move(_from)), to(std::move(_to))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card->getZone();
        Server_Player *owner = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!owner) {
            return;
        }
        const QString before = card->getAnnotation();
        const QString after = withChange(before, from, to);
        owner->setCardAttrHelper(ges, owner->getPlayerId(), zone->getName(), card->getId(), AttrAnnotation, after);
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, owner->getPlayerId(), card->getId());
        step.data.insert(kZone, zone->getName());
        step.data.insert(kBeforeNote, before);
        step.data.insert(kAfterNote, after);
        undoSteps.append(step);
    }

private:
    Server_Card *card;
    QString from;
    QString to;
};

PromptSpec wordPrompt(const QString &text, const QStringList &words)
{
    PromptSpec prompt;
    prompt.kind = PromptSpec::PickMode;
    prompt.min = 1;
    prompt.max = 1;
    prompt.text = text;
    for (const QString &word : words) {
        PromptOption o;
        o.key = word;
        o.label = word;
        prompt.options.append(o);
    }
    return prompt;
}

class ChangeTextHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChangeText")};
    }

    QStringList targetZones() const override
    {
        return {ZoneNames::TABLE, ZoneNames::STACK};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        // The link's own ValidTgts$ target, or the target of the link just before it (`Defined$ ParentTarget`).
        Server_Card *target = ctx.targetCard ? ctx.targetCard : ctx.parentTargetCard;
        if (!target || ctx.targets.size() > 1) {
            return refuse(
                QStringLiteral("this effect needs one spell or permanent as its target; change the text by hand"));
        }
        const QString zone =
            ctx.targetCard ? ctx.targetZone : (target->getZone() ? target->getZone()->getName() : QString());
        if (!target->getZone() || (zone != ZoneNames::TABLE && zone != ZoneNames::STACK)) {
            return refuse(
                QStringLiteral("%1 is not on the stack or battlefield; change its text by hand").arg(nameOf(target)));
        }
        if (ctx.isLeaving && ctx.isLeaving(target)) {
            return refuse(QStringLiteral("%1 is leaving the battlefield; change its text by hand").arg(nameOf(target)));
        }
        const bool isColor = rules::ChangeTextLinkSpec(link).hasChangeColorWord();
        const QString typeWordsText = rules::ChangeTextLinkSpec(link).changeTypeWord().trimmed();
        // The creature types come from the card scripts; the colour and basic land type words are fixed.
        const bool isCreatureType = !isColor && typeWordsText.contains(QLatin1String("ChooseCreatureType"));
        const QStringList words = isColor          ? kColors
                                  : isCreatureType ? (ctx.library ? ctx.library->creatureTypes() : QStringList())
                                                   : kLandTypes;
        const QString kind = isColor          ? QStringLiteral("color")
                             : isCreatureType ? QStringLiteral("creature type")
                                              : QStringLiteral("basic land type");
        // Each word of the script is a chosen one (`Choose`, `ChooseBasicLandType`, `ChooseCreatureType`) or a fixed
        // one the script names ("Vampire").
        const QStringList scriptWords = (isColor ? rules::ChangeTextLinkSpec(link).changeColorWord() : typeWordsText)
                                            .split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const auto chosenWord = [](const QString &word) {
            return word == QLatin1String("Choose") || word == QLatin1String("ChooseCreatureType") ||
                   word == QLatin1String("ChooseBasicLandType");
        };
        if (words.isEmpty()) {
            return refuse(QStringLiteral("no %1 words are known here; change the text by hand").arg(kind));
        }
        QString from = scriptWords.value(0);
        if (chosenWord(from)) {
            QStringList keys;
            if (!ctx.ask(wordPrompt(QStringLiteral("Change the text of %1: choose the %2 word to replace")
                                        .arg(nameOf(target), kind),
                                    words),
                         keys)) {
                return {};
            }
            from = keys.value(0);
            if (!words.contains(from)) {
                return refuse(QStringLiteral("no word was chosen to replace; change the text by hand"));
            }
        } else if (!words.contains(from)) {
            return refuse(QStringLiteral("%1 is not a %2 this server knows; change the text by hand").arg(from, kind));
        }
        QString to = scriptWords.value(1);
        if (chosenWord(to)) {
            QStringList others = words;
            others.removeAll(from);
            for (const QString &forbidden : rules::splitTrimmed(rules::ChangeTextLinkSpec(link).forbiddenNewTypes(),
                                                                QLatin1Char(','), Qt::KeepEmptyParts)) {
                others.removeAll(forbidden);
            }
            QStringList keys;
            if (!ctx.ask(wordPrompt(QStringLiteral("Change the text of %1: choose the %2 word that replaces %3")
                                        .arg(nameOf(target), kind, from),
                                    others),
                         keys)) {
                return {};
            }
            to = keys.value(0);
            if (!others.contains(to)) {
                return refuse(QStringLiteral("no replacement word was chosen; change the text by hand"));
            }
        } else if (!words.contains(to) || to == from) {
            return refuse(
                QStringLiteral("%1 is not a different %2 this server knows; change the text by hand").arg(to, kind));
        }
        out.effects.append(std::make_shared<ChangeTextEffect>(target, from, to));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *zone = p ? p->getZones().value(step.data.value(kZone).toString()) : nullptr;
        const Server_Card *card = zone ? zone->getCard(step.cardId) : nullptr;
        if (!card) {
            return QStringLiteral("a card whose text was changed is no longer where it was");
        }
        if (card->getAnnotation() != step.data.value(kAfterNote).toString()) {
            return QStringLiteral("the text change on %1 has been edited since").arg(nameOf(card));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        p->setCardAttrHelper(ges, step.playerId, step.data.value(kZone).toString(), step.cardId, AttrAnnotation,
                             step.data.value(kBeforeNote).toString());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeChangeTextHandler()
{
    return std::make_shared<ChangeTextHandler>();
}
