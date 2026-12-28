// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ChooseType and ChooseColor: the support side. The resolve side is game/effects/choose_handler.cpp in the network
// library. The player picks one value from a closed list through the prompt protocol and the value is stored on the
// source permanent (ServerInfo_Card.chosen), where statics read it as `ChosenType`. Random choices, secret choices, a
// choice made by another player (but the player of a RepeatEach pass) and types read from a zone stay manual. A colour
// choice of `OrColors$ True` (one to five colours) or `Random$ True` is read when only Animate links of the same chain
// read it (readOnlyByAnimate).
//
// ChooseDirection: a different pick (left or right, for a later link of the same resolve); its resolve side is the
// ChooseDirectionHandler in the same network file. A choice made by another player stays manual.

#include "../card_script_library.h"
#include "../choose_spec.h"
#include "../cost.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../etb_counter.h"
#include "../player_spec.h"
#include "../repeat_each.h"
#include "../replacement_spec.h"
#include "../script_support.h"
#include "../target_spec.h"
#include "../valid_selector.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <limits>

namespace rules
{

namespace
{

const QStringList kCardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                "Kindred",  "Land",   "Planeswalker", "Sorcery"};
const QStringList kBasicLandTypes = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
const QStringList kColors = {"White", "Blue", "Black", "Red", "Green"};

QStringList splitList(const QString &text)
{
    QStringList list;
    for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        list.append(part.trimmed());
    }
    return list;
}

QString capitalised(QString word)
{
    word = word.trimmed();
    return word.isEmpty() ? word : word.left(1).toUpper() + word.mid(1).toLower();
}

} // namespace

namespace
{

/// A link that does not misuse `ChosenColor`: one that never names it, an Animate whose `Colors$` reads it (@p reads
/// is set), or a Cleanup that forgets it. Anything else that names the colour is a reader we don't know.
bool animateOrCleanupOnly(const ScriptAbility &step, bool &reads)
{
    const QLatin1String chosen("ChosenColor");
    if (!step.isValid()) {
        return false;
    }
    bool names = false;
    for (const auto &[key, value] : step.params) {
        names = names || value.contains(chosen);
    }
    if (!names) {
        return true; // e.g. the Draw after the Animate: it can't read the stored colour
    }
    if (step.api == QLatin1String("Animate") || step.api == QLatin1String("AnimateAll")) {
        for (const auto &[key, value] : step.params) {
            if (key == QLatin1String("Colors") && splitList(value).contains(chosen)) {
                reads = true;
                return true;
            }
        }
        return false;
    }
    if (step.api == QLatin1String("Cleanup")) {
        for (const auto &[key, value] : step.params) {
            if (value.contains(chosen) && key != QLatin1String("ClearChosenColor")) {
                return false;
            }
        }
        return true; // the choice ends here; clearing it is not a read
    }
    return false;
}

} // namespace

bool readOnlyByAnimate(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    QSet<QString> chain;
    bool reads = false;
    QString next = link.param(QStringLiteral("SubAbility")).trimmed();
    for (int hops = 0; hops < 16 && !next.isEmpty(); ++hops) {
        const ScriptAbility step = ScriptAbility::parse(svars.value(next));
        if (chain.contains(next) || !animateOrCleanupOnly(step, reads)) {
            return false;
        }
        chain.insert(next);
        next = step.param(QStringLiteral("SubAbility")).trimmed();
    }
    if (!reads || !next.isEmpty()) {
        return false;
    }
    // Every other SVar that names the colour must be such a link too (another ability of the card choosing into it).
    for (auto it = svars.constBegin(); it != svars.constEnd(); ++it) {
        bool ignored = false;
        if (!chain.contains(it.key()) && it.value().contains(QLatin1String("ChosenColor")) &&
            !animateOrCleanupOnly(ScriptAbility::parse(it.value()), ignored)) {
            return false;
        }
    }
    return true;
}

bool conjuresChosenName(const ScriptAbility &link)
{
    // A MakeCard whose name is the choice reads it whether it puts the card in a zone (a conjure) or only builds
    // the object a later copy takes (`Zone$ None`). `Conjure$` is not needed: the server hands the name to MakeCard.
    return link.isValid() && link.api == QLatin1String("MakeCard") &&
           link.param(QStringLiteral("Name")).trimmed() == QLatin1String("ChosenName") &&
           !link.param(QStringLiteral("Zone")).trimmed().isEmpty();
}

namespace
{
/// CHOOSE-DEFINED: the `Defined$` forms naming the player a RepeatEach pass is on. The script writes
/// `Player.IsRemembered` and the loop rewrites it into `RepeatEachPlayer[:<id>]`; both are read.
bool iterationChooser(const QString &defined)
{
    const QString who = defined.trimmed();
    return isRememberedPlayer(who) || who == QLatin1String("Player.IsRemembered");
}
} // namespace

ChooseSpec ChooseSpec::parse(const ScriptAbility &link,
                             const QStringList *creatureTypes,
                             const QMap<QString, QString> *svars,
                             const QStringList *landTypes)
{
    ChooseSpec spec;
    if (link.api == QLatin1String("NameCard")) {
        // E6: only a fixed list of names can go through the prompt protocol. Free naming (`ValidCards$`), a random
        // pick, a pick from remembered cards, excluding earlier names and a chain that reads the name (the next slice)
        // stay manual.
        spec.kind = Name;
        spec.options = splitList(link.param(QStringLiteral("ChooseFromList")));
        // A card name with a comma is written with a semicolon in the script (`Emrakul; the Promised End`), since the
        // list is comma separated.
        for (QString &option : spec.options) {
            option.replace(QLatin1Char(';'), QLatin1Char(','));
        }
        // N1: `ValidCards$` with no list is typed by the player; the filter must be one nameFilterMatches reads.
        // N3: with neither (Pithing Needle: "choose a card name") any card may be named.
        spec.open = !link.has(QStringLiteral("ChooseFromList"));
        // Q3c: `AtRandom$ True` picks the name with the game's RNG: from the list, or (no list) from the card
        // scripts whose face passes `ValidCards$`, which then also reads a mana value test.
        spec.random = link.param(QStringLiteral("AtRandom")).trimmed() == QLatin1String("True");
        for (const QString &key :
             {QStringLiteral("AtRandom"), QStringLiteral("ValidCards"), QStringLiteral("ChooseFromDefinedCards"),
              QStringLiteral("ValidDescription"), QStringLiteral("SelectPrompt")}) {
            if (!link.has(key)) {
                continue;
            }
            const bool openKey =
                spec.open && (key == QLatin1String("ValidCards") || key == QLatin1String("ValidDescription") ||
                              key == QLatin1String("SelectPrompt"));
            const bool randomKey = key == QLatin1String("AtRandom") && spec.random;
            if (!openKey && !randomKey) {
                spec.reasons.append(QStringLiteral("choose:name-%1").arg(key.toLower()));
            }
        }
        if (spec.random && spec.open && !link.has(QStringLiteral("ValidCards"))) {
            spec.reasons.append(QStringLiteral("choose:name-atrandom")); // no list and no filter: not a form read
        }
        // EXCLUDE-CHOSEN: the names this permanent has already chosen are dropped from the list. Only a fixed list
        // of a top-level activated ability is read: A:AB$ is the one form whose source is surely a permanent, and
        // a typed or random name has no options to drop.
        spec.excludeChosen = link.param(QStringLiteral("ExcludeChosen")).trimmed() == QLatin1String("True");
        if (spec.excludeChosen && (spec.open || spec.random || link.kind != QLatin1String("AB"))) {
            spec.reasons.append(QStringLiteral("choose:name-excludechosen"));
        }
        // ACTING-PLAYER: `ValidTgts$ Player` ("target player chooses a card name"): the targeted player answers the
        // prompt, like `Defined$ Targeted`. A card target, a target count or a second chooser stays manual.
        if (link.has(QStringLiteral("ValidTgts"))) {
            const TargetSpec target = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
            if (target.isSupported() && target.players != TargetSpec::None && !target.hasCards && !target.activeOnly &&
                !link.has(QStringLiteral("Defined")) && !link.has(QStringLiteral("TargetMin")) &&
                !link.has(QStringLiteral("TargetMax"))) {
                spec.targetedChooser = true;
            } else {
                spec.reasons.append(QStringLiteral("choose:name-validtgts"));
            }
        }
        if (spec.open) {
            spec.validCards = link.has(QStringLiteral("ValidCards"))
                                  ? link.param(QStringLiteral("ValidCards")).trimmed()
                                  : QStringLiteral("Card");
            spec.validDescription = link.param(QStringLiteral("ValidDescription")).trimmed();
            spec.promptText = link.param(QStringLiteral("SelectPrompt")).trimmed();
            const bool readable = spec.random ? nameFilterSupportedAtRandom(spec.validCards, svars)
                                              : nameFilterSupported(spec.validCards);
            if (!readable) {
                spec.reasons.append(QStringLiteral("choose:name-validcards"));
            }
        }
        if (svars) {
            for (const QString &text : *svars) {
                // `Card.NamedCard` selectors read the stored name (E7); `ChosenName` as a value stays manual, except
                // for a MakeCard that conjures that name (Q3c). `CopyFromChosenName$` is not a ChosenName value: the
                // Play handler reads the name itself.
                QString read = text;
                read.remove(QLatin1String("CopyFromChosenName"));
                read.remove(QLatin1String("DescriptionFromChosenName"));
                if (read.contains(QLatin1String("ChosenName")) && !conjuresChosenName(ScriptAbility::parse(text))) {
                    spec.reasons.append(QStringLiteral("choose:name-reader"));
                    break;
                }
            }
        }
        if (spec.reasons.isEmpty() && spec.options.isEmpty() && !spec.open) {
            spec.reasons.append(QStringLiteral("choose:no-options"));
        }
        return spec;
    }
    if (link.api == QLatin1String("ChooseColor")) {
        spec.kind = Color;
        spec.options = kColors;
        const auto flag = [&](const QString &key, bool &on) {
            const QString value = link.param(key).trimmed();
            if (value == QLatin1String("True")) {
                on = true;
            } else if (link.has(key) && value != QLatin1String("False")) {
                spec.reasons.append(QStringLiteral("choose:color-shape"));
            }
        };
        flag(QStringLiteral("OrColors"), spec.anyNumber);
        flag(QStringLiteral("Random"), spec.random);
        // Several colours stored (or a pick nobody sees) are fine only for an Animate to read; both together are not
        // a form the server knows.
        const bool unread = !svars || !readOnlyByAnimate(link, *svars);
        // A colour the game rolls alone (`Random$ True`, Gem Bazaar) is one stored colour like any other: the server
        // draws it with its own RNG (ChooseEffect) and every reader sees the same single colour.
        if ((spec.anyNumber && spec.random) || (spec.anyNumber && unread)) {
            spec.reasons.append(QStringLiteral("choose:color-shape"));
        }
        // Only the source's own colours are read (Opulent Clomper); every other colour source stays manual. The
        // options are fixed here, so the server drops the source's colours at resolve.
        if (link.has(QStringLiteral("ExcludeColorsFrom"))) {
            if (link.param(QStringLiteral("ExcludeColorsFrom"))
                    .trimmed()
                    .compare(QLatin1String("Valid Card.Self"), Qt::CaseInsensitive) == 0) {
                spec.excludeSourceColors = true;
            } else {
                spec.reasons.append(QStringLiteral("choose:color-shape"));
            }
        }
        if (link.has(QStringLiteral("TwoColors")) || link.has(QStringLiteral("ColorsFrom")) ||
            link.has(QStringLiteral("Choices")) || link.has(QStringLiteral("UpTo"))) {
            spec.reasons.append(QStringLiteral("choose:color-shape"));
        }
        for (const QString &excluded : splitList(link.param(QStringLiteral("Exclude")))) {
            spec.options.removeAll(capitalised(excluded));
        }
    } else {
        spec.kind = Type;
        const QString type = link.param(QStringLiteral("Type")).trimmed();
        // A random type pick draws from the same closed list, so the server can do it (nobody is asked).
        const QString atRandom = link.param(QStringLiteral("AtRandom")).trimmed();
        if (atRandom == QLatin1String("True")) {
            spec.random = true;
        }
        if ((link.has(QStringLiteral("AtRandom")) && !spec.random && atRandom != QLatin1String("False")) ||
            link.has(QStringLiteral("Secretly")) || link.has(QStringLiteral("MostPrevalentInDefinedZone")) ||
            link.has(QStringLiteral("TypesFromDefined")) || link.has(QStringLiteral("ChooseType2")) ||
            link.has(QStringLiteral("ChooseNoted"))) {
            spec.reasons.append(QStringLiteral("choose:type-shape"));
        }
        if (type == QLatin1String("Creature")) {
            if (creatureTypes && creatureTypes->isEmpty()) {
                spec.reasons.append(QStringLiteral("choose:creature-types-unavailable"));
            } else if (creatureTypes) {
                spec.options = *creatureTypes;
            } else {
                spec.options = {QStringLiteral("(creature types from the card scripts)")};
            }
        } else if (type == QLatin1String("CreatureInTargetedDeck")) {
            // Aswan Jaguar: a random creature type among those in the targeted player's deck. The server narrows the
            // options to that player's cards when it plans; the support check only needs the library's list. A pick
            // the player makes, or a target that is not one player, stays manual.
            const TargetSpec target = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
            if (!spec.random || !link.has(QStringLiteral("ValidTgts")) || !target.isSupported() ||
                target.players == TargetSpec::None || target.hasCards || target.activeOnly ||
                link.has(QStringLiteral("TargetMin")) || link.has(QStringLiteral("TargetMax"))) {
                spec.reasons.append(QStringLiteral("choose:type-CreatureInTargetedDeck"));
            } else if (creatureTypes && creatureTypes->isEmpty()) {
                spec.reasons.append(QStringLiteral("choose:creature-types-unavailable"));
            } else {
                spec.deckOfTarget = true;
                spec.options = creatureTypes ? *creatureTypes : QStringList{QStringLiteral("(creature types)")};
            }
        } else if (type == QLatin1String("Card")) {
            spec.options = kCardTypes;
        } else if (type == QLatin1String("Basic Land")) {
            spec.options = kBasicLandTypes;
        } else if (type == QLatin1String("Land") || type == QLatin1String("Nonbasic Land")) {
            // "Choose a land type": every land subtype the card scripts use (Desert, Gate, ...), or all but
            // the basic ones for Nonbasic Land. Without the library the support check assumes the list exists.
            QStringList options;
            if (landTypes) {
                options = *landTypes;
                if (type == QLatin1String("Nonbasic Land")) {
                    for (const QString &basic : kBasicLandTypes) {
                        options.removeAll(basic);
                    }
                }
            } else {
                options = {QStringLiteral("(land types from the card scripts)")};
            }
            if (options.isEmpty()) {
                spec.reasons.append(QStringLiteral("choose:land-types-unavailable"));
            } else {
                spec.options = options;
            }
        } else if (!link.has(QStringLiteral("ValidTypes"))) {
            spec.reasons.append(
                QStringLiteral("choose:type-%1").arg(type.isEmpty() ? QStringLiteral("missing") : type));
        }
        if (link.has(QStringLiteral("ValidTypes"))) {
            spec.options = splitList(link.param(QStringLiteral("ValidTypes")));
        }
        for (const QString &invalid : splitList(link.param(QStringLiteral("InvalidTypes")))) {
            spec.options.removeAll(invalid);
        }
    }
    if (spec.kind == Type && link.has(QStringLiteral("ValidTgts")) && !spec.deckOfTarget) {
        spec.reasons.append(QStringLiteral("param:ChooseType.ValidTgts")); // only the targeted deck reads a target
    }
    if (spec.reasons.isEmpty() && spec.options.isEmpty()) {
        spec.reasons.append(QStringLiteral("choose:no-options"));
    }
    // CHOOSE-DEFINED: a RepeatEach pass over players lets its player choose the type (`Defined$ Player.IsRemembered`).
    // The chain writes the id into the link as `RepeatEachPlayer:<id>`, so the check sees the bare form and the
    // resolve the id. A colour or name choice by another player stays manual.
    const QString chooser = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (spec.kind == Type && iterationChooser(chooser)) {
        spec.chooserRemembered = true;
        spec.chooserId = rememberedPlayerId(chooser);
    }
    return spec;
}

namespace
{

} // namespace

QStringList chosenTypeSpellReaderReasons(const ScriptAbility &choose, const QMap<QString, QString> *svars)
{
    // CHOOSE-TYPE-SPELLS: the type or colour a spell chooses lasts for its resolve and is read by the links planned
    // after it. A type goes to the mass move, the mass pump and the amounts of the life and card links; a colour
    // also to ProtectionAll (`Gains$ ChosenColor`). J8: the mass destroy reads it too (its planner applies the
    // spell's choice to each permanent's facts, like the mass move).
    // Q3a: the library dig, the dig-until, the discard pick and the animation build their facts through
    // applySpellChosenType too (an animation takes the planned type or colour into its buff).
    // 473: the mass damage reads the colour; the mass tap/untap and the mass control take read the type.
    // 504: an Effect keeps the colour for the lines it hosts (`Effect | ReplacementEffects$` reading `ChosenColor`).
    static const QSet<QString> typeReaders = {
        "ChangeZone",    "ChangeZoneAll", "PumpAll",     "GainLife",      "LoseLife",   "Draw",
        "DestroyAll",    "Dig",           "DigUntil",    "Discard",       "Animate",    "AnimateAll",
        "CopyPermanent", "Clone",         "Bookkeeping", "TapOrUntapAll", "GainControl"};
    static const QSet<QString> colorReaders = {
        "ChangeZoneAll", "PumpAll", "GainLife", "LoseLife",   "Draw",          "ProtectionAll", "DestroyAll", "Dig",
        "DigUntil",      "Discard", "Animate",  "AnimateAll", "CopyPermanent", "Clone",         "DamageAll",  "Effect"};
    QStringList reasons;
    const bool color = choose.api == QLatin1String("ChooseColor");
    if ((!color && choose.api != QLatin1String("ChooseType")) || !svars) {
        return reasons;
    }
    const QSet<QString> &readers = color ? colorReaders : typeReaders;
    const QLatin1String token(color ? "ChosenColor" : "ChosenType");
    // `Count$Devotion.Chosen` counts from a stored colour the spell has nowhere to keep: never handed over.
    const auto reads = [&](const QString &text) { return text.contains(token); };
    const auto devotion = [&](const QString &text) { return color && text.contains(QLatin1String("Devotion.Chosen")); };
    QSet<QString> seen;
    ScriptAbility link = choose;
    for (int depth = 0; depth < 24; ++depth) {
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty() || seen.contains(next) || !svars->contains(next)) {
            break;
        }
        seen.insert(next);
        link = ScriptAbility::parse(svars->value(next));
        if (!link.isValid()) {
            break;
        }
        bool reading = false;
        bool unreadable = false;
        // A copy only hands the choice to the parameters its handler applies it to: a CopyPermanent's Defined$
        // selector, a Clone's Choices$ / CloneTarget$ selector.
        const auto readsHere = [&link](const QString &key) {
            if (key.endsWith(QLatin1String("SubAbility"))) {
                return false; // the walk follows that link itself: its own reads are judged there
            }
            if (link.api == QLatin1String("CopyPermanent")) {
                return key == QLatin1String("Defined");
            }
            if (link.api == QLatin1String("Clone")) {
                return key == QLatin1String("Choices") || key == QLatin1String("CloneTarget");
            }
            return true;
        };
        for (const auto &param : link.params) {
            const QString value = param.second.trimmed();
            const QString resolved = svars->value(value);
            // A condition or an amount is worked out when the link resolves, with the choice already applied
            // to the board facts: the handler does not have to be handed the type for those.
            const bool late = param.first.contains(QLatin1String("Condition")) ||
                              value.startsWith(QLatin1String("Count$")) ||
                              (svars->contains(value) && CountExpr::parseAmount(value, *svars).isSupported());
            const bool here =
                readsHere(param.first) && !late && (reads(value) || (svars->contains(value) && reads(resolved)));
            reading = reading || here;
            unreadable = unreadable || devotion(value) || (svars->contains(value) && devotion(resolved));
        }
        if ((reading && !readers.contains(link.api)) || unreadable) {
            reasons.append(QStringLiteral("choose:spell-reader"));
        }
    }
    return reasons;
}

QStringList chosenNameSpellReaderReasons(const ScriptAbility &choose, const QMap<QString, QString> *svars)
{
    // N2: the name a spell chooses lasts for its resolve (RememberedCards::plannedChosenName). Only the links that are
    // handed it while planned can read `NamedCard`: the mass destroy, mass move, mass pump and the hidden-zone move
    // (hand, graveyard, library, battlefield pick).
    // Q3c: a Cleanup | ClearNamedCard$ True only forgets the name (the stored name ends with the resolve anyway).
    // Q3a: the dig, the dig-until, the discard pick and the draw amount read it too.
    static const QSet<QString> readers = {"DestroyAll",    "ChangeZoneAll", "PumpAll",  "ChangeZone", "Cleanup",
                                          "MakeCard",      "Dig",           "DigUntil", "Discard",    "Draw",
                                          "CopyPermanent", "Clone",         "Play",     "Effect"};
    QStringList reasons;
    if (choose.api != QLatin1String("NameCard") || !svars) {
        return reasons;
    }
    const auto reads = [](const QString &text) {
        return text.contains(QLatin1String("NamedCard")) || text.contains(QLatin1String("NamedSpell"));
    };
    QSet<QString> seen;
    ScriptAbility link = choose;
    for (int depth = 0; depth < 24; ++depth) {
        const QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty() || seen.contains(next) || !svars->contains(next)) {
            break;
        }
        seen.insert(next);
        link = ScriptAbility::parse(svars->value(next));
        if (!link.isValid()) {
            break;
        }
        bool reading = false;
        const auto readsHere = [&link](const QString &key) {
            if (key.endsWith(QLatin1String("SubAbility"))) {
                return false; // the walk follows that link itself
            }
            if (link.api == QLatin1String("CopyPermanent")) {
                return key == QLatin1String("Defined");
            }
            if (link.api == QLatin1String("Clone")) {
                return key == QLatin1String("Choices") || key == QLatin1String("CloneTarget");
            }
            return true;
        };
        for (const auto &param : link.params) {
            if (!readsHere(param.first)) {
                continue;
            }
            const QString value = param.second.trimmed();
            // A condition or an amount is worked out when the link resolves, with the name already stored.
            const bool late = param.first.contains(QLatin1String("Condition")) ||
                              value.startsWith(QLatin1String("Count$")) ||
                              (svars->contains(value) && CountExpr::parseAmount(value, *svars).isSupported());
            if (late) {
                continue;
            }
            reading = reading || reads(value) || (svars->contains(value) && reads(svars->value(value)));
        }
        if (reading && !readers.contains(link.api)) {
            reasons.append(QStringLiteral("choose:spell-reader"));
        }
    }
    return reasons;
}

namespace
{

QStringList checkChoose(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> typeKeys = {"Type",
                                           "ValidTgts",
                                           "ValidTypes",
                                           "InvalidTypes",
                                           "Defined",
                                           "AtRandom",
                                           "Secretly",
                                           "MostPrevalentInDefinedZone",
                                           "TypesFromDefined",
                                           "ChooseType2",
                                           "ChooseNoted"};
    static const QSet<QString> colorKeys = {"Defined",    "Exclude",           "Random",  "TwoColors", "OrColors",
                                            "ColorsFrom", "ExcludeColorsFrom", "Choices", "UpTo",      "InstantSpeed"};
    static const QSet<QString> nameKeys = {
        "Defined",       "ChooseFromList",   "AtRandom",     "ValidCards", "ChooseFromDefinedCards",
        "ExcludeChosen", "ValidDescription", "SelectPrompt", "ValidTgts",  "TgtPrompt"};
    const bool color = ability.api == QLatin1String("ChooseColor");
    const bool name = ability.api == QLatin1String("NameCard");
    QStringList reasons = checkLinkParams(ability, name ? nameKeys : color ? colorKeys : typeKeys, playerChosen);
    // CHOOSE-TYPE-SPELLS: `InstantSpeed$` is a timing hint (Rhystic Cave's mana ability may be activated as an
    // instant), which the server's prompt does not restrict; only the two flags are read.
    const QString instant = ability.param(QStringLiteral("InstantSpeed")).trimmed();
    if (color && ability.has(QStringLiteral("InstantSpeed")) && instant != QLatin1String("True") &&
        instant != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:ChooseColor.InstantSpeed"));
    }
    // Another player making the choice, or one made from a target, would need a prompt for someone else. A
    // RepeatEach pass over players is read: its player answers the type prompt (ChooseSpec carries the id).
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (defined != QLatin1String("You") && (color || name || !iterationChooser(defined))) {
        reasons.append(QStringLiteral("choose:defined"));
    }
    reasons.append(ChooseSpec::parse(ability, nullptr, svars).reasons);
    if (name && ability.kind == QLatin1String("SP")) {
        // N2: a spell has no permanent to keep the name on; it lasts for the resolve and only some links are given it.
        reasons.append(chosenNameSpellReaderReasons(ability, svars));
    }
    if (!name && ability.kind == QLatin1String("SP")) {
        reasons.append(chosenTypeSpellReaderReasons(ability, svars));
    }
    return reasons;
}

} // namespace

namespace
{

/// The words a name filter may use: the card types plus `Card` and the supertypes `Basic`, `Legendary`, `Snow`.
bool isFilterWord(const QString &word)
{
    return word == QLatin1String("Card") || word == QLatin1String("Basic") || word == QLatin1String("Legendary") ||
           word == QLatin1String("Snow") || kCardTypes.contains(word);
}

/// The tokens of one `,` alternative: `Card.nonLand+nonBasic` gives Card, nonLand, nonBasic.
QStringList filterTokens(const QString &alternative)
{
    QString text = alternative.trimmed();
    text.replace(QLatin1Char('+'), QLatin1Char('.'));
    return text.split(QLatin1Char('.'));
}

} // namespace

namespace
{

/// Q3c: a subtype word of a name filter (`Planeswalker.Nissa`): capitalised letters, not a type word.
bool isSubtypeWord(const QString &word)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Z][A-Za-z']*$"));
    return !isFilterWord(word) && pattern.match(word).hasMatch();
}

/// Q3c: `cmcEQX` / `cmcLE3`: the comparison and its operand (a number or an SVar name).
bool parseCmcToken(const QString &token, QString &op, QString &operand)
{
    static const QRegularExpression pattern(QStringLiteral("^cmc(EQ|NE|LE|GE|LT|GT)([A-Za-z0-9_]+)$"));
    const QRegularExpressionMatch m = pattern.match(token);
    if (!m.hasMatch()) {
        return false;
    }
    op = m.captured(1);
    operand = m.captured(2);
    return true;
}

bool isNumber(const QString &text)
{
    bool ok = false;
    text.toInt(&ok);
    return ok;
}

bool compareValues(const QString &op, int left, int right)
{
    if (op == QLatin1String("EQ")) {
        return left == right;
    }
    if (op == QLatin1String("NE")) {
        return left != right;
    }
    if (op == QLatin1String("LE")) {
        return left <= right;
    }
    if (op == QLatin1String("GE")) {
        return left >= right;
    }
    return op == QLatin1String("LT") ? left < right : left > right;
}

/// One filter token that is not a mana value test: a type word, `non` + type word, or a subtype.
bool isPlainToken(const QString &token)
{
    const bool negated = token.startsWith(QLatin1String("non")) && isFilterWord(capitalised(token.mid(3)));
    return negated || isFilterWord(token) || isSubtypeWord(token);
}

/// @p manaValue null: a mana value test fails. @p variables may be null.
bool matchesImpl(const QString &filter,
                 const QString &types,
                 const int *manaValue,
                 const QHash<QString, int> *variables)
{
    const QStringList words = types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &alternative : filter.split(QLatin1Char(','))) {
        bool all = true;
        for (const QString &token : filterTokens(alternative)) {
            QString op;
            QString operand;
            if (parseCmcToken(token, op, operand)) {
                bool ok = manaValue != nullptr;
                int right = 0;
                if (ok && isNumber(operand)) {
                    right = operand.toInt();
                } else if (ok) {
                    ok = variables && variables->contains(operand);
                    right = ok ? variables->value(operand) : 0;
                }
                all = all && ok && compareValues(op, *manaValue, right);
                continue;
            }
            const bool negated = token.startsWith(QLatin1String("non")) && isFilterWord(capitalised(token.mid(3)));
            const QString word = negated ? capitalised(token.mid(3)) : token;
            const bool has = word == QLatin1String("Card") || words.contains(word);
            all = all && (negated ? !has : has);
        }
        if (all) {
            return true;
        }
    }
    return false;
}

} // namespace

bool nameFilterSupported(const QString &filter)
{
    if (filter.trimmed().isEmpty()) {
        return false;
    }
    for (const QString &alternative : filter.split(QLatin1Char(','))) {
        for (const QString &token : filterTokens(alternative)) {
            if (!isPlainToken(token)) {
                return false;
            }
        }
    }
    return true;
}

bool nameFilterSupportedAtRandom(const QString &filter, const QMap<QString, QString> *svars)
{
    if (filter.trimmed().isEmpty()) {
        return false;
    }
    for (const QString &alternative : filter.split(QLatin1Char(','))) {
        for (const QString &token : filterTokens(alternative)) {
            QString op;
            QString operand;
            if (parseCmcToken(token, op, operand)) {
                if (!isNumber(operand) &&
                    (!svars || !svars->contains(operand) || !CountExpr::parseAmount(operand, *svars).isSupported())) {
                    return false;
                }
            } else if (!isPlainToken(token)) {
                return false;
            }
        }
    }
    return true;
}

QStringList nameFilterVariables(const QString &filter)
{
    QStringList out;
    for (const QString &alternative : filter.split(QLatin1Char(','))) {
        for (const QString &token : filterTokens(alternative)) {
            QString op;
            QString operand;
            if (parseCmcToken(token, op, operand) && !isNumber(operand) && !out.contains(operand)) {
                out.append(operand);
            }
        }
    }
    return out;
}

bool nameFilterMatches(const QString &filter, const QString &types)
{
    return matchesImpl(filter, types, nullptr, nullptr);
}

bool nameFilterMatchesFace(const QString &filter,
                           const QString &types,
                           int manaValue,
                           const QHash<QString, int> &variables)
{
    return matchesImpl(filter, types, &manaValue, &variables);
}

QStringList
randomNameCandidates(const CardScriptLibrary &library, const QString &filter, const QHash<QString, int> &variables)
{
    return library.namesWhere([&](const CardScriptLibrary::FaceStub &stub) {
        const int manaValue = ManaCost::parse(stub.manaCost).manaValue();
        return matchesImpl(filter, stub.types, &manaValue, &variables);
    });
}

NamedCardResult resolveTypedCardName(const CardScriptLibrary &library, const QString &typed, const QString &filter)
{
    NamedCardResult result;
    const QString name = typed.trimmed();
    if (name.isEmpty()) {
        return result;
    }
    const CardScriptLibrary::Lookup found = library.find(name);
    if (!found.script || found.face < 0 || found.face >= found.script->faces.size()) {
        return result; // unknown, or the joined name of a split card: one half has to be named
    }
    const CardFace &face = found.script->faces[found.face];
    if (face.name.isEmpty() || !nameFilterMatches(filter, face.types)) {
        result.status = NamedCardResult::Forbidden;
        return result;
    }
    result.status = NamedCardResult::Ok;
    result.name = face.name;
    return result;
}

QStringList checkChooseLink(const ScriptAbility &link)
{
    return checkChoose(link, false, nullptr);
}

/// Another ChooseNumber on @p face than the entry one (@p svar): the kept number would go stale.
static bool choosesAnotherNumber(const CardFace &face, const QString &svar)
{
    const auto picksNumber = [](const ScriptAbility &a) { return a.api == QLatin1String("ChooseNumber"); };
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        if (it.key() != svar && picksNumber(ScriptAbility::parse(it.value()))) {
            return true;
        }
    }
    if (std::any_of(face.abilities.cbegin(), face.abilities.cend(), picksNumber)) {
        return true;
    }
    // The entry SVar run again from another line (a trigger's Execute$, a SubAbility$, ...) would name a second number.
    const auto reusesSvar = [&svar](const ScriptAbility &a) {
        return std::any_of(a.params.cbegin(), a.params.cend(), [&svar](const auto &param) {
            const QStringList names = param.second.split(QLatin1Char(','));
            return std::any_of(names.cbegin(), names.cend(), [&svar](const QString &n) { return n.trimmed() == svar; });
        });
    };
    for (const QList<ScriptAbility> *lines : {&face.abilities, &face.triggers, &face.statics, &face.replacements}) {
        if (std::any_of(lines->cbegin(), lines->cend(), reusesSvar)) {
            return true;
        }
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        if (it.key() != svar && reusesSvar(ScriptAbility::parse(it.value()))) {
            return true;
        }
    }
    return false;
}

/// A mandatory exile of one card you own from your graveyard that the permanent remembers, with no other parameter.
static bool isEnterGraveyardExile(const ScriptAbility &link)
{
    if (!link.isValid() || link.kind != QLatin1String("DB") || link.api != QLatin1String("ChangeZone")) {
        return false;
    }
    static const QSet<QString> allowed = {QStringLiteral("ChangeType"),  QStringLiteral("ChangeNum"),
                                          QStringLiteral("Hidden"),      QStringLiteral("Origin"),
                                          QStringLiteral("Destination"), QStringLiteral("RememberChanged"),
                                          QStringLiteral("Mandatory"),   QStringLiteral("SpellDescription")};
    for (const auto &param : link.params) {
        if (!allowed.contains(param.first)) {
            return false;
        }
    }
    const auto is = [&](const char *name, const char *value) {
        return link.param(QLatin1String(name)).trimmed() == QLatin1String(value);
    };
    if (!is("Origin", "Graveyard") || !is("Destination", "Exile") || !is("ChangeNum", "1") || !is("Hidden", "True") ||
        !is("RememberChanged", "True") || !is("Mandatory", "True")) {
        return false;
    }
    // Card types only, each restricted to cards you own: the server reads your graveyard alone.
    static const QRegularExpression ownCard(
        QStringLiteral("^(Card|Artifact|Creature|Enchantment|Instant|Land|Planeswalker|Sorcery)\\.YouOwn$"));
    const QStringList alternatives = link.param(QStringLiteral("ChangeType")).trimmed().split(QLatin1Char(','));
    for (const QString &alternative : alternatives) {
        if (!ownCard.match(alternative.trimmed()).hasMatch()) {
            return false;
        }
    }
    return true;
}

/// @p link names something as it runs: a type, a colour, a card, a player, a number, a mode.
static bool isChoiceLink(const ScriptAbility &link)
{
    return link.isValid() && link.kind == QLatin1String("DB") &&
           (link.api.startsWith(QLatin1String("Choose")) || link.api == QLatin1String("NameCard") ||
            link.api == QLatin1String("GenericChoice"));
}

/// "Your choice of a flying counter or a first strike counter".
static bool isCounterChoice(const ScriptAbility &link)
{
    return link.isValid() && link.kind == QLatin1String("DB") &&
           (link.api == QLatin1String("PutCounter") || link.api == QLatin1String("AddCounter")) &&
           link.param(QStringLiteral("CounterType")).contains(QLatin1Char(','));
}

/// @p link asks a player for something without naming it: which cards, how many, yes or no.
static bool asksPlayer(const ScriptAbility &link)
{
    if (!link.isValid() || link.kind != QLatin1String("DB")) {
        return false;
    }
    if (link.api == QLatin1String("VillainousChoice") || link.api == QLatin1String("Draft")) {
        return true;
    }
    for (const char *key : {"Choices", "Chooser", "UnlessCost"}) {
        if (link.has(QLatin1String(key))) {
            return true;
        }
    }
    for (const char *key : {"Optional", "UpTo", "AnyNumber"}) {
        if (link.param(QLatin1String(key)).trimmed() == QLatin1String("True")) {
            return true;
        }
    }
    if (link.api == QLatin1String("ChangeZone")) { // no Defined$: a player picks the cards
        return link.has(QStringLiteral("ChangeType")) && !link.has(QStringLiteral("Defined"));
    }
    return link.api == QLatin1String("Sacrifice") && link.has(QStringLiteral("SacValid"));
}

/// Why the chain that starts at @p first can't be entered without asking (`etbchoose:<why>`); empty when it decides
/// nothing (a mill, a die roll, plain counters).
static QString unaskedDecision(const ScriptAbility &first, const CardFace &face)
{
    if (isCounterChoice(first)) {
        return QStringLiteral("etbchoose:counter-choice");
    }
    bool asks = false;
    QSet<QString> seen;
    ScriptAbility step = first;
    while (step.isValid()) {
        if (isChoiceLink(step) || isCounterChoice(step)) {
            return QStringLiteral("etbchoose:subability-choice");
        }
        asks = asks || asksPlayer(step);
        const QString next = step.param(QStringLiteral("SubAbility")).trimmed();
        if (next.isEmpty() || seen.contains(next)) {
            break;
        }
        seen.insert(next);
        step = ScriptAbility::parse(face.svars.value(next));
    }
    return asks ? QStringLiteral("etbchoose:decision") : QString();
}

EtbChooseSpec EtbChooseSpec::parseLine(const QString &line, const CardFace &face)
{
    EtbChooseSpec out;
    const QStringList parts = line.split(QLatin1Char(':'));
    const QString layer = parts.value(1).trimmed();
    if (parts.value(0).trimmed() != QLatin1String("ETBReplacement") ||
        (layer != QLatin1String("Other") && layer != QLatin1String("Copy"))) {
        return out;
    }
    const ScriptAbility link = ScriptAbility::parse(face.svars.value(parts.value(2).trimmed()));
    // Forge files the graveyard exile under the Copy layer (Living Lore), though nothing is copied.
    if (parts.size() == 3 && isEnterGraveyardExile(link)) {
        out.present = true;
        out.svar = parts.value(2).trimmed();
        out.link = link;
        out.exileChoice = true;
        return out;
    }
    // A counter for the other permanents that enter is not about this card's entry.
    if (layer != QLatin1String("Other") || EtbOtherCounter::parse(line, face.svars).present) {
        return out;
    }
    if (parts.size() == 6 && parts.value(5).trimmed().startsWith(QLatin1String("Card.Self"))) {
        out.gate = parts.value(5).trimmed();
    }
    // Any other ETBReplacement:Other line that decides something is a choice too. One that decides nothing is a
    // different kind of enter replacement (counters, prepared, dice, ...) and is read by its own spec. A choice the
    // server cannot ask stays present with a reason: the enter paths then refuse it instead of entering without it.
    if (!isChoiceLink(link)) {
        QString reason = unaskedDecision(link, face);
        if (!link.isValid()) {
            reason = QStringLiteral("etbchoose:unreadable"); // it may be a choice
        } else if (reason.isEmpty() && parts.value(3).trimmed() == QLatin1String("Optional")) {
            reason = QStringLiteral("etbchoose:decision"); // "you may have it enter ..."
        }
        if (reason.isEmpty()) {
            return out;
        }
        out.present = true;
        out.svar = parts.value(2).trimmed();
        out.link = link;
        out.unsupported.append(reason);
        if (parts.size() != 3) {
            out.unsupported.append(QStringLiteral("etbchoose:variant"));
        }
        return out;
    }
    out.present = true;
    out.svar = parts.value(2).trimmed();
    out.link = link;
    if (parts.size() != 3) {
        out.unsupported.append(QStringLiteral("etbchoose:variant"));
    }
    const auto done = [&out]() {
        out.unsupported.removeDuplicates();
        return out;
    };
    if (link.api == QLatin1String("ChooseNumber")) {
        static const QSet<QString> allowed = {QStringLiteral("Defined"),  QStringLiteral("Min"),
                                              QStringLiteral("Max"),      QStringLiteral("ListTitle"),
                                              QStringLiteral("Secretly"), QStringLiteral("KeepSecret"),
                                              QStringLiteral("AILogic"),  QStringLiteral("SpellDescription"),
                                              QStringLiteral("Random")};
        for (const auto &param : link.params) {
            if (!allowed.contains(param.first)) {
                out.unsupported.append(QStringLiteral("etbchoose:number-param"));
                break;
            }
        }
        const auto flag = [&](const char *name) {
            return link.param(QLatin1String(name)).trimmed() == QLatin1String("True");
        };
        // A secretly chosen number that would be revealed afterwards has no reveal step here.
        if ((link.has(QStringLiteral("Secretly")) && !(flag("Secretly") && flag("KeepSecret"))) ||
            (link.has(QStringLiteral("KeepSecret")) && !flag("KeepSecret"))) {
            out.unsupported.append(QStringLiteral("etbchoose:number-secret"));
        }
        if (link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            out.unsupported.append(QStringLiteral("etbchoose:chooser"));
        }
        const ChooseNumberSpec number = ChooseNumberSpec::parse(link); // no SVars: computed bounds are refused
        for (const QString &reason : number.reasons) {
            out.unsupported.append(QStringLiteral("etbchoose:%1").arg(reason));
        }
        if (number.random && number.unbounded) {
            out.unsupported.append(QStringLiteral("etbchoose:number-random"));
        }
        // The kept number is the one named on entry: a face that names another later stays manual.
        if (choosesAnotherNumber(face, out.svar)) {
            out.unsupported.append(QStringLiteral("etbchoose:number-other"));
        }
        out.numberChoice = true;
        out.secretNumber = flag("KeepSecret");
        out.number = number;
        return done();
    }
    if (link.api == QLatin1String("ChooseEvenOdd")) {
        static const QSet<QString> allowed = {QStringLiteral("Defined"), QStringLiteral("AILogic"),
                                              QStringLiteral("SpellDescription")};
        for (const auto &param : link.params) {
            if (!allowed.contains(param.first)) {
                out.unsupported.append(QStringLiteral("etbchoose:evenodd-param"));
                break;
            }
        }
        if (link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            out.unsupported.append(QStringLiteral("etbchoose:chooser"));
        }
        out.evenOddChoice = true;
        return done();
    }
    if (link.api == QLatin1String("ChooseDirection")) {
        static const QSet<QString> allowed = {QStringLiteral("Defined"), QStringLiteral("AILogic"),
                                              QStringLiteral("SpellDescription")};
        for (const auto &param : link.params) {
            if (!allowed.contains(param.first)) {
                out.unsupported.append(QStringLiteral("etbchoose:direction-param"));
                break;
            }
        }
        if (link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            out.unsupported.append(QStringLiteral("etbchoose:chooser"));
        }
        out.directionChoice = true;
        return done();
    }
    if (link.api == QLatin1String("GenericChoice")) {
        for (const QString &name : link.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            out.modeSvars.append(name.trimmed());
        }
        static const QSet<QString> allowed = {QStringLiteral("Choices"),       QStringLiteral("Defined"),
                                              QStringLiteral("SetChosenMode"), QStringLiteral("ShowChoice"),
                                              QStringLiteral("AILogic"),       QStringLiteral("LockInText"),
                                              QStringLiteral("ChoicePrompt"),  QStringLiteral("SpellDescription")};
        for (const auto &param : link.params) {
            if (!allowed.contains(param.first)) {
                out.unsupported.append(QStringLiteral("etbchoose:mode-param"));
                break;
            }
        }
        if (link.param(QStringLiteral("SetChosenMode")).trimmed() != QLatin1String("True")) {
            out.unsupported.append(QStringLiteral("etbchoose:mode-param"));
        }
        if (link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            out.unsupported.append(QStringLiteral("etbchoose:chooser"));
        }
        // Only the name is kept: a branch that does something itself would be lost.
        const bool namesOnly = std::all_of(out.modeSvars.cbegin(), out.modeSvars.cend(), [&](const QString &name) {
            const ScriptAbility branch = ScriptAbility::parse(face.svars.value(name));
            return branch.isValid() && branch.kind == QLatin1String("DB") && branch.api == QLatin1String("Nothing") &&
                   !branch.has(QStringLiteral("SubAbility"));
        });
        if (out.modeSvars.size() < 2 || !namesOnly) {
            out.unsupported.append(QStringLiteral("etbchoose:mode-choices"));
        }
        return done();
    }
    if (link.api != QLatin1String("ChooseType") && link.api != QLatin1String("ChooseColor") &&
        link.api != QLatin1String("NameCard") && link.api != QLatin1String("ChoosePlayer")) {
        // Another choice form (ChooseCard, ...): unanswered by the enter paths, so it stays manual.
        out.unsupported.append(QStringLiteral("etbchoose:unsupported"));
        return done();
    }
    // A chained SubAbility$ (Riptide Replicator: ChooseColor, then ChooseType) is a second choice the enter paths do
    // not ask: the card stays manual rather than entering with half its choices missing.
    if (!link.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
        out.unsupported.append(QStringLiteral("etbchoose:subability"));
    }
    if (link.api == QLatin1String("ChoosePlayer")) {
        // The controller picks one player (everyone, or the opponents) and the permanent keeps it.
        out.playerChoice = true;
        static const QSet<QString> allowed = {QStringLiteral("Defined"), QStringLiteral("Choices"),
                                              QStringLiteral("AILogic"), QStringLiteral("SpellDescription")};
        for (const auto &param : link.params) {
            if (!allowed.contains(param.first)) {
                out.unsupported.append(QStringLiteral("etbchoose:player-param"));
                break;
            }
        }
        if (link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
            out.unsupported.append(QStringLiteral("etbchoose:chooser"));
        }
        const QString choices = link.param(QStringLiteral("Choices"), QStringLiteral("Player")).trimmed();
        if (choices == QLatin1String("Player.Opponent") || choices == QLatin1String("Opponent")) {
            out.opponentsOnly = true;
        } else if (choices != QLatin1String("Player")) {
            out.unsupported.append(QStringLiteral("etbchoose:player-choices"));
        }
        return done();
    }
    // An enters-the-battlefield choice is asked or taken from the line itself; a random pick is for resolving links.
    if (link.has(QStringLiteral("AtRandom"))) {
        out.unsupported.append(QStringLiteral("etbchoose:name-atrandom"));
    }
    // A random colour is drawn by the game, which neither enter path does: entering would ask the controller.
    if (link.param(QStringLiteral("Random")).trimmed() == QLatin1String("True")) {
        out.unsupported.append(QStringLiteral("etbchoose:color-random"));
    }
    // N3: a NameCard line is read with the face's SVars, so a `ChosenName` value reader is refused like elsewhere.
    for (const QString &reason : checkChoose(link, false, &face.svars)) {
        out.unsupported.append(QStringLiteral("etbchoose:%1").arg(reason));
    }
    // CHOOSE-DEFINED: another chooser is asked through the resolve's prompt, which an enters-choice does not have.
    if (isRememberedPlayer(link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed())) {
        out.unsupported.append(QStringLiteral("etbchoose:chooser"));
    }
    return done();
}

QList<int> EtbChooseSpec::choosablePlayerIds(const QList<int> &livePlayerIds, int controllerId) const
{
    QList<int> out;
    for (int id : livePlayerIds) {
        if (!opponentsOnly || id != controllerId) {
            out.append(id);
        }
    }
    return out;
}

/// The text of the chain that starts at the SVar @p name: its first link that has one.
static QString chainDescription(const QString &name, const CardFace &face)
{
    QString next = name;
    for (int depth = 0; depth < 16 && !next.isEmpty(); ++depth) {
        const ScriptAbility link = ScriptAbility::parse(face.svars.value(next));
        const QString text = link.param(QStringLiteral("SpellDescription")).trimmed();
        if (!text.isEmpty()) {
            return text;
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return {};
}

QString EtbChooseSpec::refusalReason(const QString &cardName, const QString &why) const
{
    const QString code = why.isEmpty() ? unsupported.join(QStringLiteral(", ")) : why;
    if (description.isEmpty()) {
        return code;
    }
    QString text = description;
    text.replace(QLatin1String("CARDNAME"), cardName);
    text.replace(QLatin1String("NICKNAME"), cardName);
    return QStringLiteral("%1 (%2)").arg(text, code);
}

EtbChooseSpec EtbChooseSpec::parse(const CardFace &face)
{
    EtbChooseSpec out;
    const auto addSecond = [&out](const QString &text, const QString &gate) {
        out.unsupported.append(QStringLiteral("etbchoose:several"));
        out.description = QStringLiteral("%1 %2").arg(out.description, text).trimmed();
        if (gate != out.gate) {
            out.gate.clear(); // one of the two may apply when the other doesn't
        }
    };
    for (const QString &keyword : face.keywords) {
        const EtbChooseSpec one = parseLine(keyword, face);
        if (!one.present) {
            continue;
        }
        const QString text = chainDescription(one.svar, face);
        if (out.present) {
            addSecond(text, one.gate);
            return out;
        }
        out = one;
        out.description = text;
    }
    // T5B: an `R:Event$ Moved ... Layer$ Copy | ReplaceWith$ <GenericChoice of self-Clone forms>` line.
    for (const ScriptAbility &r : face.replacements) {
        const ReplacementSpec spec = ReplacementSpec::parse(face, r);
        const bool payLife = spec.enterPrompt.kind == ReplacementSpec::EnterPrompt::Kind::PayLife;
        if (!payLife && spec.enterPrompt.kind != ReplacementSpec::EnterPrompt::Kind::Choice) {
            continue;
        }
        const QString text = r.param(QStringLiteral("Description")).trimmed();
        if (out.present) {
            addSecond(text, {});
            return out;
        }
        out.description = text;
        if (payLife) {
            out.present = true;
            out.svar = spec.enterPrompt.svar;
            out.link = ScriptAbility::parse(face.svars.value(out.svar));
            out.numberChoice = true;
            out.payLife = true;
            out.payLifeMax = spec.enterPrompt.payLifeMax;
            out.number.min = 0;
            out.number.max = ChooseNumberSpec::kMaxFree; // the server lowers it to what may be paid
            out.number.unbounded = true;
            out.unsupported.append(spec.enterPrompt.reasons);
            continue;
        }
        out.present = true;
        out.svar = spec.enterPrompt.svar;
        out.link = ScriptAbility::parse(face.svars.value(out.svar));
        if (spec.enterPrompt.choosePlayer) {
            // The same pick `K:ETBReplacement` asks: the opponents (or everyone) answer to the controller.
            out.playerChoice = true;
            out.opponentsOnly = PlayerSpec::parse(out.link.param(QStringLiteral("Choices"))).isOpponentsOnly();
        }
        out.branchSvars = spec.enterPrompt.choices;
        out.coinFlip = spec.enterPrompt.coinFlip;
        out.sacrificeAll = spec.enterPrompt.sacrificeAll;
        out.unsupported.append(spec.enterPrompt.reasons);
    }
    return out;
}

ChooseCardSpec ChooseCardSpec::parse(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    ChooseCardSpec spec;
    const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (isRememberedPlayer(defined)) {
        spec.chooserId = rememberedPlayerId(defined);
    } else if (defined != QLatin1String("You")) {
        // The chooser is any player form the shared resolver names ("each player", a trigger's player, the
        // controller of the targeted cards, a remembered player...). A trigger-scoped form that the trigger record
        // can't supply is still named by checkParams (param:ChooseCard.Defined), which knows the trigger; here only
        // a form the parser doesn't know at all stays manual.
        if (defined == QLatin1String("ParentTarget")) {
            // H10a: the chain's targeted player, read by the handler from the parent link's arrows.
            spec.chooserDefined = defined;
        } else if (PlayerSpec::parse(defined).kind != PlayerSpec::Kind::Unsupported) {
            spec.chooserDefined = defined;
        } else {
            spec.reasons.append(QStringLiteral("choosecard:defined"));
        }
    }
    // Q3b2: `DefinedCards$ Targeted` chooses among the cards the link (or its parent) targeted; no `Choices$` is read.
    if (link.has(QStringLiteral("DefinedCards"))) {
        const QString cards = link.param(QStringLiteral("DefinedCards")).trimmed();
        const DefinedSpec defined = DefinedSpec::parse(cards);
        if (cards == QLatin1String("Targeted") || cards == QLatin1String("TargetedCard")) {
            spec.definedCards = QStringLiteral("Targeted");
        } else if (cards == QLatin1String("ParentTarget")) {
            spec.definedCards = cards;
        } else if (cards == QLatin1String("Remembered")) {
            // The pool is the cards this resolve remembered, read like the exile pick's remembered pool.
            spec.fromRemembered = true;
        } else if (defined.kind == DefinedSpec::ExiledWith) {
            // EXILED-WITH: the cards the source exiled that are still in exile (the handler reads the record).
            spec.definedCards = QStringLiteral("ExiledWith");
        } else if (defined.isEventObject() &&
                   (defined.kind == DefinedSpec::TriggeredAttacker || defined.kind == DefinedSpec::TriggeredBlocker ||
                    defined.kind == DefinedSpec::TriggeredSource || defined.kind == DefinedSpec::TriggeredCards)) {
            // TRIGGER-POOL: the objects of the event that set the trigger off (an attacker, a blocker, a batch, a
            // filtered batch, the damage sources of a batch), read by the shared Defined resolver from the offer's
            // record.
            spec.definedCards = cards;
        } else {
            spec.reasons.append(QStringLiteral("choosecard:definedcards.") + cards);
        }
    }
    const bool fromDefined = !spec.definedCards.isEmpty();
    bool targetOnly = false;
    if (link.has(QStringLiteral("ValidTgts")) && fromDefined) {
        // the link's own card targets are the pool ("choose two target creatures"); a player target stays manual
        const TargetSpec target = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        if (spec.definedCards == QLatin1String("Targeted") && target.isSupported() && target.hasCards &&
            target.players == TargetSpec::None && !target.activeOnly && spec.chooserId < 0 &&
            spec.chooserDefined.isEmpty() && !link.has(QStringLiteral("ChoiceController"))) {
            spec.ownTargets = true;
        } else {
            spec.reasons.append(QStringLiteral("choosecard:validtgts"));
        }
    } else if (link.has(QStringLiteral("ValidTgts"))) {
        // J6a: "target opponent chooses ...": the targeted player is asked. A chooser form that names the target
        // (`Defined$ TargetedAndYou`: you and that player each choose) is read too, since the shared player
        // resolver names those players. A target count and a second, unrelated chooser stay manual.
        const TargetSpec target = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        const PlayerSpec::Kind chooserKind =
            spec.chooserDefined.isEmpty() ? PlayerSpec::Kind::You : PlayerSpec::parse(spec.chooserDefined).kind;
        const bool chooserIsTarget =
            chooserKind == PlayerSpec::Kind::TargetedPlayer || chooserKind == PlayerSpec::Kind::TargetedController ||
            chooserKind == PlayerSpec::Kind::TargetedOwner || chooserKind == PlayerSpec::Kind::TargetedAndYou;
        if (target.isSupported() && target.players != TargetSpec::None && !target.hasCards && !target.activeOnly &&
            spec.chooserId < 0 && (spec.chooserDefined.isEmpty() || chooserIsTarget) &&
            !link.has(QStringLiteral("ChoiceController"))) {
            spec.targetedChooser = spec.chooserDefined.isEmpty();
        } else if (target.isSupported() && target.players == TargetSpec::None && target.hasCards &&
                   !target.activeOnly && defined == QLatin1String("You")) {
            // "choose target creature" (an explicit `Defined$ You` is the default chooser): the target IS the choice.
            // Nothing is asked again; the final shape is judged once every parameter has been read (one target, no
            // other chooser or filter).
            targetOnly = true;
        } else {
            spec.reasons.append(QStringLiteral("choosecard:validtgts"));
        }
    }
    const QString of = link.param(QStringLiteral("ChoiceController")).trimmed();
    spec.ofRememberedPlayer = isRememberedPlayer(of);
    spec.controllerId = rememberedPlayerId(of);
    if (!spec.chooserDefined.isEmpty() && !of.isEmpty()) {
        spec.reasons.append(QStringLiteral("choosecard:defined")); // one chooser's pool can't also be a named player's
    }
    const QString ownerOf = link.param(QStringLiteral("ChoiceOwner")).trimmed();
    spec.ownerId = rememberedPlayerId(ownerOf);
    if (!ownerOf.isEmpty() && (!isRememberedPlayer(ownerOf) || !spec.chooserDefined.isEmpty() || !of.isEmpty())) {
        // Only the iteration player's cards by owner, and not together with another chooser or controller filter.
        spec.reasons.append(QStringLiteral("choosecard:choiceowner"));
    }
    const QString controlledBy = link.param(QStringLiteral("ControlledByPlayer")).trimmed();
    if (link.has(QStringLiteral("ControlledByPlayer"))) {
        // "a permanent the chooser controls"; Left and Right are the chooser's neighbours in turn order. A
        // remembered player, a trigger's player and several choosers stay by hand.
        const bool chooser = controlledBy == QLatin1String("Chooser");
        const bool you = controlledBy == QLatin1String("You") && spec.chooserId < 0 && spec.chooserDefined.isEmpty() &&
                         !spec.targetedChooser;
        const bool relative = controlledBy == QLatin1String("Left") || controlledBy == QLatin1String("Right");
        if ((!chooser && !you && !relative) || !of.isEmpty()) {
            spec.reasons.append(QStringLiteral("choosecard:controlledby"));
        }
        spec.chooserCards = chooser || you;
        spec.controlledByRelative = relative ? controlledBy : QString();
    }
    // StartingWith$ orders the choosers ("each player chooses, starting with you"); with no other chooser there is
    // no order to set. The words are RepeatEach's over players: You or Opponent (the next opponent).
    if (link.has(QStringLiteral("StartingWith"))) {
        const QString first = link.param(QStringLiteral("StartingWith")).trimmed();
        if (spec.chooserDefined.isEmpty()) {
            spec.reasons.append(QStringLiteral("param:ChooseCard.StartingWith"));
        } else if (first == QLatin1String("You") || first == QLatin1String("Opponent")) {
            spec.startingWith = first;
        } else {
            spec.reasons.append(QStringLiteral("param:ChooseCard.StartingWith"));
        }
    }
    spec.greatest = link.param(QStringLiteral("ChoiceGreatest")).trimmed();
    // The zones the pool is read from. `ChoiceZone$` may name several (`Hand,Graveyard`) and the default is the
    // battlefield; an unknown zone is refused by name. The hand is the chooser's own, the library the caster's (see
    // below), every other zone is public.
    QString zoneText = link.param(QStringLiteral("ChoiceZone"), QStringLiteral("Battlefield")).trimmed();
    if (zoneText.isEmpty()) {
        zoneText = QStringLiteral("Battlefield");
    }
    static const QSet<QString> knownZones = {"Battlefield", "Graveyard", "Hand",     "Library",
                                             "Exile",       "Command",   "Sideboard"};
    for (const QString &zone : splitList(zoneText)) {
        if (!knownZones.contains(zone)) {
            spec.reasons.append(QStringLiteral("choosecard:zone.") + zone);
        } else if (!spec.zones.contains(zone)) {
            spec.zones.append(zone);
        }
    }
    // M3-1: a random pick may read the whole library (the selector's `YouOwn` etc. narrows it); nobody is shown a
    // list.
    const bool randomPick = link.param(QStringLiteral("AtRandom")).trimmed() == QLatin1String("True");
    // Q3b1: the caster choosing for themselves (no `Defined$` other than You, no `ChoiceController$`) may read their
    // own library: the selector (`YouOwn`, `RememberedPlayerCtrl`, ...) narrows the pool.
    const bool casterChooses = spec.chooserId < 0 && spec.chooserDefined.isEmpty() && !spec.targetedChooser &&
                               of.isEmpty() && !link.has(QStringLiteral("ValidTgts"));
    spec.exile = spec.zones.contains(QLatin1String("Exile"));
    // A graveyard is public: every chooser reads it, and `ControlledByPlayer$ Chooser` / `ChoiceController$` narrow
    // the pool to one player's cards (the handler does that).
    spec.graveyard = spec.zones.contains(QLatin1String("Graveyard"));
    spec.hand = spec.zones.contains(QLatin1String("Hand"));
    spec.command = spec.zones.contains(QLatin1String("Command"));
    // Q3b1: the caster's own library, only for the cards an earlier link remembered (every alternative says
    // `IsRemembered`) or, with `AtRandom$`, for the caster's own cards. The pool is shown to the chooser only.
    // The chooser may be a targeted opponent ("target opponent chooses one of those cards"), who is asked about
    // the caster's library.
    spec.library = (casterChooses || spec.targetedChooser) && spec.zones.contains(QLatin1String("Library"));
    // A hand is hidden from everyone but its owner: the pool may only be the chooser's own hand. A
    // `ChoiceController$` naming the same iteration player is their own hand, as Stronghold Gambit writes it (before
    // a pass writes the player id in, both are the bare form).
    const bool handOfChooser =
        isRememberedPlayer(of) && isRememberedPlayer(defined) && rememberedPlayerId(of) == rememberedPlayerId(defined);
    if (spec.hand && !of.isEmpty() && !handOfChooser) {
        spec.reasons.append(QStringLiteral("choosecard:zone.Hand"));
    }
    spec.choices = link.param(QStringLiteral("Choices")).trimmed();
    if (fromDefined) {
        // The pool is the targeted cards, read where `ChoiceZone$` says (the battlefield by default, a graveyard for
        // the cards an earlier link targeted there), or the cards exiled with the source in exile; chosen by the
        // caster or the one `Defined$` names.
        const QString poolZone = spec.zones.size() == 1 ? spec.zones.first() : QString();
        const bool exiledWith = spec.definedCards == QLatin1String("ExiledWith");
        const bool poolZoneOk = poolZone == QLatin1String("Battlefield") ||
                                (poolZone == QLatin1String("Graveyard") && !exiledWith) ||
                                (poolZone == QLatin1String("Exile") && exiledWith);
        const bool hiddenZoneBad = spec.hand || spec.library || (spec.exile && !exiledWith);
        if (!spec.choices.isEmpty() || link.has(QStringLiteral("ChooseEach")) || !spec.greatest.isEmpty() ||
            hiddenZoneBad || !poolZoneOk || link.has(QStringLiteral("ControlledByPlayer")) || !of.isEmpty() ||
            spec.fromRemembered) {
            spec.reasons.append(QStringLiteral("choosecard:definedcards-shape"));
        }
    } else if (!spec.choices.isEmpty()) {
        // Q1a: `cmcEQX` and kin read an SVar X the resolve can compute (xPaid, the source's power, ...).
        for (const QString &part : ValidSelector::unsupportedWithSVars(spec.choices, svars)) {
            spec.reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // Without Choices$ the pool is every card in the zone (Forge's fallback), narrowed only by the chooser's
    // ControlledByPlayer$ / the zone's own visibility.
    if (spec.zones.contains(QLatin1String("Library"))) {
        // A card of a library is visible to the chooser when an earlier link remembered or revealed it, when it is
        // the top card, or when the alternative names a card of their own hand (the hand pool reads it there).
        const auto names = [](const QString &part, const char *word) {
            return part.contains(QLatin1String(word)) && !part.contains(QLatin1String("!") + QLatin1String(word));
        };
        bool remembered = !spec.choices.isEmpty();
        bool everyVisible = remembered;
        for (const QString &part : spec.choices.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            remembered = remembered && names(part, "IsRemembered");
            everyVisible = everyVisible && (names(part, "IsRemembered") || names(part, "IsImprinted") ||
                                            names(part, "TopLibrary") || names(part, "inZoneHand"));
        }
        if (remembered) {
            spec.fromRemembered = true;
        }
        // With another chooser the pool is every remembered card, whoever holds it: a line that also narrows it to one
        // player's cards would offer the wrong ones.
        // The controller a RepeatEach pass writes is no limit of the card's own: the selector already says it.
        const bool narrowed = !casterChooses && ((!of.isEmpty() && !isRememberedPlayer(of)) || !ownerOf.isEmpty() ||
                                                 !controlledBy.isEmpty());
        // A random pick reveals nothing (the server draws it), so any library and any controller word is read. A pick
        // somebody answers is only shown a pool they may see: the cards an earlier link remembered or revealed, the
        // top card, or their own hand.
        if (randomPick) {
            spec.library = true;
        } else if (narrowed || !everyVisible || (!spec.library && !remembered)) {
            // The library is hidden: only a visible pool or the caster's own remembered cards are read.
            spec.library = false;
            spec.zones.removeAll(QStringLiteral("Library"));
            spec.reasons.append(QStringLiteral("choosecard:zone.Library"));
        } else {
            spec.library = true;
        }
    }
    if (spec.exile && spec.choices.contains(QLatin1String("IsRemembered"))) {
        // PLAY-EXILE: the pool is then what this resolve remembered; an alternative outside it would need a second
        // pool.
        spec.fromRemembered = true;
        for (const QString &part : spec.choices.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            spec.fromRemembered = spec.fromRemembered && part.contains(QLatin1String("IsRemembered"));
        }
        if (!spec.fromRemembered) {
            spec.reasons.append(QStringLiteral("choosecard:zone.Exile"));
        }
    }
    const bool eachBasicType = link.param(QStringLiteral("EachBasicType")).trimmed() == QLatin1String("True");
    if (eachBasicType) {
        // One land of each basic land type: the same per-category prompt ChooseEach uses, each taken when the
        // chooser controls one of that type (see the mandatory flag below).
        for (const QString &type : kBasicLandTypes) {
            spec.each.append(type);
        }
        if (link.has(QStringLiteral("ChooseEach")) || link.has(QStringLiteral("Amount")) ||
            link.has(QStringLiteral("MinAmount")) || !spec.greatest.isEmpty()) {
            spec.reasons.append(QStringLiteral("param:ChooseCard.EachBasicType"));
        }
    }
    if (link.has(QStringLiteral("ChooseEach"))) {
        for (const QString &part :
             link.param(QStringLiteral("ChooseEach")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
            spec.each.append(part.trimmed());
            for (const QString &bad : ValidSelector::parse(part.trimmed()).unsupported) {
                spec.reasons.append(QStringLiteral("valid:") + bad);
            }
        }
        // The server asks for one card per category, optionally (Mandatory$ asks for exactly one). `Amount$ 1` and
        // `MinAmount$ 0` describe that same shape; another amount or a mandatory minimum does not.
        const QString eachAmount = link.param(QStringLiteral("Amount")).trimmed();
        const QString eachMin = link.param(QStringLiteral("MinAmount")).trimmed();
        const bool amountOk = !link.has(QStringLiteral("Amount")) || eachAmount == QLatin1String("1");
        const bool minOk = !link.has(QStringLiteral("MinAmount")) || eachMin == QLatin1String("0");
        const bool mandatory = link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True");
        if (spec.each.isEmpty() || !amountOk || !minOk || (mandatory && link.has(QStringLiteral("MinAmount"))) ||
            !spec.greatest.isEmpty()) {
            spec.reasons.append(QStringLiteral("choosecard:each"));
        }
    }
    spec.forgetOthers = link.param(QStringLiteral("ForgetOtherRemembered")).trimmed() == QLatin1String("True");
    if (link.has(QStringLiteral("AtRandom"))) {
        // M3-1: the server draws the pick; a chooser-per-player pick and the each/greatest forms keep a prompt shape.
        spec.random = randomPick;
        if (!spec.random || !spec.each.isEmpty() || !spec.greatest.isEmpty()) {
            spec.reasons.append(QStringLiteral("choosecard:atrandom"));
        }
    }
    bool ok = true;
    if (link.has(QStringLiteral("Amount"))) {
        const QString text = link.param(QStringLiteral("Amount")).trimmed();
        spec.amount = text.toInt(&ok);
        if (!ok && svars) {
            // J6a: a count worked out when the choice is made, like ChooseNumber's bounds. A count reading the
            // link's target (`TargetedPlayer$CreaturesInPlay`) is read too: the handler evaluates it at resolve,
            // where the chain's target is known, and refuses when it can't.
            const CountExpr expr = CountExpr::parseAmount(text, *svars);
            if (expr.isSupported() && !expr.usesParentTarget()) {
                spec.amountExpr = text;
                spec.amount = 1;
                ok = true;
            }
        } else if (ok && spec.amount < 0) {
            ok = false; // 0 is "choose none": a count a RepeatEach pass wrote out (no creatures for this player)
        }
        if (!ok) {
            spec.reasons.append(QStringLiteral("choosecard:amount"));
        }
    }
    if (link.has(QStringLiteral("MinAmount"))) {
        spec.minAmount = link.param(QStringLiteral("MinAmount")).trimmed().toInt(&ok);
        if (!ok || spec.minAmount < 0 ||
            (spec.amountExpr.isEmpty() && spec.amount > 0 && spec.minAmount > spec.amount)) {
            spec.reasons.append(QStringLiteral("choosecard:amount"));
        }
    }
    spec.mandatory = link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True") || eachBasicType;
    spec.rememberChosen = link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True");
    spec.imprintChosen = link.param(QStringLiteral("ImprintChosen")).trimmed() == QLatin1String("True");
    // `ForgetChosen$ True`: the choice starts from nothing. The server replaces the chosen cards (on the resolve and
    // on the source permanent) on every ChooseCard, which is exactly that; any other value would keep the earlier
    // picks and is not read.
    if (link.has(QStringLiteral("ForgetChosen")) &&
        link.param(QStringLiteral("ForgetChosen")).trimmed() != QLatin1String("True")) {
        spec.reasons.append(QStringLiteral("param:ChooseCard.ForgetChosen"));
    }
    // `Secretly$ True`: the pick is hidden from the other players, which is what the private prompt already does.
    // A public choice (`False`, or a reveal title) would need a reveal the server doesn't emit.
    if (link.has(QStringLiteral("Secretly")) &&
        link.param(QStringLiteral("Secretly")).trimmed() != QLatin1String("True")) {
        spec.reasons.append(QStringLiteral("param:ChooseCard.Secretly"));
    }
    // Picks constrained as a set. Each form is read only in the plain battlefield shape its cards use.
    const auto flag = [&](const char *key) {
        if (!link.has(QLatin1String(key))) {
            return false;
        }
        if (link.param(QLatin1String(key)).trimmed() != QLatin1String("True")) {
            spec.reasons.append(QStringLiteral("param:ChooseCard.") + QLatin1String(key));
            return false;
        }
        return true;
    };
    spec.controlAndNot = flag("ControlAndNot");
    spec.eachDifferentPower = flag("EachDifferentPower");
    spec.differentPowers = flag("WithDifferentPowers");
    const bool plainPool = spec.zones == QStringList{QStringLiteral("Battlefield")} && spec.each.isEmpty() &&
                           spec.greatest.isEmpty() && !randomPick && !fromDefined && !targetOnly && of.isEmpty() &&
                           !link.has(QStringLiteral("ControlledByPlayer"));
    const bool anyCount = link.has(QStringLiteral("Amount")) || link.has(QStringLiteral("MinAmount"));
    if (spec.controlAndNot &&
        !(plainPool && !spec.choices.isEmpty() && spec.mandatory && spec.amount == 1 && spec.amountExpr.isEmpty() &&
          !link.has(QStringLiteral("MinAmount")) && !spec.eachDifferentPower && !spec.differentPowers)) {
        spec.reasons.append(QStringLiteral("param:ChooseCard.ControlAndNot"));
    }
    if (spec.eachDifferentPower && !(plainPool && !spec.choices.isEmpty() && !anyCount && !spec.mandatory &&
                                     spec.chooserDefined.isEmpty() && !spec.targetedChooser && !spec.differentPowers)) {
        spec.reasons.append(QStringLiteral("param:ChooseCard.EachDifferentPower"));
    }
    if (spec.differentPowers && !(plainPool && !spec.mandatory && spec.minAmount <= 0)) {
        spec.reasons.append(QStringLiteral("param:ChooseCard.WithDifferentPowers"));
    }
    if (link.has(QStringLiteral("WithTotalPower"))) {
        // "Any number of creatures they control with total power N or less": Forge reads no Choices$ here.
        bool number = false;
        const int total = link.param(QStringLiteral("WithTotalPower")).trimmed().toInt(&number);
        if (number && total >= 0 && plainPool && spec.choices.isEmpty() && !anyCount && !spec.mandatory &&
            !spec.controlAndNot && !spec.eachDifferentPower && !spec.differentPowers) {
            spec.maxTotalPower = total;
            spec.choices = QStringLiteral("Creature");
            spec.chooserCards = true;
            spec.amount = std::numeric_limits<int>::max();
        } else {
            spec.reasons.append(QStringLiteral("param:ChooseCard.WithTotalPower"));
        }
    }
    if (targetOnly) {
        const TargetSpec target = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        const TargetCountBounds bounds = targetCountBounds(link);
        const bool oneTarget = bounds.amounts.isEmpty() && bounds.min == 1 && bounds.max == 1;
        // The choice is the target itself, so nothing else may narrow or re-ask it, and the whole shape must be
        // one the handler can execute.
        const bool clean =
            !link.has(QStringLiteral("Choices")) && !link.has(QStringLiteral("ChooseEach")) &&
            !link.has(QStringLiteral("ChoiceGreatest")) && !link.has(QStringLiteral("ChoiceController")) &&
            !link.has(QStringLiteral("ControlledByPlayer")) && !link.has(QStringLiteral("AtRandom")) &&
            !link.has(QStringLiteral("Amount")) && !link.has(QStringLiteral("MinAmount")) &&
            link.param(QStringLiteral("ChoiceZone"), QStringLiteral("Battlefield")).trimmed() ==
                QLatin1String("Battlefield") &&
            !spec.hand && !spec.library && !spec.exile && !spec.fromRemembered && spec.definedCards.isEmpty();
        // `TgtZone$` says where those targets are: the shared route lists the zones this family reads
        // (ChooseCard: battlefield and graveyard), and the targets are the choice wherever they are. Without it the
        // targets are on the battlefield, which is the default zone.
        const bool zoneChoice = link.has(QStringLiteral("TgtZone")) && targetZonesSupported(link);
        const bool battlefieldChoice = !link.has(QStringLiteral("TgtZone"));
        if (clean && battlefieldChoice && oneTarget) {
            // The pool is the link's own target; with one candidate the handler takes it without asking.
            spec.definedCards = QStringLiteral("Targeted");
            spec.ownTargets = true;
            spec.mandatory = true;
        } else if (clean && (zoneChoice || battlefieldChoice)) {
            // Any number of targets the link's TargetMin$ / TargetMax$ allows (Command the Dreadhorde, Hunted by The
            // Family).
            spec.definedCards = QStringLiteral("Targeted");
            spec.ownTargets = true;
            spec.mandatory = true;
            spec.targetZoneChoice = true;
            spec.zones = zoneChoice ? targetZoneNames(link) : QStringList{QStringLiteral("Battlefield")};
            spec.graveyard = spec.zones.contains(QLatin1String("Graveyard"));
        } else {
            spec.reasons.append(QStringLiteral("choosecard:validtgts"));
        }
    }
    return spec;
}

namespace
{

QStringList checkChooseCard(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> keys = {"Defined",
                                       "ChoiceZone",
                                       "Choices",
                                       "Amount",
                                       "MinAmount",
                                       "Mandatory",
                                       "ChoiceTitle",
                                       "ValidTgts",
                                       "ChooseEach",
                                       "EachBasicType",
                                       "RememberChosen",
                                       "ImprintChosen",
                                       "Reveal",           // every zone read here is public
                                       "ChoiceController", // written by RepeatEachPlan
                                       "ChoiceOwner",      // written by RepeatEachPlan
                                       "ChoiceGreatest",   // written by RepeatEachPlan
                                       "AILogic",
                                       "ForgetOtherRemembered",
                                       "ForgetChosen",
                                       "ControlledByPlayer",
                                       "AtRandom",
                                       "Secretly",
                                       "StartingWith",
                                       "ControlAndNot",
                                       "EachDifferentPower",
                                       "WithDifferentPowers",
                                       "WithTotalPower"};
    const ChooseCardSpec spec = ChooseCardSpec::parse(ability, svars);
    QSet<QString> allowed = keys;
    if (!spec.definedCards.isEmpty()) {
        allowed.unite({"DefinedCards", "TargetMin", "TargetMax", "TgtPrompt"});
    }
    if (spec.fromRemembered && ability.has(QStringLiteral("DefinedCards"))) {
        allowed.insert(QStringLiteral("DefinedCards")); // DefinedCards$ Remembered: the remembered pool
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    reasons.append(spec.reasons);
    if (spec.definedCards.isEmpty() &&
        (ability.has(QStringLiteral("TargetMax")) || ability.has(QStringLiteral("TargetMin")))) {
        reasons.append(QStringLiteral("choosecard:targets")); // a target count is read only for DefinedCards$ Targeted
    }
    // `Reveal$ True` on a hidden-zone pick is read: the handler reveals the chosen cards after the pick.
    return reasons;
}

/// CHOOSESOURCE-PREVENT: `ChooseSource | Defined$ You | Choices$ ...`: see ChooseSourceSpec.
QStringList checkChooseSource(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> keys = {"Defined", "Choices", "ChoiceTitle", "AILogic", "RememberChosen"};
    QStringList reasons = checkLinkParams(ability, keys, playerChosen);
    if (ability.has(QStringLiteral("RememberChosen")) &&
        ability.param(QStringLiteral("RememberChosen")).trimmed() != QLatin1String("True") &&
        ability.param(QStringLiteral("RememberChosen")).trimmed() != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:ChooseSource.RememberChosen"));
    }
    if (ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("choosesource:defined"));
    }
    reasons.append(ChooseSourceSpec::parse(ability).reasons);
    return reasons;
}

} // namespace

ChooseSourceSpec ChooseSourceSpec::parse(const ScriptAbility &link)
{
    ChooseSourceSpec spec;
    static const QRegularExpression colorSource(
        QStringLiteral("(?<=^|[.+])(White|Blue|Black|Red|Green|Colorless)Source(?=\\+|$)"));
    static const QRegularExpression chosenColorSource(QStringLiteral("(?<=^|[.+])ChosenColorSource(?=\\+|$)"));
    QStringList cards;
    for (const QString &raw : link.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        QString alt = raw.trimmed();
        if (alt == QLatin1String("Emblem") || alt.startsWith(QLatin1String("Emblem."))) {
            continue;
        }
        if (kCardTypes.contains(alt)) {
            alt = QStringLiteral("Card.") + alt; // "Artifact" / "Land" as a source
        }
        if (alt != QLatin1String("Card") && !alt.startsWith(QLatin1String("Card."))) {
            spec.reasons.append(QStringLiteral("choosesource:choices"));
            return spec;
        }
        alt.replace(colorSource, QStringLiteral("\\1"));
        alt.replace(chosenColorSource, QStringLiteral("ChosenColor"));
        cards.append(alt);
    }
    spec.selector = cards.join(QLatin1Char(','));
    if (cards.isEmpty() || !ValidSelector::parse(spec.selector).isSupported()) {
        spec.selector.clear();
        spec.reasons.append(QStringLiteral("choosesource:choices"));
    }
    return spec;
}

ChooseDirectionSpec ChooseDirectionSpec::parse(const ScriptAbility &link)
{
    ChooseDirectionSpec spec;
    const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (defined != QLatin1String("You")) {
        spec.reasons.append(QStringLiteral("choosedirection:defined"));
    }
    return spec;
}

namespace
{

QStringList checkChooseDirection(const ScriptAbility &ability,
                                 bool playerChosen,
                                 const QMap<QString, QString> *svars,
                                 const TriggerScope &scope)
{
    static const QSet<QString> keys = {"Defined"};
    QStringList reasons = checkLinkParams(ability, keys, playerChosen);
    reasons.append(ChooseDirectionSpec::parse(ability).reasons);
    // The direction is only kept for the rest of this resolve, so the next link must be one that reads it. A choice
    // something else reads later (an attack restriction, another resolve) stays manual.
    const QString sub = ability.param(QStringLiteral("SubAbility")).trimmed();
    bool read = !sub.isEmpty() &&
                (!svars || ScriptAbility::parse(svars->value(sub)).param(QStringLiteral("ChangeController")) ==
                               QLatin1String("NextPlayerInChosenDirection"));
    // A closing `DB$ ChooseDirection` of an offered trigger (Mystic Barrier) is kept on the source permanent for the
    // face's own `DefenderNotNearestToYouInChosenDirection` CantAttack static. The server's plan and its trigger
    // runtime set the scope flag (after reading the permanent's own face); the support check instead lifts
    // `choosedirection:unused` for the face's own trigger of that shape (script_support.cpp, checkSupport). A top-level
    // spell or ability never has the scope, so its bare choice stays unused.
    if (!read && svars && sub.isEmpty() && ability.kind == QLatin1String("DB") && scope.keepsDirection) {
        read = true;
    }
    if (!read) {
        reasons.append(QStringLiteral("choosedirection:unused"));
    }
    return reasons;
}

QStringList checkChooseEvenOdd(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    // CHOOSE-EVEN-ODD: the caster picks odd or even. The choice lasts for the rest of this resolve, for any later
    // link reading `cmcChosenEvenOdd`; another player choosing stays manual.
    static const QSet<QString> keys = {"Defined", "SubAbility", "StackDescription", "SpellDescription", "AILogic"};
    QStringList reasons = checkLinkParams(ability, keys, playerChosen, svars);
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (defined != QLatin1String("You")) {
        reasons.append(QStringLiteral("param:ChooseEvenOdd.Defined"));
    }
    return reasons;
}

} // namespace

ChooseNumberSpec ChooseNumberSpec::parse(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    ChooseNumberSpec spec;
    const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (iterationChooser(defined)) {
        // CHOOSE-DEFINED: the player of a RepeatEach pass chooses (`RepeatEachPlayer[:<id>]` in the chain).
        spec.chooserRemembered = true;
        spec.chooserId = rememberedPlayerId(defined);
    } else if (link.param(QStringLiteral("Secretly")).trimmed() == QLatin1String("True") &&
               (defined == QLatin1String("Player") || defined == QLatin1String("Opponent") ||
                defined == QLatin1String("TargetedAndYou")) &&
               (link.has(QStringLiteral("ChooseNumberSubAbility")) || link.has(QStringLiteral("Highest")) ||
                link.has(QStringLiteral("Lowest")) || link.has(QStringLiteral("NotLowest")) ||
                link.has(QStringLiteral("MatchedAbility")) || link.has(QStringLiteral("UnmatchedAbility")))) {
        spec.group = true; // SECRET-NUMBERS
    } else if (defined != QLatin1String("You")) {
        // The enchanted permanent's controller is one player the server finds when the choice is made, and they
        // answer; any other named player or group stays manual.
        if (PlayerSpec::parse(defined).kind == PlayerSpec::Kind::EnchantedController) {
            spec.chooserDefined = defined;
        } else {
            spec.reasons.append(QStringLiteral("choosenumber:defined"));
        }
    }
    // RANDOM-PICKS: the server draws the number from the range; only True is read.
    if (link.has(QStringLiteral("Random"))) {
        if (link.param(QStringLiteral("Random")).trimmed() == QLatin1String("True")) {
            spec.random = true;
        } else {
            spec.reasons.append(QStringLiteral("param:ChooseNumber.Random"));
        }
    }
    // J3: a bound that is not an integer is an expression the server reads when the choice is made.
    const auto computed = [&](const QString &text) {
        if (!svars || text.isEmpty()) {
            return false;
        }
        const CountExpr expr = CountExpr::parseAmount(text, *svars);
        return expr.isSupported() && !expr.usesTarget() && !expr.usesParentTarget();
    };
    bool boundsOk = true;
    bool computedBound = false;
    bool minOk = true;
    bool maxOk = false;
    if (link.has(QStringLiteral("Min"))) {
        const QString text = link.param(QStringLiteral("Min")).trimmed();
        spec.min = text.toInt(&minOk);
        if (!minOk && computed(text)) {
            spec.minExpr = text;
            spec.min = 0;
            minOk = true;
            computedBound = true;
        }
    }
    if (link.has(QStringLiteral("Max"))) {
        const QString text = link.param(QStringLiteral("Max")).trimmed();
        spec.max = text.toInt(&maxOk);
        if (!maxOk && computed(text)) {
            spec.maxExpr = text;
            maxOk = true;
            computedBound = true;
        }
    }
    // Q3b2: no bounds at all (`ChooseAnyNumber$ True`, or neither `Min$` nor `Max$`): any non-negative whole number,
    // asked as a free number. A lone `Min$` ("choose a number greater than 0") is the same with a floor; a range with
    // `ChooseAnyNumber$` stays manual.
    const bool anyNumber = link.param(QStringLiteral("ChooseAnyNumber")).trimmed() == QLatin1String("True");
    if (!link.has(QStringLiteral("Min")) && !link.has(QStringLiteral("Max")) &&
        (anyNumber || !link.has(QStringLiteral("ChooseAnyNumber")))) {
        spec.unbounded = true;
        spec.max = kMaxFree;
        return spec;
    }
    if (link.has(QStringLiteral("Min")) && !link.has(QStringLiteral("Max")) && !anyNumber) {
        if (!minOk || spec.min < 0) {
            spec.reasons.append(QStringLiteral("choosenumber:bounds"));
            return spec;
        }
        spec.unbounded = true;
        spec.max = kMaxFree;
        return spec;
    }
    boundsOk = minOk && maxOk && spec.min >= 0;
    if (!boundsOk) {
        spec.reasons.append(QStringLiteral("choosenumber:bounds")); // missing, unreadable or negative bounds
    } else if (!computedBound && (spec.max < spec.min || spec.max - spec.min + 1 > kMaxOptions)) {
        spec.reasons.append(QStringLiteral("choosenumber:range"));
    }
    return spec;
}

bool ChooseNumberSpec::keptOnSource(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    if (!svars || link.kind != QLatin1String("DB") || !link.param(QStringLiteral("SubAbility")).trimmed().isEmpty() ||
        link.has(QStringLiteral("Secretly")) || link.has(QStringLiteral("Random")) ||
        link.has(QStringLiteral("RememberChosen")) || link.has(QStringLiteral("RememberHighest"))) {
        return false;
    }
    const ChooseNumberSpec spec = parse(link, svars);
    if (spec.group || spec.chooserRemembered || !spec.chooserDefined.isEmpty() || !spec.reasons.isEmpty()) {
        return false;
    }
    // A link another SVar chains to (`SubAbility$ <name>`) belongs to an ability chain, not to a trigger's own
    // execute: the number is read by a later link there, or its source need not be a permanent that keeps it.
    QStringList names;
    for (auto it = svars->cbegin(); it != svars->cend(); ++it) {
        const ScriptAbility same = ScriptAbility::parse(it.value());
        if (same.isValid() && same.kind == link.kind && same.api == link.api && same.params == link.params) {
            names.append(it.key());
        }
    }
    for (const QString &text : *svars) {
        const ScriptAbility other = ScriptAbility::parse(text);
        if (other.isValid() && names.contains(other.param(QStringLiteral("SubAbility")).trimmed())) {
            return false;
        }
    }
    for (const QString &text : *svars) {
        if (text.contains(QLatin1String("Count$ChosenNumber"))) {
            return true;
        }
    }
    return false;
}

QMap<QString, QString> secretNumberSvars(const QMap<QString, QString> &svars, int number)
{
    const QString count = QStringLiteral("Count$ChosenNumber");
    QMap<QString, QString> numbered = svars;
    for (QString &text : numbered) {
        if (text.trimmed() == count || text.trimmed().startsWith(count + QLatin1Char('/'))) {
            text.replace(count, QStringLiteral("Number$%1").arg(number)); // an SVar defined as the number
        } else {
            text.replace(QStringLiteral("$ ") + count, QStringLiteral("$ %1").arg(number)); // a link's literal
        }
    }
    return numbered;
}

namespace
{

QStringList checkChooseNumber(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> keys = {"Defined",        "Min", "Max", "ListTitle", "Random", "RememberChosen",
                                       "RememberHighest"};
    QSet<QString> allowed = keys;
    if (!ability.has(QStringLiteral("Min")) && !ability.has(QStringLiteral("Max"))) {
        allowed.insert(QStringLiteral("ChooseAnyNumber"));
    }
    const ChooseNumberSpec spec = ChooseNumberSpec::parse(ability, svars);
    // SECRET-NUMBERS: the results of a group choice; the chain check reads each sub-ability.
    static const QStringList results = {"ChooseNumberSubAbility", "Highest",         "Lowest", "NotLowest",
                                        "MatchedAbility",         "UnmatchedAbility"};
    if (spec.group) {
        allowed.remove(QStringLiteral("RememberChosen"));
        allowed.remove(QStringLiteral("Random"));
        allowed.insert(QStringLiteral("Secretly"));
        allowed.insert(QStringLiteral("NumbersChosen")); // the marker secret_number_expand.h writes
        for (const QString &key : results) {
            allowed.insert(key);
        }
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    reasons.append(spec.reasons);
    if (spec.group) {
        if (!spec.minExpr.isEmpty() || !spec.maxExpr.isEmpty()) {
            reasons.append(QStringLiteral("choosenumber:bounds"));
        }
    }
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    // RememberChosen$ / RememberHighest$: flags that remember the chosen number (`Count$RememberedNumber`).
    for (const QString &key : {QStringLiteral("RememberChosen"), QStringLiteral("RememberHighest")}) {
        const QString value = ability.param(key).trimmed();
        if (ability.has(key) && value != QLatin1String("True") && value != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ChooseNumber.") + key);
        }
    }
    // The number is only kept for the rest of this resolve, so a later link of the chain must read it. A RepeatEach
    // chain is flattened and drops each link's SubAbility (repeat_each.cpp), so the iteration player's ChooseNumber
    // is judged on the face's SVars alone: its reader is a later link of the same chain.
    bool read = spec.group || !ability.param(QStringLiteral("SubAbility")).trimmed().isEmpty() ||
                iterationChooser(defined) || ChooseNumberSpec::keptOnSource(ability, svars);
    // A remembering ChooseNumber keeps it as a remembered number too, which the later links read that way.
    const bool remembers = ability.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True") ||
                           ability.param(QStringLiteral("RememberHighest")).trimmed() == QLatin1String("True");
    if (read && svars && !spec.group) {
        read = false;
        for (const QString &text : *svars) {
            read = read || text.contains(QLatin1String("Count$ChosenNumber")) ||
                   (remembers && text.contains(QLatin1String("Count$RememberedNumber")));
        }
    }
    if (!read) {
        reasons.append(QStringLiteral("choosenumber:unused"));
    }
    return reasons;
}

} // namespace

void registerChooseChecks(EffectRegistry &registry)
{
    EffectCheck card;
    card.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChooseCard(ability, playerChosen, nullptr);
    };
    card.checkWithSvars = checkChooseCard;
    registry.add(QStringLiteral("ChooseCard"), card);
    EffectCheck source;
    source.check = checkChooseSource;
    registry.add(QStringLiteral("ChooseSource"), source);
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChoose(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkChoose;
    registry.add(QStringLiteral("ChooseType"), check);
    registry.add(QStringLiteral("ChooseColor"), check);
    registry.add(QStringLiteral("NameCard"), check);
    EffectCheck direction;
    direction.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChooseDirection(ability, playerChosen, nullptr, TriggerScope());
    };
    direction.checkWithScope = [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars,
                                  const TriggerScope &scope) {
        return checkChooseDirection(ability, playerChosen, svars, scope);
    };
    direction.checkWithSvars = [](const ScriptAbility &ability, bool playerChosen,
                                  const QMap<QString, QString> *svars) {
        return checkChooseDirection(ability, playerChosen, svars, TriggerScope());
    };
    registry.add(QStringLiteral("ChooseDirection"), direction);
    EffectCheck evenOdd;
    evenOdd.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChooseEvenOdd(ability, playerChosen, nullptr);
    };
    evenOdd.checkWithSvars = checkChooseEvenOdd;
    registry.add(QStringLiteral("ChooseEvenOdd"), evenOdd);
    EffectCheck number;
    number.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChooseNumber(ability, playerChosen, nullptr);
    };
    number.checkWithSvars = checkChooseNumber;
    registry.add(QStringLiteral("ChooseNumber"), number);
}

} // namespace rules
