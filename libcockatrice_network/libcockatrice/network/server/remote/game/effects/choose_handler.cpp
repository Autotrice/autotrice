// ChooseType and ChooseColor: the resolve side. The support side is libcockatrice/rules/effects/choose.cpp.
//
// The caster picks one value from a closed list (PICK_MODE; a list of one is taken without asking) and it is stored on
// the source permanent: Server_Card::chosenType / chosenColor, shown to clients as ServerInfo_Card.chosen and as a
// "Chosen:" line of the annotation, so it clears with the annotation when the card leaves the battlefield. Statics read
// the type as `ChosenType` (rules::CardFacts::sourceChosenType). Planning changes nothing; a stale answer (a value no
// longer on offer) refuses the resolve. One undo step restores the previous value and annotation.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"
#include "exiled_with.h"
#include "secret_number_expand.h"
#include "vote_expand.h"

#include <QHash>
#include <QPair>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_constraint.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::cardRefs;
using effectsupport::cardsFromRefs;

namespace
{

const QString kFamily = QStringLiteral("Choose");

/// Autotrice/autotrice-web#410: the creature types on offer, with those on @p player's own cards (deck, hand,
/// battlefield, every zone) first, most common first; the rest keep their order. A type only one card has still
/// comes first, so Bird is easy to find for a deck with one Bird.
QStringList
ownTypesFirst(const rules::CardScriptLibrary *library, const Server_AbstractPlayer *player, const QStringList &options)
{
    if (!library || !player) {
        return options;
    }
    QHash<QString, int> uses;
    for (const Server_CardZone *zone : player->getZones()) {
        for (const Server_Card *card : zone->getCards()) {
            const rules::CardFace *face = serverrules::faceOf(*library, card);
            if (!face) {
                continue;
            }
            const QStringList words = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            for (const QString &word : QSet<QString>(words.cbegin(), words.cend())) {
                ++uses[word];
            }
        }
    }
    QStringList ordered = options;
    std::stable_sort(ordered.begin(), ordered.end(),
                     [&](const QString &a, const QString &b) { return uses.value(a) > uses.value(b); });
    return ordered;
}
const QString kBeforeNote = QStringLiteral("beforeNote");
const QString kAfter = QStringLiteral("after");
const QString kType = QStringLiteral("type");
const QString kColor = QStringLiteral("color");
const QString kName = QStringLiteral("name");
const QString kNames = QStringLiteral("names");
const QString kPrefix = QStringLiteral("Chosen: ");
const QString kNumber = QStringLiteral("number"); // -1: no number was chosen before
const QString kNumberSecret = QStringLiteral("numberSecret");
const QString kNumberAfter = QStringLiteral("numberAfter"); // a secret number is not in the summary
const QString kParity = QStringLiteral("parity");
const QString kMode = QStringLiteral("mode");
const QString kParitySequence = QStringLiteral("paritySequence");

/// The annotation with its "Chosen:" line replaced by @p summary (removed when empty).
QString annotationWith(const QString &annotation, const QString &summary)
{
    QStringList lines;
    for (const QString &line : annotation.split(QLatin1Char('\n'))) {
        if (!line.startsWith(kPrefix)) {
            lines.append(line);
        }
    }
    QString base = lines.join(QLatin1Char('\n'));
    if (summary.isEmpty()) {
        return base;
    }
    return base.isEmpty() ? kPrefix + summary : base + QLatin1Char('\n') + kPrefix + summary;
}

/// Sets both choices and the matching annotation through the ordinary attribute event.
void store(Server_Player *player,
           GameEventStorage &ges,
           Server_Card *card,
           const QString &type,
           const QString &color,
           const QString &name)
{
    card->setChosenType(type);
    card->setChosenColor(color);
    card->setChosenName(name);
    card->addChosenName(name); // EXCLUDE-CHOSEN: a later NameCard drops the names already chosen
    player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                              annotationWith(card->getAnnotation(), card->chosenSummary()));
    if (player) {
        serverrules::invalidateActiveEvalCache(player->getGame());
    }
}

/// E6: stores a NameCard answer on @p card and appends the undo step (defined below).
void applyNameChoice(Server_Card *card,
                     Server_Player *controller,
                     const QString &value,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &undoSteps);

/// Q3c: tells every player the name the game picked at random (a plain table line; nothing to undo).
void announceRandomName(GameEventStorage &ges, Server_Player *controller, Server_Card *source, const QString &name)
{
    Event_GameSay event;
    event.set_message(QStringLiteral("%1 names %2 at random.").arg(nameOf(source), name).toStdString());
    ges.enqueueGameEvent(event, controller->getPlayerId());
}

/// SECRET-NUMBERS: tells every player the numbers chosen (a plain table line; nothing to undo).
class RevealNumbersNotice : public PlannedEffect
{
public:
    RevealNumbersNotice(int _playerId, QString _message) : playerId(_playerId), message(std::move(_message))
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        Event_GameSay event;
        event.set_message(message.toStdString());
        ges.enqueueGameEvent(event, playerId);
    }

private:
    int playerId;
    QString message;
};

class RandomNameNotice : public PlannedEffect
{
public:
    RandomNameNotice(Server_Card *_source, Server_Player *_controller, QString _name)
        : source(_source), controller(_controller), name(std::move(_name))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        announceRandomName(ges, controller, source, name);
    }

private:
    Server_Card *source;
    Server_Player *controller;
    QString name;
};

/// A ChooseNumber that nothing in its chain reads: the number is kept on the source permanent (undone as one unit)
/// for its statics' `Count$ChosenNumber`.
class KeepChosenNumberEffect : public PlannedEffect
{
public:
    KeepChosenNumberEffect(Server_Card *_card, int _value) : card(_card), value(_value)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // The source may have left the battlefield since planning: nothing to keep the number on then.
        if (!card || !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return;
        }
        // The permanent's current controller (it may have changed since the trigger went on the stack), not the
        // chooser.
        auto *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        if (!controller) {
            return;
        }
        effecthandlers::applyChosenNumber(card, controller, value, false, ges, undoSteps);
    }

private:
    Server_Card *card;
    int value;
};

/// A closing ChooseDirection of a trigger (Mystic Barrier): the latest choice is kept on the source permanent,
/// replacing the one before, for its `DefenderNotNearestToYouInChosenDirection` CantAttack static. Undone by the one
/// undo step that restores the direction held before. Which Barrier's direction applies (NonStackingEffect) is worked
/// out where the static is read (server_combat_restrictions.cpp), so no other permanent is written here.
class KeepChosenDirectionEffect : public PlannedEffect
{
public:
    KeepChosenDirectionEffect(Server_Card *_card, bool _right) : card(_card), right(_right)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!card || !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return; // the source left the battlefield since planning: nothing keeps the direction
        }
        auto *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        if (!controller) {
            return;
        }
        effecthandlers::applyChosenParity(card, controller, right ? QStringLiteral("Right") : QStringLiteral("Left"),
                                          ges, undoSteps);
    }

private:
    Server_Card *card;
    bool right;
};

class ChooseEffect : public PlannedEffect
{
public:
    ChooseEffect(Server_Card *_card,
                 Server_Player *_controller,
                 bool _isColor,
                 QString _value,
                 bool _isName = false,
                 bool _announce = false)
        : card(_card), controller(_controller), isColor(_isColor), isName(_isName), announce(_announce),
          value(std::move(_value))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (announce) {
            announceRandomName(ges, controller, card, value);
        }
        if (isName) {
            applyNameChoice(card, controller, value, ges, undoSteps);
        } else {
            effecthandlers::applyChoice(card, controller, isColor, value, ges, undoSteps);
        }
    }

private:
    Server_Card *card;
    Server_Player *controller;
    bool isColor;
    bool isName;
    bool announce;
    QString value;
};

class ChooseHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseType"), QStringLiteral("ChooseColor"), QStringLiteral("ChooseNumber"),
                QStringLiteral("NameCard")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ChooseNumber")) {
            return planNumber(link, ctx, out);
        }
        const QStringList creatureTypes = ctx.library ? ctx.library->creatureTypes() : QStringList();
        const QStringList landTypes = ctx.library ? ctx.library->landTypes() : QStringList();
        // The face's SVars: a colour choice stored for an Animate to read (OrColors, Random) is judged on them.
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        rules::ChooseSpec spec = rules::ChooseSpec::parse(link, &creatureTypes, svars, &landTypes);
        if (!spec.reasons.isEmpty()) {
            const QString reason = QStringLiteral("%1 can't be done by the server (%2); choose by hand")
                                       .arg(link.api, spec.reasons.join(QStringLiteral(", ")));
            if (link.api == QLatin1String("NameCard")) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
            }
            return reason;
        }
        if (spec.chooserRemembered && spec.chooserId < 0) {
            // CHOOSE-DEFINED: the script asks a remembered player, but no RepeatEach pass wrote one into the link.
            const QString reason = QStringLiteral("can't tell which player makes this choice; choose by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (spec.chooserId < 0 && ctx.promptResponderId >= 0) {
            spec.chooserId = ctx.promptResponderId;
        }
        const bool isName = spec.kind == rules::ChooseSpec::Name;
        // CHOOSE-TYPE-SPELLS: an instant or sorcery has no permanent to keep the choice on. The type lasts for this
        // resolve (RememberedCards::spellChosenType) and the later links read it as they are planned.
        // N2: a spell that names a card keeps the name the same way (plannedChosenName).
        const bool spellChoice = !ctx.sourcePermanent && ctx.spell && ctx.remembered && ctx.caster &&
                                 !ctx.spell->isOfferedTrigger() && ctx.spell->getZone() &&
                                 ctx.spell->getZone()->getName() == ZoneNames::STACK;
        if (spellChoice) {
            const QStringList readers = isName ? rules::chosenNameSpellReaderReasons(link, svars)
                                               : rules::chosenTypeSpellReaderReasons(link, svars);
            if (!readers.isEmpty()) {
                const QString reason =
                    QStringLiteral("a later part of this spell reads the chosen %1 in a way the server can't "
                                   "give it to; choose by hand")
                        .arg(isName                                  ? QStringLiteral("name")
                             : spec.kind == rules::ChooseSpec::Color ? QStringLiteral("color")
                                                                     : QStringLiteral("type"));
                if (isName) {
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                }
                return reason;
            }
        }
        Server_Card *source = spellChoice ? ctx.spell : ctx.sourcePermanent;
        const bool sourceOnBattlefield = source && source->getZone() &&
                                         source->getZone()->getName() == ZoneNames::TABLE &&
                                         source->getZone()->getPlayer();
        // A NameCard whose source left the battlefield as a cost (The Stone Brain exiles itself): the ability's
        // controller still chooses, and the name lasts for this resolve only (plannedChosenName), like a spell's.
        const bool sourceGoneName = isName && !spellChoice && source && !sourceOnBattlefield;
        if (!spellChoice && !sourceOnBattlefield && !sourceGoneName) {
            return QStringLiteral("the permanent that makes the choice is not on the battlefield; choose by hand");
        }
        auto *controller = spellChoice           ? ctx.caster
                           : sourceOnBattlefield ? qobject_cast<Server_Player *>(source->getZone()->getPlayer())
                                                 : ctx.caster;
        if (!controller) {
            return QStringLiteral("the permanent that makes the choice has no controller; choose by hand");
        }
        const bool isColor = spec.kind == rules::ChooseSpec::Color;
        // Opulent Clomper: `ExcludeColorsFrom$ Valid Card.Self` drops the source's own colours from the options,
        // read now from the board (colours an earlier animation added count too) before the pick. Nothing left to
        // pick means the link does nothing.
        if (isColor && spec.excludeSourceColors) {
            if (!ctx.library) {
                return QStringLiteral("the card scripts are not available to read the source's colors; choose by hand");
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, source, true, true);
            if (!facts.colorsKnown) {
                return QStringLiteral("the source's colors can't be read; choose by hand");
            }
            for (const QString &color : facts.colors) {
                spec.options.removeAll(color);
            }
            if (spec.options.isEmpty()) {
                return {};
            }
        }
        // EXCLUDE-CHOSEN: the names this permanent has already chosen are not offered again. With none left the
        // link does nothing and asks nothing (Garth One-Eye after its sixth name).
        if (isName && spec.excludeChosen) {
            const QStringList alreadyChosen = source ? source->getChosenNames() : QStringList();
            for (const QString &chosen : alreadyChosen) {
                spec.options.removeAll(chosen);
            }
            if (spec.options.isEmpty()) {
                if (ctx.remembered) {
                    // #2806: an empty name tells the later links none was chosen this time, so they don't fall back
                    // to the name still stored on the permanent.
                    ctx.remembered->plannedChosenName = QString();
                }
                return {};
            }
        }
        // ACTING-PLAYER: `ValidTgts$ Player`: the player the link targets answers the prompt.
        if (spec.targetedChooser && isName) {
            const QList<Server_Player *> targeted = effecthandlers::targetedPlayers(ctx);
            if (targeted.size() != 1) {
                return QStringLiteral("the player who names the card is not a single chosen target; choose by hand");
            }
            spec.chooserId = targeted.first()->getPlayerId();
        }
        if (spec.deckOfTarget) {
            // Aswan Jaguar: the creature types among the cards the targeted player owns (every zone: the deck as
            // it is now). Only types the library knows as creature types count.
            const QList<Server_Player *> targeted = effecthandlers::targetedPlayers(ctx);
            if (targeted.size() != 1 || !ctx.library) {
                return QStringLiteral("the player whose deck is read is not a single chosen target; choose by hand");
            }
            const QSet<QString> known(creatureTypes.cbegin(), creatureTypes.cend());
            QSet<QString> found;
            // Cards the target owns (a stolen one sits in another player's zones), not the sideboard, tokens or
            // copies: each counts by the printed face of the real card (the name, not a copy's or a back face).
            Server_Player *target = targeted.first();
            for (Server_AbstractPlayer *other : ctx.game->getPlayers()) {
                auto *holder = qobject_cast<Server_Player *>(other);
                if (!holder) {
                    continue;
                }
                for (const Server_CardZone *zone : holder->getZones()) {
                    if (zone->getName() == ZoneNames::SIDEBOARD) {
                        continue;
                    }
                    for (const Server_Card *card : zone->getCards()) {
                        if (!card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty() ||
                            effectsupport::cardOwner(ctx.game, card, holder) != target) {
                            continue;
                        }
                        const auto lookup = ctx.library->find(card->getName());
                        if (!lookup) {
                            continue;
                        }
                        const rules::CardFace &face = lookup.script->faces[lookup.face];
                        for (const QString &word : face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                            if (known.contains(word)) {
                                found.insert(word);
                            }
                        }
                    }
                }
            }
            QStringList deckTypes(found.cbegin(), found.cend());
            deckTypes.sort();
            if (deckTypes.isEmpty()) {
                const QString reason =
                    QStringLiteral("the targeted deck has no creature type to choose; choose by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            spec.options = deckTypes;
        }
        QString value;
        const bool randomName = isName && spec.random;
        if (randomName) {
            // Q3c: `AtRandom$ True`: one name from the list, or from the card scripts whose face passes `ValidCards$`
            // (a mana value test reads its SVar now). The draw is kept on the spell, so planning this link again
            // after a prompt answer elsewhere gives the same name.
            const auto refuse = [&](const QString &reason) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            };
            if (!ctx.spell || !rng) {
                return refuse(QStringLiteral("the server can't draw a random card name here; choose by hand"));
            }
            QStringList pool = spec.options;
            if (spec.open) {
                QHash<QString, int> variables;
                for (const QString &variable : rules::nameFilterVariables(spec.validCards)) {
                    int amount = 0;
                    if (!effectsupport::evalAmount(variable, ctx, &amount)) {
                        return refuse(
                            QStringLiteral("can't work out %1 for the card name; choose by hand").arg(variable));
                    }
                    variables.insert(variable, amount);
                }
                if (!ctx.library) {
                    return refuse(
                        QStringLiteral("the card scripts are not available to pick a name from; choose by hand"));
                }
                pool = rules::randomNameCandidates(*ctx.library, spec.validCards, variables);
            }
            if (pool.isEmpty()) {
                return refuse(QStringLiteral("no card can be named here; choose by hand"));
            }
            // The link's place in the expanded chain is part of the key: a RepeatEach pass plans this link again,
            // and each planned invocation draws its own name while a replan of one invocation reads the kept one.
            const QString shape = link.param(QStringLiteral("ChooseFromList")) + QLatin1Char('|') +
                                  link.param(QStringLiteral("ValidCards")) + QLatin1Char('#') +
                                  QString::number(ctx.plannedLinkIndex);
            const int key = -(7000000 + int(qHash(shape) % 900000)); // negative: dice rolls count from 0
            const int rank = effectsupport::keptRandomRank(ctx.spell, key, 1000000);
            value = pool.at(rank % int(pool.size()));
        } else if (spec.random) {
            // The game picks, nobody is asked: one of the options, with the game's own RNG. The draw is kept on the
            // spell like the name draw, so a replan or an undo plans the same pick again instead of drawing anew.
            if (!ctx.spell || !rng) {
                const QString reason = QStringLiteral("the server can't draw a random choice here; choose by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(source), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            // The link's place in the expanded chain is part of the key: a RepeatEach pass plans this link again,
            // and each planned invocation draws its own type or colour while a replan of one invocation reads the
            // kept draw.
            const QString shape = link.api + QLatin1Char('|') + spec.options.join(QLatin1Char(',')) + QLatin1Char('#') +
                                  QString::number(ctx.plannedLinkIndex);
            const int key = -(8000000 + int(qHash(shape) % 900000)); // negative: dice rolls count from 0
            const int rank = effectsupport::keptRandomRank(ctx.spell, key, 1000000);
            value = spec.options.value(rank % int(spec.options.size()));
        } else if (spec.open) {
            // N1: the player types the name; the server checked it against the library and the filter when it
            // took the answer (Server_Player::cmdPromptResponse) and kept the card's own name.
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickText;
            prompt.min = 1;
            prompt.max = 1;
            prompt.nameFilter = spec.validCards;
            prompt.responderId = spec.chooserId; // CHOOSE-DEFINED: the RepeatEach pass player answers
            prompt.text = !spec.promptText.isEmpty() ? spec.promptText
                                                     : QStringLiteral("Choose a card name for %1").arg(nameOf(source));
            if (spec.promptText.isEmpty() && !spec.validDescription.isEmpty()) {
                prompt.text += QStringLiteral(" (%1)").arg(spec.validDescription);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            value = keys.value(0).trimmed();
            const rules::CardScriptLibrary *library = ctx.library;
            if (!library ||
                rules::resolveTypedCardName(*library, value, spec.validCards).status != rules::NamedCardResult::Ok) {
                return QStringLiteral("the name chosen is not a card that can be named; choose by hand");
            }
        } else if (spec.options.size() == 1) {
            value = spec.options.first();
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.min = 1;
            prompt.max = spec.anyNumber ? int(spec.options.size()) : 1;
            prompt.responderId = spec.chooserId; // CHOOSE-DEFINED: the RepeatEach pass player answers
            prompt.text = isName    ? QStringLiteral("Choose a card name for %1").arg(nameOf(source))
                          : isColor ? QStringLiteral("Choose a color for %1").arg(nameOf(source))
                                    : QStringLiteral("Choose a type for %1").arg(nameOf(source));
            const QStringList offered =
                isName || isColor ? spec.options : ownTypesFirst(ctx.library, controller, spec.options);
            for (const QString &option : offered) {
                PromptOption o;
                o.key = option;
                o.label = option;
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            if (spec.anyNumber) {
                // Every colour once, in the order of the options (White, Blue, Black, Red, Green).
                QStringList ordered;
                for (const QString &option : spec.options) {
                    if (keys.contains(option)) {
                        ordered.append(option);
                    }
                }
                if (ordered.isEmpty() || ordered.size() != keys.size()) {
                    return QStringLiteral("the colors chosen are not on offer; choose by hand");
                }
                value = ordered.join(QLatin1Char(','));
            } else {
                value = keys.value(0);
            }
        }
        if (spellChoice) {
            if (isName) {
                if (!spec.open && !spec.options.contains(value)) {
                    return QStringLiteral("the name chosen is not on offer; choose by hand");
                }
                ctx.remembered->plannedChosenName = value; // nothing on the board changes and nothing outlives this
                if (randomName) {
                    out.effects.append(std::make_shared<RandomNameNotice>(source, controller, value));
                }
                out.counts = false;
                return {};
            }
            if (!spec.options.contains(value)) {
                return QStringLiteral("the %1 chosen is not on offer; choose by hand")
                    .arg(isColor ? QStringLiteral("color") : QStringLiteral("type"));
            }
            (isColor ? ctx.remembered->spellChosenColor : ctx.remembered->spellChosenType) = value;
            out.counts = false; // the choice alone changes nothing on the board, and nothing outlives the resolve
            return {};
        }
        // A name must be on the list; a colour answer may be several colours joined (OrColors$), checked above.
        if (isName && !spec.open && !spec.options.contains(value)) {
            return QStringLiteral("the name chosen is not on offer; choose by hand");
        }
        if (isName && ctx.remembered) {
            ctx.remembered->plannedChosenName = value; // E7: later links of this resolve read it as `NamedCard`
        }
        if (isName && (sourceGoneName || (ctx.remembered && ctx.sourcePermanent && ctx.isLeaving &&
                                          ctx.isLeaving(ctx.sourcePermanent)))) {
            // An earlier link of this chain sacrifices the source, or its cost already moved it off the battlefield,
            // so there is no permanent left to keep the name on: it lasts for this resolve only, like a spell's name
            // (The Heron Moon, The Stone Brain).
            if (!ctx.remembered) {
                return QStringLiteral("the chosen name can't be kept for this resolve; choose by hand");
            }
            if (!rules::chosenNameSpellReaderReasons(link, svars).isEmpty()) {
                return QStringLiteral(
                    "a later part of this effect reads the chosen name in a way the server can't give "
                    "it to; choose by hand");
            }
            if (randomName) {
                out.effects.append(std::make_shared<RandomNameNotice>(source, controller, value));
            }
            out.counts = false;
            return {};
        }
        if (!isName && ctx.remembered && ctx.sourcePermanent && ctx.spell && ctx.spell->isOfferedTrigger()) {
            // G11: an offered trigger plans its later links before the choice is stored on the source, so they read
            // the planned type or colour the way a spell's links do. The source still keeps it (ChooseEffect below).
            (isColor ? ctx.remembered->spellChosenColor : ctx.remembered->spellChosenType) = value;
        }
        out.effects.append(std::make_shared<ChooseEffect>(source, controller, isColor, value, isName, randomName));
        return {};
    }

    /// W19-14: ChooseNumber. The caster picks a whole number from the script's range (one option is taken without
    /// asking) and it is kept for the later links of this resolve, which read it as `Count$ChosenNumber`. Nothing on
    /// the board changes, so there is nothing to undo.
    QString planNumber(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(QStringLiteral("ChooseNumber"));
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        if (link.has(secretnumberexpand::markerParam())) {
            // SECRET-NUMBERS: everyone chose while the chain was expanded; this link only reveals the numbers.
            out.counts = false;
            QStringList revealed;
            for (const QString &each : link.param(secretnumberexpand::markerParam()).split(QLatin1Char(','))) {
                const Server_Player *player = findLivePlayer(ctx.game, each.section(QLatin1Char(':'), 0, 0).toInt());
                if (player) {
                    revealed.append(
                        QStringLiteral("%1: %2").arg(player->getPlayerName(), each.section(QLatin1Char(':'), 1, 1)));
                }
            }
            if (!ctx.caster) {
                return QStringLiteral("choose a number by hand");
            }
            out.effects.append(std::make_shared<RevealNumbersNotice>(
                ctx.caster->getPlayerId(), QStringLiteral("%1: the chosen numbers are %2.")
                                               .arg(nameOf(ctx.spell), revealed.join(QStringLiteral(", ")))));
            return {};
        }
        if (!check || !check->checkWithSvars || !check->checkWithSvars(link, false, svars).isEmpty() || !ctx.caster ||
            !ctx.remembered) {
            return QStringLiteral("choose a number by hand");
        }
        rules::ChooseNumberSpec spec = rules::ChooseNumberSpec::parse(link, svars);
        // J3: a bound that is an SVar, a count or X is read now, when the choice is made.
        const auto refuseBounds = [&](const QString &why) {
            const QString reason = QStringLiteral("choose a number by hand (%1)").arg(why);
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        if (spec.chooserRemembered && spec.chooserId < 0) {
            // CHOOSE-DEFINED: the script asks a remembered player, but no RepeatEach pass wrote one into the link.
            return refuseBounds(QStringLiteral("can't tell which player chooses"));
        }
        if (!spec.minExpr.isEmpty() && !effectsupport::evalAmount(spec.minExpr, ctx, &spec.min)) {
            return refuseBounds(QStringLiteral("can't work out the lowest number"));
        }
        if (!spec.maxExpr.isEmpty() && !effectsupport::evalAmount(spec.maxExpr, ctx, &spec.max)) {
            return refuseBounds(QStringLiteral("can't work out the highest number"));
        }
        if (!spec.minExpr.isEmpty() || !spec.maxExpr.isEmpty()) {
            if (spec.min < 0 || spec.max < 0 || spec.max < spec.min) {
                // Nothing to pay and nothing to choose from (a count of 0 gives max 0 = min 0 and is fine).
                return refuseBounds(QStringLiteral("the range %1 to %2 is empty").arg(spec.min).arg(spec.max));
            }
            if (spec.max - spec.min + 1 > rules::ChooseNumberSpec::kMaxOptions) {
                return refuseBounds(
                    QStringLiteral("the range %1 to %2 is too long to list").arg(spec.min).arg(spec.max));
            }
        }
        if (spec.unbounded && spec.min > rules::ChooseNumberSpec::kMaxFree) {
            return refuseBounds(QStringLiteral("the lowest number is above the highest free number"));
        }
        if (spec.random) {
            // RANDOM-PICKS: the server draws the number itself, nobody is asked (the range was checked above).
            // The draw is kept on the spell like the name and type draws, so a replan after another link's
            // prompt, or an undo and redo, plans the same number again instead of drawing anew.
            if (spec.unbounded) {
                // #1925: an unbounded range is kMaxFree, the engine's free-number limit rather than a card rule;
                // a random draw from it would be arbitrary, so the choice stays manual.
                return refuseBounds(QStringLiteral("a random number has no bounds to draw from"));
            }
            if (!ctx.spell || !rng) {
                return refuseBounds(QStringLiteral("the server can't draw a random number here"));
            }
            // The script's own bounds rather than the evaluated range (a computed bound can change between
            // plans), plus the link's place in the expanded chain so two identical random links draw separately.
            const QString shape = link.api + QLatin1Char('|') + link.param(QStringLiteral("Min")) + QLatin1Char('-') +
                                  link.param(QStringLiteral("Max")) + QLatin1Char('#') +
                                  QString::number(ctx.plannedLinkIndex);
            const int key = -(9000000 + int(qHash(shape) % 900000)); // negative: dice rolls count from 0
            std::optional<int> drawn = ctx.spell->getRolledResult(key);
            if (!drawn) {
                drawn = int(rng->rand(spec.min, spec.max)); // kMaxFree is the top of an unbounded range
                ctx.spell->setRolledResult(key, *drawn);
            }
            const int value = *drawn;
            ctx.remembered->chosenNumber = value;
            // RememberChosen$ / RememberHighest$: the chosen number is also a remembered number
            // (`Count$RememberedNumber`); with one chooser the highest is the chosen one.
            if (link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True") ||
                link.param(QStringLiteral("RememberHighest")).trimmed() == QLatin1String("True")) {
                ctx.remembered->amount = value;
                ctx.remembered->produced = true;
            }
            out.counts = false;
            return {};
        }
        if (!spec.chooserDefined.isEmpty()) {
            // A single named player (the enchanted permanent's controller) chooses; refuse unless exactly one is found.
            const QList<Server_Player *> choosers =
                ctx.definedPlayers && ctx.game ? ctx.definedPlayers(spec.chooserDefined) : QList<Server_Player *>();
            if (choosers.size() != 1 || choosers.first()->getConceded()) {
                return refuseBounds(QStringLiteral("can't tell which player chooses"));
            }
            spec.chooserId = choosers.first()->getPlayerId();
        }
        const bool keepOnSource = rules::ChooseNumberSpec::keptOnSource(link, svars);
        if (keepOnSource) {
            // Checked before anyone is asked: the number is kept on the source permanent, which must still be on the
            // battlefield (a QPointer stays set after the card moves zones).
            const Server_Card *source = ctx.sourcePermanent;
            if (!source || !source->getZone() || source->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                (ctx.isLeaving && ctx.isLeaving(source))) {
                return refuseBounds(QStringLiteral("the source is not on the battlefield to keep the number"));
            }
        }
        int value = spec.min;
        if (spec.unbounded) {
            // Q3b2: no bounds: any non-negative whole number, asked as one free amount (a whole number only: the
            // answer is a protocol integer, and anything outside 0..kMaxFree changes nothing).
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickAmounts;
            prompt.min = qMax(0, spec.min);
            prompt.max = rules::ChooseNumberSpec::kMaxFree;
            prompt.responderId = spec.chooserId; // CHOOSE-DEFINED: the RepeatEach pass player answers
            const QString title = link.param(QStringLiteral("ListTitle")).trimmed();
            prompt.text = !title.isEmpty() ? title : QStringLiteral("Choose a number for %1").arg(nameOf(ctx.spell));
            PromptOption o;
            o.key = QStringLiteral("number");
            o.label = !title.isEmpty() ? title : QStringLiteral("Number");
            o.max = rules::ChooseNumberSpec::kMaxFree;
            prompt.options.append(o);
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            bool ok = false;
            value = keys.value(0).toInt(&ok);
            if (!ok || keys.size() != 1 || value < prompt.min || value > rules::ChooseNumberSpec::kMaxFree) {
                return QStringLiteral("the number chosen is not a whole number from %1 up; choose by hand")
                    .arg(prompt.min);
            }
        } else if (spec.max > spec.min) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.min = 1;
            prompt.max = 1;
            prompt.responderId = spec.chooserId; // CHOOSE-DEFINED: the RepeatEach pass player answers
            const QString title = link.param(QStringLiteral("ListTitle")).trimmed();
            prompt.text = !title.isEmpty() ? title : QStringLiteral("Choose a number for %1").arg(nameOf(ctx.spell));
            for (int n = spec.min; n <= spec.max; ++n) {
                PromptOption o;
                o.key = QString::number(n);
                o.label = o.key;
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            bool ok = false;
            value = keys.value(0).toInt(&ok);
            if (!ok || value < spec.min || value > spec.max) {
                return QStringLiteral("the number chosen is not on offer; choose by hand");
            }
        }
        ctx.remembered->chosenNumber = value;
        // RememberChosen$ / RememberHighest$: the chosen number is also a remembered number
        // (`Count$RememberedNumber`); with one chooser the highest is the chosen one.
        if (link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True") ||
            link.param(QStringLiteral("RememberHighest")).trimmed() == QLatin1String("True")) {
            ctx.remembered->amount = value;
            ctx.remembered->produced = true;
        }
        if (keepOnSource) {
            // Nothing later in the chain reads the number: the source permanent keeps it for its statics.
            out.effects.append(std::make_shared<KeepChosenNumberEffect>(ctx.sourcePermanent, value));
            return {};
        }
        out.counts = false; // a choice alone changes nothing on the board
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *card = table ? table->getCard(step.cardId) : nullptr;
        if (!card) {
            return QStringLiteral("a permanent that made a choice is no longer on the battlefield");
        }
        if (card->chosenSummary() != step.data.value(kAfter).toString()) {
            return QStringLiteral("the choice made for %1 has been changed since").arg(nameOf(card));
        }
        if (step.data.contains(kNumber) &&
            card->getChosenNumber().value_or(-1) != step.data.value(kNumberAfter).toInt()) {
            return QStringLiteral("the number chosen for %1 has been changed since").arg(nameOf(card));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        card->setChosenType(step.data.value(kType).toString());
        card->setChosenColor(step.data.value(kColor).toString());
        card->setChosenName(step.data.value(kName).toString());
        card->setChosenNames(step.data.value(kNames).toStringList());
        if (step.data.contains(kNumber)) {
            const int number = step.data.value(kNumber).toInt();
            card->setChosenNumber(number < 0 ? std::nullopt : std::optional<int>(number),
                                  step.data.value(kNumberSecret).toBool());
            serverrules::invalidateActiveEvalCache(game);
        }
        if (step.data.contains(kParity)) {
            card->setChosenParity(step.data.value(kParity).toString());
            card->setChosenParitySequence(step.data.value(kParitySequence).toULongLong());
            serverrules::invalidateActiveEvalCache(game);
        }
        if (step.data.contains(kMode)) {
            card->setChosenMode(step.data.value(kMode).toString());
            serverrules::invalidateActiveEvalCache(game);
        }
        p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAnnotation,
                             step.data.value(kBeforeNote).toString());
    }
};

const QString kDirectionFamily = QStringLiteral("ChooseDirection");

/// CHOOSE-DIRECTION: asks the caster for left or right (CR 101.4: turn order starts out going left) and notes it for
/// the later links of this resolve. Nothing on the board or in the turn order changes, so there is nothing to undo.
class ChooseDirectionHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kDirectionFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseDirection")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(kDirectionFamily);
        // The choice is kept only by the offered trigger itself being one that keeps it for a static of the face, the
        // same per-trigger test the support check uses.
        rules::TriggerScope scope;
        const rules::CardFace *face =
            ctx.library && ctx.sourcePermanent ? serverrules::faceOf(*ctx.library, ctx.sourcePermanent) : nullptr;
        scope.keepsDirection = ctx.sourcePermanent && ctx.spell && ctx.spell->isOfferedTrigger() && face &&
                               rules::offeredTriggerKeepsDirection(*face, ctx.spell->getOfferedTrigger());
        if (!check || !check->checkWithScope || !check->checkWithScope(link, false, ctx.svars, scope).isEmpty() ||
            !ctx.caster || !ctx.remembered) {
            return QStringLiteral("choose a direction by hand");
        }
        if (link.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
            const Server_Card *source = ctx.sourcePermanent;
            if (!source || !source->getZone() || source->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
                (ctx.isLeaving && ctx.isLeaving(source))) {
                return QStringLiteral("the source is not on the battlefield to keep the direction");
            }
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose left or right");
        PromptOption left;
        left.key = QStringLiteral("left");
        left.label = QStringLiteral("Left");
        PromptOption right;
        right.key = QStringLiteral("right");
        right.label = QStringLiteral("Right");
        prompt.options = {left, right};
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {};
        }
        ctx.remembered->chosenRight = keys.value(0) == right.key;
        if (link.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
            // The check only lets a closing link through when the source keeps the choice for its statics. The link
            // changes state (the stored direction), so it counts as a change and out.counts stays true.
            out.effects.append(
                std::make_shared<KeepChosenDirectionEffect>(ctx.sourcePermanent, *ctx.remembered->chosenRight));
            return {};
        }
        out.counts = false; // a choice alone changes nothing on the board
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

const QString kEvenOddFamily = QStringLiteral("ChooseEvenOdd");

/// CHOOSE-EVEN-ODD: asks the caster for odd or even and notes it for the later links of this resolve (a mass move or
/// destroy reading `cmcChosenEvenOdd`). Nothing on the board changes, so there is nothing to undo.
class ChooseEvenOddHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kEvenOddFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseEvenOdd")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(kEvenOddFamily);
        if (!check || !check->checkWithSvars || !check->checkWithSvars(link, false, ctx.svars).isEmpty() ||
            !ctx.caster || !ctx.remembered) {
            return QStringLiteral("choose odd or even by hand");
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose odd or even");
        PromptOption odd;
        odd.key = QStringLiteral("odd");
        odd.label = QStringLiteral("Odd");
        PromptOption even;
        even.key = QStringLiteral("even");
        even.label = QStringLiteral("Even");
        prompt.options = {odd, even};
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            return {};
        }
        ctx.remembered->chosenEvenOdd = keys.value(0) == even.key;
        out.counts = false; // a choice alone changes nothing on the board
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

const QString kStateFamily = QStringLiteral("ChosenState");
const QString kKind = QStringLiteral("kind"); // F3-3: a CardStateEffect::Kind
const QString kBefore = QStringLiteral("before");
const QString kBeforePlayers = QStringLiteral("beforePlayers");
const QString kBeforeKnown = QStringLiteral("beforeKnown");
const QString kOnStack = QStringLiteral("onStack"); // the source is a spell keeping players

/// CHOSEN-STATE: records the chosen (replacing the old ones), imprinted (added) or remembered (F3-3: per
/// RememberMode) cards on @p source, a permanent still on the battlefield when the plan runs. Undo puts the previous
/// cards (and, for remembered, players and the known flag) back.
class CardStateEffect : public PlannedEffect
{
public:
    enum Kind
    {
        Chosen,
        Imprinted,
        Remembered,
        ChosenPlayer
    };

    CardStateEffect(Server_Card *_source,
                    Kind _kind,
                    QList<Server_Card *> _cards,
                    bool _skipUnmoved = false,
                    QList<int> _players = {},
                    effecthandlers::RememberMode _mode = effecthandlers::RememberMode::Append)
        : source(_source), kind(_kind), cards(std::move(_cards)), skipUnmoved(_skipUnmoved),
          players(std::move(_players)), mode(_mode)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = source->getZone();
        auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        // A spell on the stack keeps players (never cards) its own cast trigger named; it loses them when it moves.
        const bool spellPlayers =
            zone && kind == Remembered && cards.isEmpty() && zone->getName() == QLatin1String(ZoneNames::STACK);
        if (!controller || (zone->getName() != QLatin1String(ZoneNames::TABLE) && !spellPlayers)) {
            return; // the source left the battlefield: a new object keeps nothing
        }
        if (kind == ChosenPlayer) {
            ResolveUndoStep undo;
            undo.kind = ResolveUndoStep::Handler;
            undo.handler = kStateFamily;
            undo.playerId = controller->getPlayerId();
            undo.cardId = source->getId();
            undo.data.insert(kKind, static_cast<int>(kind));
            undo.data.insert(kBeforeKnown, source->getChosenPlayerId());
            source->setChosenPlayerId(players.value(0, -1));
            serverrules::invalidateActiveEvalCache(controller->getGame());
            undoSteps.append(undo);
            return;
        }
        const QList<Server_Card *> before = kind == Imprinted    ? source->getImprintedCards()
                                            : kind == Remembered ? source->getRememberedCards()
                                                                 : source->getChosenCards();
        const QList<int> beforePlayers = source->getRememberedPlayers();
        const bool beforeKnown = source->isRememberedKnown();
        const bool removes = mode == effecthandlers::RememberMode::Remove;
        const bool keepsBefore =
            !removes && (kind == Imprinted || (kind == Remembered && mode == effecthandlers::RememberMode::Append));
        QList<Server_Card *> after = keepsBefore ? before : QList<Server_Card *>();
        QList<int> afterPlayers =
            !removes && mode == effecthandlers::RememberMode::Append ? beforePlayers : QList<int>();
        bool afterKnown = !removes && mode == effecthandlers::RememberMode::Append ? beforeKnown : true;
        if (removes) {
            // ForgetObjects$: the named objects leave the set; the rest stays as it was.
            after = before;
            afterPlayers = beforePlayers;
            afterKnown = beforeKnown;
            for (Server_Card *card : cards) {
                after.removeAll(card);
            }
            for (int id : players) {
                afterPlayers.removeAll(id);
            }
        }
        bool added = false;
        for (Server_Card *card : cards) {
            if (removes) {
                break;
            }
            if (kind == Remembered && mode == effecthandlers::RememberMode::Clear) {
                break;
            }
            // a card still in a library did not move (the look that was to move it was skipped): imprint nothing
            if (skipUnmoved && (!card->getZone() || card->getZone()->getName() == QLatin1String(ZoneNames::DECK))) {
                continue;
            }
            if (!after.contains(card)) {
                after.append(card);
                added = true;
            }
        }
        if (skipUnmoved && !added) {
            return;
        }
        if (kind == Imprinted) {
            source->setImprintedCards(after);
        } else if (kind == Remembered) {
            if (!removes && mode != effecthandlers::RememberMode::Clear) { // Clear empties the players too
                for (int id : players) {
                    if (!afterPlayers.contains(id)) {
                        afterPlayers.append(id);
                    }
                }
            }
            source->setRemembered(after, afterPlayers, afterKnown);
        } else {
            source->setChosenCards(after);
        }
        serverrules::invalidateActiveEvalCache(controller->getGame());
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kStateFamily;
        step.playerId = controller->getPlayerId();
        step.cardId = source->getId();
        step.data.insert(kKind, static_cast<int>(kind));
        step.data.insert(kBefore, cardRefs(before));
        QStringList playerIds;
        for (int id : beforePlayers) {
            playerIds.append(QString::number(id));
        }
        step.data.insert(kBeforePlayers, playerIds);
        step.data.insert(kBeforeKnown, beforeKnown);
        if (spellPlayers) {
            step.data.insert(kOnStack, true);
        }
        undoSteps.append(step);
    }

    void finish() override
    {
        if (kind == Imprinted && mode != effecthandlers::RememberMode::Remove && source->getZone()) {
            source->rerecordImprintedCards(cards);
        }
    }

private:
    Server_Card *source;
    Kind kind;
    QList<Server_Card *> cards;
    bool skipUnmoved = false;
    QList<int> players;
    effecthandlers::RememberMode mode;
};

/// CHOOSE-REVEAL: `Reveal$ True` on a ChooseCard link: the chosen cards are shown to every player (a pick from a
/// hidden zone would otherwise stay private). Nothing moves, so there is nothing to undo.
class RevealChosenEffect : public PlannedEffect
{
public:
    explicit RevealChosenEffect(QList<Server_Card *> _cards) : cards(std::move(_cards))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        for (Server_Card *card : cards) {
            Server_CardZone *zone = card ? card->getZone() : nullptr;
            auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!holder) {
                continue;
            }
            // A hidden zone is addressed by position on the wire (as the pick prompt does); a public one by id.
            const bool hidden = zone->getType() == ServerInfo_Zone::HiddenZone;
            holder->revealCards(zone, {card}, {hidden ? int(zone->getCards().indexOf(card)) : card->getId()}, false, -1,
                                false, ges);
        }
    }

private:
    QList<Server_Card *> cards;
};

/// What a set constraint reads of a candidate @p card.
rules::CardFacts factsInPlay(const EffectPlanContext &ctx, const Server_Card *card)
{
    const Server_Card *source = ctx.sourcePermanent;
    return serverrules::factsOf(*ctx.library, card, card->getZone()->getPlayer() == ctx.caster, card == source, false,
                                source);
}

/// CHOSEN-STATE: ChooseCard of permanents (rules::ChooseCardSpec). The caster picks among the battlefield permanents
/// matching `Choices$` (nothing is asked when the choice is forced). Later links of the resolve read the cards as
/// `Defined$ ChosenCard`; they are also kept on the source permanent, as are imprinted ones (`ImprintChosen$`).
class ChooseCardHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kStateFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseCard")};
    }

    /// Q3b2: `DefinedCards$ Targeted` on a link with several card targets ("choose two target creatures") reads all of
    /// them; a player-chooser form with several arrows is refused in plan().
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        rules::ChooseCardSpec spec = rules::ChooseCardSpec::parse(link, svars);
        // Without Choices$ every card in the zone is on offer (Forge's fallback).
        rules::ValidSelector selector = rules::ValidSelector::parse(
            spec.choices.isEmpty() ? QStringLiteral("Card") : spec.choices, true, true, false, true);
        const bool fromDefined = !spec.definedCards.isEmpty();
        // TRIGGER-POOL: `DefinedCards$ TriggeredAttackers|TriggeredBlockers|TriggeredCards|...`: the objects of the
        // event that set the trigger off, read by the shared Defined resolver from the offer's record.
        const rules::DefinedSpec definedPool =
            fromDefined ? rules::DefinedSpec::parse(spec.definedCards) : rules::DefinedSpec();
        const bool triggerPool = fromDefined && definedPool.isEventObject();
        if (!spec.reasons.isEmpty() || (!fromDefined && !selector.isSupported()) || !ctx.library || !ctx.caster ||
            !ctx.remembered) {
            return QStringLiteral("this ChooseCard can't be done by the server; choose by hand");
        }
        // Q1a: `cmcEQX` style tests read X from the ability's SVar when the choice resolves.
        if (!fromDefined) {
            if (const QString bad = effectsupport::bindSelectorX(selector, spec.choices, ctx); !bad.isEmpty()) {
                return bad;
            }
        }
        // Q3b2: the cards a link targeted: its own arrows, or the parent link's.
        const QList<EffectTarget> &definedFrom = spec.ownTargets ? ctx.targets : ctx.parentTargets;
        if (fromDefined && definedFrom.isEmpty() && !triggerPool) {
            if (!link.has(QStringLiteral("TargetMin")) ||
                link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                return {}; // nothing was targeted and none was required: choose nothing
            }
            const QString reason = QStringLiteral("no cards were targeted to choose from; choose by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (spec.targetedChooser && ctx.targets.size() > 1) {
            return QStringLiteral("this ChooseCard names several players to ask; choose by hand");
        }
        if (spec.random && (!ctx.spell || !rng)) {
            const QString reason = QStringLiteral("the server can't draw a random choice here; choose by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (!spec.amountExpr.isEmpty()) {
            int amount = 0;
            if (!effectsupport::evalAmount(spec.amountExpr, ctx, &amount)) {
                const QString reason = QStringLiteral("can't work out how many cards to choose; choose by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, {});
                return reason;
            }
            spec.amount = qMax(amount, 0);
            if (spec.amount == 0) {
                return {}; // choose none: nothing is remembered
            }
            if (spec.minAmount > spec.amount) {
                spec.minAmount = spec.amount;
            }
        }
        Server_Card *source = ctx.sourcePermanent;
        const bool sourceOnTable =
            source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        if (spec.imprintChosen && !sourceOnTable) {
            return QStringLiteral("the permanent to imprint on is not on the battlefield; choose by hand");
        }
        // Who chooses: the caster, the RepeatEach player, or every player `Defined$` names, each in turn order from
        // the active player and each answering their own prompt.
        QList<Server_Player *> choosers;
        if (!spec.chooserDefined.isEmpty()) {
            if (!ctx.definedPlayers || !ctx.game) {
                return QStringLiteral("this ChooseCard can't be done by the server; choose by hand");
            }
            if (spec.chooserDefined == QLatin1String("ParentTarget")) {
                // H10a: the chain's targeted player, from the parent link's arrows.
                for (const EffectTarget &each : ctx.parentTargets) {
                    Server_Player *who = each.card ? each.controller : each.player;
                    if (who && !who->getConceded() && !choosers.contains(who)) {
                        choosers.append(who);
                    }
                }
            } else {
                choosers = ctx.definedPlayers(spec.chooserDefined);
            }
            const rules::PlayerSpec::Kind chooserKind = rules::PlayerSpec::parse(spec.chooserDefined).kind;
            if (choosers.isEmpty() && chooserKind == rules::PlayerSpec::Kind::TargetedController) {
                // Q3b2: several targets of one controller ("two target creatures controlled by the same player")
                // have no single targeted controller in the context; their common controller chooses.
                Server_Player *only = nullptr;
                bool same = !definedFrom.isEmpty();
                for (const EffectTarget &each : definedFrom) {
                    Server_Player *who = each.card ? each.controller : nullptr;
                    same = same && who && (!only || only == who);
                    only = who ? who : only;
                }
                if (same && only && !only->getConceded()) {
                    choosers.append(only);
                }
            }
            // Every player form but "each player" / "each opponent" needs something the resolve may lack (a
            // trigger's player, the target's controller, a remembered player...). Asking nobody would silently do
            // nothing, so refuse instead.
            if (choosers.isEmpty() && chooserKind != rules::PlayerSpec::Kind::Each &&
                chooserKind != rules::PlayerSpec::Kind::Opponents) {
                const QString reason = QStringLiteral("no player was found to choose a card; choose by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            for (int i = 0; i < choosers.size(); ++i) {
                if (choosers.at(i)->getPlayerId() == ctx.game->getActivePlayer()) {
                    std::rotate(choosers.begin(), choosers.begin() + i, choosers.end());
                    break;
                }
            }
            // StartingWith$: the script names who answers first ("starting with you", "starting with the opponent");
            // the others follow in turn order. It overrides the active-player order above.
            if (!spec.startingWith.isEmpty() && choosers.size() > 1) {
                const bool you = spec.startingWith == QLatin1String("You");
                int start = -1;
                for (int i = 0; i < choosers.size(); ++i) {
                    if ((choosers.at(i) == ctx.caster) == you) {
                        start = i;
                        break;
                    }
                }
                if (start > 0) {
                    std::rotate(choosers.begin(), choosers.begin() + start, choosers.end());
                }
            }
        } else if (spec.targetedChooser) {
            // "target opponent chooses": the player the caster's arrow names answers.
            if (!ctx.targeted || !ctx.targetPlayer) {
                const QString reason = QStringLiteral("no player was targeted to choose a card; choose by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            choosers.append(ctx.targetPlayer);
        } else {
            choosers.append(nullptr);
        }
        QList<Server_Card *> chosen;
        for (Server_Player *chooserPlayer : choosers) {
            const int chooserId = chooserPlayer ? chooserPlayer->getPlayerId() : spec.chooserId;
            // `ControlledByPlayer$ Left|Right`: the chooser's neighbour at the table (the seat after it for Left,
            // before it for Right), so each chooser reads that player's cards. Reversing the turn order does not
            // move the seats; without a seat order the neighbour is refused, never guessed by player id.
            Server_Player *relative = nullptr;
            if (!spec.controlledByRelative.isEmpty()) {
                Server_Player *from = chooserPlayer ? chooserPlayer : ctx.caster;
                const QString reason =
                    QStringLiteral("can't read the seat order to find the chooser's neighbour; choose by hand");
                if (!from || !ctx.game || !ctx.game->hasSeatOrder()) {
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                    return reason;
                }
                const int step = spec.controlledByRelative == QLatin1String("Right") ? Server_Game::SEAT_STEP_RIGHT
                                                                                     : Server_Game::SEAT_STEP_LEFT;
                const QList<int> seats = ctx.game->seatsFrom(from->getPlayerId(), step);
                if (seats.isEmpty()) {
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                    return reason;
                }
                const int neighbourId = seats.first() == from->getPlayerId()
                                            ? (seats.size() > 1 ? seats.at(1) : from->getPlayerId())
                                            : seats.first();
                for (Server_Player *candidate : ctx.players) {
                    if (candidate && candidate->getPlayerId() == neighbourId) {
                        relative = candidate;
                        break;
                    }
                }
                if (!relative) {
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                    return reason;
                }
            }
            QList<Server_Card *> candidates;
            QList<rules::ValidSelector> categories; // `ChooseEach$`
            for (const QString &category : spec.each) {
                categories.append(rules::ValidSelector::parse(category));
            }
            QList<QList<Server_Card *>> byCategory(categories.size());
            // The player answering this pass: the caster, or the RepeatEach player written into the link.
            Server_Player *passChooser = ctx.caster;
            if (chooserId >= 0) {
                passChooser = nullptr;
                for (Server_Player *player : ctx.players) {
                    if (player->getPlayerId() == chooserId) {
                        passChooser = player;
                    }
                }
            }
            // PLAY-EXILE: `ChoiceZone$ Exile` reads face-up exiled cards, or the cards this resolve remembered. Those
            // may still be where an earlier link is about to exile them from, since nothing has moved while the plan is
            // made.
            QList<Server_Card *> pool;
            if (spec.fromRemembered || spec.forgetOthers) {
                if (!ctx.remembered->produced) {
                    return QStringLiteral("this choice reads cards remembered by another resolve; choose by hand");
                }
            }
            if (fromDefined) {
                if (spec.definedCards == QLatin1String("ExiledWith")) {
                    // EXILED-WITH: the cards the source exiled that are still in exile, in zone order (the shared
                    // reader hands them back as a set).
                    QSet<const Server_Card *> exiled;
                    const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiled);
                    if (!reason.isEmpty()) {
                        return reason;
                    }
                    for (Server_Player *player : ctx.players) {
                        Server_CardZone *zone = player->getZones().value(ZoneNames::EXILE);
                        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                            if (exiled.contains(card) && !pool.contains(card)) {
                                pool.append(card);
                            }
                        }
                    }
                } else if (triggerPool) {
                    // TRIGGER-POOL: the event's objects, wherever they are now; the resolver applies the form's
                    // selector (a filtered batch keeps only the matching cards).
                    QList<EffectTarget> named;
                    const QString reason = definedresolver::resolveCardsAnywhere(definedPool, ctx, named);
                    if (!reason.isEmpty()) {
                        return reason;
                    }
                    for (const EffectTarget &each : named) {
                        if (each.card && !pool.contains(each.card)) {
                            pool.append(each.card);
                        }
                    }
                } else {
                    // The targeted cards, read in the zones `ChoiceZone$` names (the battlefield by default; a
                    // graveyard pool reads the targeted cards as they are there), or wherever TgtZone$ says.
                    const auto inPoolZone = [&spec](const Server_Card *card) {
                        const Server_CardZone *zone = card ? card->getZone() : nullptr;
                        if (!zone) {
                            return false;
                        }
                        for (const QString &forge : spec.zones) {
                            const QString name = forge == QLatin1String("Graveyard") ? QString(ZoneNames::GRAVE)
                                                 : forge == QLatin1String("Exile")   ? QString(ZoneNames::EXILE)
                                                 : forge == QLatin1String("Hand")    ? QString(ZoneNames::HAND)
                                                 : forge == QLatin1String("Library") ? QString(ZoneNames::DECK)
                                                 : forge == QLatin1String("Command") ? QString(ZoneNames::COMMAND)
                                                                                     : QString(ZoneNames::TABLE);
                            if (zone->getName() == name) {
                                return true;
                            }
                        }
                        return false;
                    };
                    for (const EffectTarget &each : definedFrom) {
                        if (each.card && (spec.targetZoneChoice || inPoolZone(each.card)) &&
                            !pool.contains(each.card)) {
                            pool.append(each.card);
                        }
                    }
                }
            } else if (spec.fromRemembered && !spec.library) {
                pool = ctx.remembered->cards;
            } else {
                // Every `ChoiceZone$` entry of the link, in script order: the battlefield by default, or a list
                // such as `Hand,Graveyard` or `Command,Battlefield`.
                for (const QString &zoneName : spec.zones) {
                    if (zoneName == QLatin1String("Library")) {
                        // Q3b1: the cards of a library: the ones this resolve remembered that are still there, or
                        // every card. A random pick is drawn by the server, so nobody is shown the library: it may
                        // read the library of the player a controller word names (the chooser's own, a neighbour's,
                        // the remembered one) or every library when the selector's controller words decide
                        // (`OppCtrl`, `TargetedPlayerOwn`...). Otherwise the selector only matches a revealed subset
                        // and the caster's library is read.
                        QList<Server_Player *> holders;
                        if (!spec.random) {
                            holders = {ctx.caster};
                        } else if (relative) {
                            holders = {relative};
                        } else if (spec.chooserCards) {
                            holders = {passChooser};
                        } else if (spec.ofRememberedPlayer && spec.controllerId >= 0) {
                            holders = {findLivePlayer(ctx.game, spec.controllerId)};
                        } else {
                            holders = ctx.players;
                        }
                        for (Server_Player *holder : holders) {
                            Server_CardZone *deck = holder ? holder->getZones().value(ZoneNames::DECK) : nullptr;
                            if (!deck) {
                                const QString reason =
                                    QStringLiteral("the chooser's library can't be found; choose by hand");
                                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell),
                                                       {}, link.api, reason, QStringLiteral("resolve"));
                                return reason;
                            }
                            if (spec.fromRemembered) {
                                for (Server_Card *card : ctx.remembered->cards) {
                                    if (card && card->getZone() == deck && !pool.contains(card)) {
                                        pool.append(card);
                                    }
                                }
                            } else {
                                for (Server_Card *card : deck->getCards()) {
                                    if (!pool.contains(card)) {
                                        pool.append(card);
                                    }
                                }
                            }
                        }
                        continue;
                    }
                    if (zoneName == QLatin1String("Hand")) {
                        // the chooser's own hand (the caster, or the player who chooses this pass)
                        Server_CardZone *zone = passChooser ? passChooser->getZones().value(ZoneNames::HAND) : nullptr;
                        if (!zone) {
                            return QStringLiteral("the chooser's hand can't be found; choose by hand");
                        }
                        for (Server_Card *card : zone->getCards()) {
                            if (!pool.contains(card)) {
                                pool.append(card);
                            }
                        }
                        if (ctx.plannedDrawn) {
                            // PROMPT-AFTER: cards an earlier Draw link of this plan will have put in the hand when
                            // this link runs (a Cost$ Draw), still on top of the library while the plan is made.
                            for (Server_Card *card : ctx.plannedDrawn->value(passChooser)) {
                                if (!pool.contains(card)) {
                                    pool.append(card);
                                }
                            }
                        }
                        continue;
                    }
                    if (zoneName == QLatin1String("Sideboard")) {
                        // OUTSIDE-THE-GAME: the chooser's own sideboard, shown only to the chooser.
                        Server_CardZone *zone =
                            passChooser ? passChooser->getZones().value(ZoneNames::SIDEBOARD) : nullptr;
                        if (!zone) {
                            return QStringLiteral("the chooser's sideboard can't be found; choose by hand");
                        }
                        for (Server_Card *card : zone->getCards()) {
                            if (!pool.contains(card)) {
                                pool.append(card);
                            }
                        }
                        continue;
                    }
                    const QString name = zoneName == QLatin1String("Graveyard") ? QString(ZoneNames::GRAVE)
                                         : zoneName == QLatin1String("Exile")   ? QString(ZoneNames::EXILE)
                                         : zoneName == QLatin1String("Command") ? QString(ZoneNames::COMMAND)
                                                                                : QString(ZoneNames::TABLE);
                    for (Server_Player *player : ctx.players) {
                        if (spec.ofRememberedPlayer && player->getPlayerId() != spec.controllerId) {
                            continue;
                        }
                        if (spec.chooserCards &&
                            player->getPlayerId() != (chooserId >= 0 ? chooserId : ctx.caster->getPlayerId())) {
                            continue;
                        }
                        if (relative && player != relative) {
                            continue;
                        }
                        if (Server_CardZone *zone = player->getZones().value(name)) {
                            for (Server_Card *card : zone->getCards()) {
                                if (!serverrules::exists(card) ||
                                    (zoneName == QLatin1String("Exile") && card->getFaceDown())) {
                                    continue;
                                }
                                if (!pool.contains(card)) {
                                    pool.append(card);
                                }
                            }
                        }
                    }
                }
            }
            const bool readsExiledWithSource = spec.choices.contains(QLatin1String("ExiledWithSource"));
            QSet<const Server_Card *> exiledWithSource;
            bool exiledWithLoaded = false;
            for (Server_Card *card : pool) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *player = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!player || zone->getName() == QLatin1String(ZoneNames::STACK)) {
                    continue;
                }
                if (!spec.exile && !spec.library && ctx.isLeaving && ctx.isLeaving(card)) {
                    continue;
                }
                if (fromDefined) {
                    candidates.append(card); // already the targeted cards: no selector to read
                    continue;
                }
                if (spec.exile && card->getFaceDown()) {
                    return QStringLiteral("a face-down card can't be chosen automatically; choose by hand");
                }
                const bool attachedTo = source && source->getParentCard() == card;
                rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, card, player == ctx.caster, card == source, attachedTo, source);
                facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
                facts.controlledByTarget = ctx.targetPlayer == player;
                // `Defined$ Player.IsRemembered` / `ChoiceController$ Remembered`: the player an earlier effect
                // remembered, whose creatures `ControlledBy Remembered` names. `ChoiceOwner$` names the same player
                // for the owner-based words (`RememberedPlayerOwn`).
                const int rememberedId =
                    spec.chooserId >= 0 ? spec.chooserId : (spec.ownerId >= 0 ? spec.ownerId : spec.controllerId);
                if (rememberedId >= 0) {
                    facts.rememberedPlayerKnown = true;
                    facts.rememberedPlayerIds = {rememberedId};
                    facts.controlledByRememberedPlayer = player->getPlayerId() == rememberedId;
                }
                // `IsRemembered`: the cards this resolve remembered, wherever the candidate is (a battlefield
                // permanent can be remembered too).
                facts.rememberedKnown = ctx.remembered->produced;
                facts.isRemembered = ctx.remembered->cards.contains(card);
                // `IsImprinted`: the cards an earlier link of this resolve imprinted (a PeekAndReveal's
                // `ImprintRevealed$`), or that the source permanent keeps.
                facts.imprintedKnown = true;
                facts.isImprinted = definedresolver::isImprinted(ctx, card);
                if (zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                    facts.offBattlefield = true; // `Permanent` must not match an instant in hand
                    facts.ownerKnown = true;     // outside the battlefield the zone's player owns the card
                    facts.youOwn = player == ctx.caster;
                } else if (card->getOwnerPlayerId() >= 0) {
                    // OWNED-BY: the owner is recorded on the permanent, and the caster is who "you" is here.
                    facts.ownerKnown = true;
                    facts.ownerId = card->getOwnerPlayerId();
                    facts.youOwn = facts.ownerId == ctx.caster->getPlayerId();
                }
                if (ctx.plannedDrawn && ctx.plannedDrawn->value(player).contains(card)) {
                    // A card an earlier Draw link will draw: it is in the hand, drawn this turn, once that link runs.
                    facts.offBattlefield = true;
                    facts.drawnKnown = true;
                    facts.drawnThisTurn = true;
                }
                // t8-590: `Card.ExiledWithSource` names the cards the source exiled that are still in exile.
                if (readsExiledWithSource) {
                    if (!exiledWithLoaded) {
                        if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiledWithSource);
                            !reason.isEmpty()) {
                            return reason;
                        }
                        exiledWithLoaded = true;
                    }
                    facts.exiledWithSourceKnown = true;
                    facts.exiledWithSource = exiledWithSource.contains(card);
                }
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; choose by hand")
                        .arg(nameOf(card), spec.choices);
                }
                if (m == rules::Match::Yes) {
                    if (spec.ownerId >= 0) {
                        if (card->getOwnerPlayerId() < 0) {
                            return QStringLiteral("can't tell who owns %1; choose by hand").arg(nameOf(card));
                        }
                        if (card->getOwnerPlayerId() != spec.ownerId) {
                            continue;
                        }
                    }
                    candidates.append(card);
                    for (int i = 0; i < categories.size(); ++i) {
                        const rules::Match in = categories.at(i).matches(facts);
                        if (in == rules::Match::Unknown) {
                            return QStringLiteral("can't tell whether %1 is %2; choose by hand")
                                .arg(nameOf(card), spec.each.at(i));
                        }
                        if (in == rules::Match::Yes) {
                            byCategory[i].append(card);
                        }
                    }
                }
            }
            if (spec.targetZoneChoice) {
                // The link's targets already are the choice: nothing is asked again (Command the Dreadhorde).
                for (Server_Card *card : pool) {
                    if (!chosen.contains(card)) {
                        chosen.append(card);
                    }
                }
                continue;
            }
            if (!spec.greatest.isEmpty()) {
                const bool power = spec.greatest == QLatin1String("Power");
                QList<Server_Card *> best;
                int top = 0;
                for (Server_Card *card : candidates) {
                    auto *player = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
                    const rules::CardFacts facts =
                        serverrules::factsOf(*ctx.library, card, player == ctx.caster, card == source, false, source);
                    if (power ? !facts.powerKnown : !facts.cmcKnown) {
                        return QStringLiteral("can't tell the %1 of %2; choose by hand")
                            .arg(power ? QStringLiteral("power") : QStringLiteral("mana value"), nameOf(card));
                    }
                    const int value = power ? facts.power : facts.cmc;
                    if (best.isEmpty() || value > top) {
                        best.clear();
                        top = value;
                    }
                    if (value == top) {
                        best.append(card);
                    }
                }
                candidates = best;
            }
            // Asks for @p least to @p most of @p from into @p picks. False while the answer is still awaited.
            QString failure;
            const auto choose = [&](const QList<Server_Card *> &from, int least, int most, const QString &fallback,
                                    QList<Server_Card *> &picks) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickCards;
                prompt.responderId = chooserId;
                prompt.min = least;
                prompt.max = most;
                const QString title = link.param(QStringLiteral("ChoiceTitle")).trimmed();
                prompt.text = !title.isEmpty() ? title : fallback;
                for (const Server_Card *card : from) {
                    auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
                    PromptOption o;
                    o.key = QStringLiteral("%1:%2").arg(holder->getPlayerId()).arg(card->getId());
                    o.label = card->getName();
                    o.playerId = holder->getPlayerId();
                    o.zoneName = card->getZone()->getName();
                    o.cardId = card->getId();
                    const bool plannedIntoHand = ctx.plannedDrawn && ctx.plannedDrawn->value(holder).contains(card);
                    if (plannedIntoHand) {
                        o.zoneName = ZoneNames::HAND; // it will be in the hand when the prompt is answered
                    } else if (card->getZone()->getType() == ServerInfo_Zone::HiddenZone) {
                        // the prompt looks cards up in a hidden library by position
                        o.cardId = card->getZone()->getCards().indexOf(const_cast<Server_Card *>(card));
                    }
                    prompt.options.append(o);
                }
                // A question naming cards an earlier Draw link will draw shows them: closing it unanswered must
                // still draw them.
                const bool showsDraw = ctx.plannedDrawn && std::any_of(from.cbegin(), from.cend(), [&](Server_Card *c) {
                                           auto *holder = qobject_cast<Server_Player *>(c->getZone()->getPlayer());
                                           return ctx.plannedDrawn->value(holder).contains(c);
                                       });
                QStringList keys;
                if (!(showsDraw ? ctx.askRevealingDraw : ctx.ask)(prompt, keys)) {
                    return false;
                }
                QList<Server_Card *> answered;
                for (const QString &key : keys) {
                    Server_Card *picked = nullptr;
                    for (Server_Card *card : from) {
                        auto *holder = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
                        if (key == QStringLiteral("%1:%2").arg(holder->getPlayerId()).arg(card->getId())) {
                            picked = card;
                        }
                    }
                    if (!picked) {
                        failure = QStringLiteral("the chosen permanent is no longer there");
                        return true;
                    }
                    if (!answered.contains(picked)) {
                        answered.append(picked);
                    }
                }
                if (answered.size() < least || answered.size() > most) {
                    failure = QStringLiteral("the wrong number of permanents was chosen");
                    return true;
                }
                if (spec.differentPowers || spec.maxTotalPower) {
                    rules::SetConstraint constraint;
                    constraint.differentPowers = spec.differentPowers;
                    constraint.maxTotalPower = spec.maxTotalPower;
                    QList<rules::CardFacts> facts;
                    for (const Server_Card *card : answered) {
                        facts.append(factsInPlay(ctx, card));
                    }
                    if (const QString bad = constraint.violation(facts); !bad.isEmpty()) {
                        failure = bad;
                        return true;
                    }
                }
                for (Server_Card *card : answered) {
                    if (!picks.contains(card)) { // an artifact creature may be the choice for both
                        picks.append(card);
                    }
                }
                return true;
            };
            if (!spec.each.isEmpty()) {
                for (int i = 0; i < spec.each.size(); ++i) {
                    const QList<Server_Card *> &from = byCategory.at(i);
                    if (from.isEmpty()) {
                        continue;
                    }
                    if (spec.mandatory && from.size() == 1) {
                        if (!chosen.contains(from.first())) {
                            chosen.append(from.first());
                        }
                        continue;
                    }
                    const QString fallback = QStringLiteral("Choose one (%1)").arg(spec.each.at(i));
                    if (!choose(from, spec.mandatory ? 1 : 0, 1, fallback, chosen)) {
                        return {};
                    }
                    if (!failure.isEmpty()) {
                        return failure;
                    }
                }
            } else if (spec.controlAndNot) {
                // One the chooser controls and one they don't, each a question of its own.
                const Server_Player *own = chooserPlayer ? chooserPlayer : ctx.caster;
                for (const bool mine : {true, false}) {
                    QList<Server_Card *> from;
                    for (Server_Card *card : candidates) {
                        if ((card->getZone()->getPlayer() == own) == mine) {
                            from.append(card);
                        }
                    }
                    if (from.size() == 1) {
                        if (!chosen.contains(from.first())) {
                            chosen.append(from.first());
                        }
                    } else if (!from.isEmpty()) {
                        const QString fallback = mine ? QStringLiteral("Choose a creature you control")
                                                      : QStringLiteral("Choose a creature you don't control");
                        if (!choose(from, 1, 1, fallback, chosen)) {
                            return {};
                        }
                        if (!failure.isEmpty()) {
                            return failure;
                        }
                    }
                }
            } else if (spec.eachDifferentPower) {
                // One card of every power among the candidates; a power only one of them has needs no question.
                QMap<int, QList<Server_Card *>> byPower;
                for (Server_Card *card : candidates) {
                    const rules::CardFacts facts = factsInPlay(ctx, card);
                    if (!facts.powerKnown) {
                        const QString reason =
                            QStringLiteral("can't tell the power of %1; choose by hand").arg(nameOf(card));
                        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {},
                                               link.api, reason, QStringLiteral("resolve"));
                        return reason;
                    }
                    byPower[facts.power].append(card);
                }
                for (auto it = byPower.cbegin(); it != byPower.cend(); ++it) {
                    if (it.value().size() == 1) {
                        chosen.append(it.value().first());
                        continue;
                    }
                    if (!choose(it.value(), 1, 1, QStringLiteral("Choose a creature with power %1").arg(it.key()),
                                chosen)) {
                        return {};
                    }
                    if (!failure.isEmpty()) {
                        return failure;
                    }
                }
            } else if (spec.random) {
                // AtRandom$: every candidate gets a random rank kept on the spell, so planning again after a prompt
                // answer elsewhere picks the same cards (the keys are negative: dice rolls count from 0). The chosen
                // cards are what the state step records, so undo restores the previous choice.
                const int most = qMin(spec.amount, int(candidates.size()));
                for (Server_Card *card :
                     effectsupport::randomSubset(ctx.spell, candidates, most, 1000000, [](const Server_Card *c) {
                         auto *holder = qobject_cast<Server_Player *>(c->getZone()->getPlayer());
                         return -(6000000 + holder->getPlayerId() * 100000 + c->getId() + 1);
                     })) {
                    if (!chosen.contains(card)) {
                        chosen.append(card);
                    }
                }
            } else {
                const int most = qMin(spec.amount, int(candidates.size()));
                const int least = qMin(spec.minAmount >= 0 ? spec.minAmount : (spec.mandatory ? spec.amount : 0), most);
                if (least == most && most == int(candidates.size())) {
                    for (Server_Card *card : candidates) { // forced: every candidate, or none
                        if (!chosen.contains(card)) {
                            chosen.append(card);
                        }
                    }
                } else if (most > 0) {
                    const QString what = spec.choices.isEmpty() ? QStringLiteral("card") : spec.choices;
                    const QString fallback =
                        spec.exile       ? QStringLiteral("Choose from exile (%1)").arg(what)
                        : spec.hand      ? QStringLiteral("Choose a card from your hand (%1)").arg(what)
                        : spec.library   ? QStringLiteral("Choose a card from your library (%1)").arg(what)
                        : spec.graveyard ? QStringLiteral("Choose a card from a graveyard (%1)").arg(what)
                        : most == 1      ? QStringLiteral("Choose a permanent (%1)").arg(what)
                                         : QStringLiteral("Choose up to %1 permanents (%2)").arg(most).arg(what);
                    if (!choose(candidates, least, most, fallback, chosen)) {
                        return {};
                    }
                    if (!failure.isEmpty()) {
                        return failure;
                    }
                }
            }
        }
        ctx.remembered->chosen = chosen;
        ctx.remembered->chosenProduced = true;
        if (spec.forgetOthers) {
            ctx.remembered->cards = chosen;
        }
        if (spec.rememberChosen) {
            for (Server_Card *card : chosen) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            ctx.remembered->produced = true;
        }
        if (sourceOnTable) {
            out.effects.append(std::make_shared<CardStateEffect>(source, CardStateEffect::Chosen, chosen));
        }
        if (spec.imprintChosen) {
            ctx.remembered->imprinted.append(chosen);
            out.effects.append(std::make_shared<CardStateEffect>(source, CardStateEffect::Imprinted, chosen));
        }
        if (link.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True")) {
            // CHOOSE-REVEAL: the pick is shown to everyone, before a later link moves it.
            out.effects.append(std::make_shared<RevealChosenEffect>(chosen));
        }
        out.counts = false; // a choice alone changes nothing on the board
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table =
            p ? p->getZones().value(step.data.value(kOnStack).toBool() ? ZoneNames::STACK : ZoneNames::TABLE) : nullptr;
        if (!table || !table->getCard(step.cardId)) {
            return QStringLiteral("a permanent that chose or imprinted cards is no longer on the battlefield");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        const char *const held = step.data.value(kOnStack).toBool() ? ZoneNames::STACK : ZoneNames::TABLE;
        Server_Card *source = p->getZones().value(held)->getCard(step.cardId);
        if (step.data.value(kKind).toInt() == CardStateEffect::ChosenPlayer) {
            source->setChosenPlayerId(step.data.value(kBeforeKnown).toInt());
            serverrules::invalidateActiveEvalCache(game);
            return;
        }
        const QList<Server_Card *> before = cardsFromRefs(game, step.data.value(kBefore).toStringList());
        switch (step.data.value(kKind).toInt()) {
            case CardStateEffect::Imprinted:
                source->setImprintedCards(before);
                break;
            case CardStateEffect::Remembered: {
                QList<int> players;
                for (const QString &id : step.data.value(kBeforePlayers).toStringList()) {
                    players.append(id.toInt());
                }
                source->setRemembered(before, players, step.data.value(kBeforeKnown).toBool());
                break;
            }
            default:
                source->setChosenCards(before);
                break;
        }
        serverrules::invalidateActiveEvalCache(game);
    }
};

/// CHOOSESOURCE-PREVENT: `ChooseSource | Defined$ You | Choices$ Card[.props],Emblem`. The caster picks one card that
/// can deal damage (a permanent, or a spell on the stack) among those the selector accepts. Like ChooseCard it keeps
/// the pick only for the rest of this resolve (RememberedCards::chosen), where the Effect that builds the once-only
/// shield reads it. Nothing is stored on the board, so there is nothing to undo.
class ChooseSourceHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("ChooseSource");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChooseSource")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::ChooseSourceSpec choices = rules::ChooseSourceSpec::parse(link);
        const rules::ValidSelector selector = rules::ValidSelector::parse(choices.selector);
        if (!choices.reasons.isEmpty() || !selector.isSupported() || !ctx.library || !ctx.caster || !ctx.remembered ||
            link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            return QStringLiteral("this ChooseSource can't be done by the server; choose by hand");
        }
        const Server_Card *host = ctx.sourcePermanent;
        QList<Server_Card *> candidates;
        for (Server_Player *player : ctx.players) {
            for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::STACK}) {
                Server_CardZone *zone = player->getZones().value(QString::fromLatin1(zoneName));
                for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                    if (!serverrules::exists(card) || card->isOfferedTrigger() ||
                        (ctx.isLeaving && ctx.isLeaving(card))) {
                        continue;
                    }
                    const rules::CardFacts facts =
                        serverrules::factsOf(*ctx.library, card, player == ctx.caster, card == host, false, host);
                    const rules::Match m = selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is a legal source; choose by hand")
                            .arg(nameOf(card));
                    }
                    if (m == rules::Match::Yes) {
                        candidates.append(card);
                    }
                }
            }
        }
        if (candidates.isEmpty()) {
            return QStringLiteral("there is no source to choose; choose by hand");
        }
        QList<Server_Card *> chosen;
        if (candidates.size() == 1) {
            chosen = candidates;
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.min = 1;
            prompt.max = 1;
            const QString title = link.param(QStringLiteral("ChoiceTitle")).trimmed();
            prompt.text = !title.isEmpty() ? title : QStringLiteral("Choose a source of damage");
            const auto keyOf = [](const Server_Card *card) {
                return QStringLiteral("%1:%2").arg(card->getZone()->getPlayer()->getPlayerId()).arg(card->getId());
            };
            for (const Server_Card *card : candidates) {
                PromptOption o;
                o.key = keyOf(card);
                o.label = card->getName();
                o.playerId = card->getZone()->getPlayer()->getPlayerId();
                o.zoneName = card->getZone()->getName();
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            for (Server_Card *card : candidates) {
                if (keys.size() == 1 && keys.first() == keyOf(card)) {
                    chosen = {card};
                }
            }
            if (chosen.isEmpty()) {
                return QStringLiteral("the chosen source is no longer there");
            }
        }
        ctx.remembered->chosen = chosen;
        ctx.remembered->chosenProduced = true;
        // RememberChosen$: the chosen source is also the resolve's remembered card for the later links.
        if (link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True")) {
            for (Server_Card *card : chosen) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            ctx.remembered->produced = true;
        }
        out.counts = false; // a choice alone changes nothing on the board
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

namespace
{

enum class ChoiceKind
{
    Type,
    Color,
    Name
};

void applyValue(Server_Card *card,
                Server_Player *controller,
                ChoiceKind kind,
                const QString &value,
                GameEventStorage &ges,
                QList<ResolveUndoStep> &undoSteps)
{
    const QString oldType = card->getChosenType();
    const QString oldColor = card->getChosenColor();
    const QString oldName = card->getChosenName();
    const QStringList oldNames = card->getChosenNames();
    const QString oldAnnotation = card->getAnnotation();
    store(controller, ges, card, kind == ChoiceKind::Type ? value : oldType,
          kind == ChoiceKind::Color ? value : oldColor, kind == ChoiceKind::Name ? value : oldName);

    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = controller->getPlayerId();
    step.cardId = card->getId();
    step.data.insert(kType, oldType);
    step.data.insert(kColor, oldColor);
    step.data.insert(kName, oldName);
    step.data.insert(kNames, oldNames);
    step.data.insert(kBeforeNote, oldAnnotation);
    step.data.insert(kAfter, card->chosenSummary());
    undoSteps.append(step);
}

/// `Cleanup | ClearNamedCard$ True`: forgets the name this permanent chose (the "Chosen:" line goes with it) and keeps
/// the names it has already chosen for EXCLUDE-CHOSEN. One undo step restores the name and the annotation.
class ClearNameEffect : public PlannedEffect
{
public:
    explicit ClearNameEffect(Server_Card *_card) : card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card->getZone();
        Server_Player *controller = zone ? dynamic_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!controller || zone->getName() != QLatin1String(ZoneNames::TABLE) || card->getChosenName().isEmpty()) {
            return;
        }
        const QString oldName = card->getChosenName();
        const QString oldAnnotation = card->getAnnotation();
        card->setChosenName(QString());
        controller->setCardAttrHelper(ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                                      annotationWith(oldAnnotation, card->chosenSummary()));
        serverrules::invalidateActiveEvalCache(controller->getGame());

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = controller->getPlayerId();
        step.cardId = card->getId();
        step.data.insert(kType, card->getChosenType());
        step.data.insert(kColor, card->getChosenColor());
        step.data.insert(kName, oldName);
        step.data.insert(kNames, card->getChosenNames());
        step.data.insert(kBeforeNote, oldAnnotation);
        step.data.insert(kAfter, card->chosenSummary());
        undoSteps.append(step);
    }

private:
    Server_Card *card;
};

} // namespace

std::shared_ptr<PlannedEffect> effecthandlers::makeClearNameEffect(Server_Card *source)
{
    return std::make_shared<ClearNameEffect>(source);
}

void effecthandlers::applyChoice(Server_Card *card,
                                 Server_Player *controller,
                                 bool isColor,
                                 const QString &value,
                                 GameEventStorage &ges,
                                 QList<ResolveUndoStep> &undoSteps)
{
    applyValue(card, controller, isColor ? ChoiceKind::Color : ChoiceKind::Type, value, ges, undoSteps);
}

namespace
{
void applyNameChoice(Server_Card *card,
                     Server_Player *controller,
                     const QString &value,
                     GameEventStorage &ges,
                     QList<ResolveUndoStep> &undoSteps)
{
    applyValue(card, controller, ChoiceKind::Name, value, ges, undoSteps);
}
} // namespace

void effecthandlers::applyCardName(Server_Card *card,
                                   Server_Player *controller,
                                   const QString &value,
                                   GameEventStorage &ges,
                                   QList<ResolveUndoStep> &undoSteps)
{
    applyNameChoice(card, controller, value, ges, undoSteps);
}

void effecthandlers::applyChosenNumber(Server_Card *card,
                                       Server_Player *controller,
                                       int value,
                                       bool secret,
                                       GameEventStorage &ges,
                                       QList<ResolveUndoStep> &undoSteps)
{
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = controller->getPlayerId();
    step.cardId = card->getId();
    step.data.insert(kType, card->getChosenType());
    step.data.insert(kColor, card->getChosenColor());
    step.data.insert(kName, card->getChosenName());
    step.data.insert(kNames, card->getChosenNames());
    step.data.insert(kBeforeNote, card->getAnnotation());
    step.data.insert(kNumber, card->getChosenNumber().value_or(-1));
    step.data.insert(kNumberSecret, card->getChosenNumberSecret());
    step.data.insert(kNumberAfter, value);
    card->setChosenNumber(value, secret);
    if (!secret) {
        controller->setCardAttrHelper(ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                                      annotationWith(card->getAnnotation(), card->chosenSummary()));
    }
    serverrules::invalidateActiveEvalCache(controller->getGame());
    step.data.insert(kAfter, card->chosenSummary());
    undoSteps.append(step);
}

void effecthandlers::applyChosenParity(Server_Card *card,
                                       Server_Player *controller,
                                       const QString &parity,
                                       GameEventStorage &ges,
                                       QList<ResolveUndoStep> &undoSteps)
{
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = controller->getPlayerId();
    step.cardId = card->getId();
    step.data.insert(kType, card->getChosenType());
    step.data.insert(kColor, card->getChosenColor());
    step.data.insert(kName, card->getChosenName());
    step.data.insert(kNames, card->getChosenNames());
    step.data.insert(kBeforeNote, card->getAnnotation());
    step.data.insert(kParity, card->getChosenParity());
    step.data.insert(kParitySequence, QVariant::fromValue<qulonglong>(card->getChosenParitySequence()));
    card->setChosenParity(parity);
    card->setChosenParitySequence(controller->getGame()->nextChoiceSequence());
    controller->setCardAttrHelper(ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                                  annotationWith(card->getAnnotation(), card->chosenSummary()));
    serverrules::invalidateActiveEvalCache(controller->getGame());
    step.data.insert(kAfter, card->chosenSummary());
    undoSteps.append(step);
}

void effecthandlers::applyChosenMode(Server_Card *card,
                                     Server_Player *controller,
                                     const QString &mode,
                                     GameEventStorage &ges,
                                     QList<ResolveUndoStep> &undoSteps)
{
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = controller->getPlayerId();
    step.cardId = card->getId();
    step.data.insert(kType, card->getChosenType());
    step.data.insert(kColor, card->getChosenColor());
    step.data.insert(kName, card->getChosenName());
    step.data.insert(kNames, card->getChosenNames());
    step.data.insert(kBeforeNote, card->getAnnotation());
    step.data.insert(kMode, card->getChosenMode());
    card->setChosenMode(mode);
    controller->setCardAttrHelper(ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAnnotation,
                                  annotationWith(card->getAnnotation(), card->chosenSummary()));
    serverrules::invalidateActiveEvalCache(controller->getGame());
    step.data.insert(kAfter, card->chosenSummary());
    undoSteps.append(step);
}

PromptSpec effecthandlers::enterModePrompt(const rules::EtbChooseSpec &spec,
                                           const rules::CardFace &face,
                                           int responderId,
                                           const QString &cardName)
{
    PromptSpec prompt;
    prompt.responderId = responderId;
    prompt.kind = PromptSpec::PickMode;
    prompt.min = 1;
    prompt.max = 1;
    prompt.text = spec.link.param(QStringLiteral("ChoicePrompt")).trimmed();
    if (prompt.text.isEmpty()) {
        prompt.text = QStringLiteral("Choose a mode for %1").arg(cardName);
    }
    for (const QString &name : spec.modeSvars) {
        const rules::ScriptAbility branch = rules::ScriptAbility::parse(face.svars.value(name));
        prompt.options.append({name, branch.param(QStringLiteral("SpellDescription"), name)});
    }
    return prompt;
}

PromptSpec effecthandlers::enterEvenOddPrompt(int responderId, const QString &cardName)
{
    PromptSpec prompt;
    prompt.responderId = responderId;
    prompt.kind = PromptSpec::PickMode;
    prompt.min = 1;
    prompt.max = 1;
    prompt.text = QStringLiteral("Choose odd or even for %1").arg(cardName);
    prompt.options.append({QStringLiteral("Odd"), QStringLiteral("Odd")});
    prompt.options.append({QStringLiteral("Even"), QStringLiteral("Even")});
    return prompt;
}

PromptSpec effecthandlers::enterDirectionPrompt(int responderId, const QString &cardName)
{
    PromptSpec prompt;
    prompt.responderId = responderId;
    prompt.kind = PromptSpec::PickMode;
    prompt.min = 1;
    prompt.max = 1;
    prompt.text = QStringLiteral("Choose left or right for %1").arg(cardName);
    prompt.options.append({QStringLiteral("Left"), QStringLiteral("Left")});
    prompt.options.append({QStringLiteral("Right"), QStringLiteral("Right")});
    return prompt;
}

PromptSpec effecthandlers::enterNumberPrompt(const rules::EtbChooseSpec &spec, int responderId, const QString &cardName)
{
    PromptSpec prompt;
    prompt.responderId = responderId;
    const QString title = spec.link.param(QStringLiteral("ListTitle")).trimmed();
    prompt.text = !title.isEmpty() ? title : QStringLiteral("Choose a number for %1").arg(cardName);
    if (spec.number.unbounded) {
        prompt.kind = PromptSpec::PickAmounts;
        prompt.min = spec.number.min;
        prompt.max = spec.number.max;
        PromptOption option;
        option.key = QStringLiteral("number");
        option.label = !title.isEmpty() ? title : QStringLiteral("Number");
        option.suggested = spec.number.min;
        option.minAmount = spec.number.min;
        option.max = spec.number.max;
        prompt.options.append(option);
        return prompt;
    }
    prompt.kind = PromptSpec::PickMode;
    prompt.min = 1;
    prompt.max = 1;
    for (int value = spec.number.min; value <= spec.number.max; ++value) {
        PromptOption option;
        option.key = QString::number(value);
        option.label = option.key;
        prompt.options.append(option);
    }
    return prompt;
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseHandler()
{
    return std::make_shared<ChooseHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseCardHandler()
{
    return std::make_shared<ChooseCardHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseSourceHandler()
{
    return std::make_shared<ChooseSourceHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseDirectionHandler()
{
    return std::make_shared<ChooseDirectionHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeChooseEvenOddHandler()
{
    return std::make_shared<ChooseEvenOddHandler>();
}

std::shared_ptr<PlannedEffect> effecthandlers::makeImprintEffect(Server_Card *source,
                                                                 const QList<Server_Card *> &cards,
                                                                 bool skipUnmoved,
                                                                 RememberMode mode)
{
    return std::make_shared<CardStateEffect>(source, CardStateEffect::Imprinted, cards, skipUnmoved, QList<int>(),
                                             mode);
}

std::shared_ptr<PlannedEffect> effecthandlers::makeForgetChosenEffect(Server_Card *source,
                                                                      const QList<Server_Card *> &cards)
{
    return std::make_shared<CardStateEffect>(source, CardStateEffect::Chosen, cards, false, QList<int>(),
                                             RememberMode::Remove);
}

std::shared_ptr<PlannedEffect> effecthandlers::makeRememberEffect(Server_Card *source,
                                                                  const QList<Server_Card *> &cards,
                                                                  const QList<int> &players,
                                                                  RememberMode mode)
{
    return std::make_shared<CardStateEffect>(source, CardStateEffect::Remembered, cards, false, players, mode);
}

std::shared_ptr<PlannedEffect> effecthandlers::makeChosenPlayerEffect(Server_Card *source, int playerId)
{
    return std::make_shared<CardStateEffect>(source, CardStateEffect::ChosenPlayer, QList<Server_Card *>(), false,
                                             QList<int>{playerId}, effecthandlers::RememberMode::Replace);
}
