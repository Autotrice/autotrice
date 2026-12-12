// ChooseType and ChooseColor: the support side. The resolve side is game/effects/choose_handler.cpp in the network
// library. The player picks one value from a closed list through the prompt protocol and the value is stored on the
// source permanent (ServerInfo_Card.chosen), where statics read it as `ChosenType`. Random choices, secret choices, a
// choice made by another player and types read from a zone stay manual.
//
// ChooseDirection: a different pick (left or right, for a later link of the same resolve); its resolve side is the
// ChooseDirectionHandler in the same network file. A choice made by another player stays manual.

#include "../choose_spec.h"
#include "../repeat_each.h"
#include "../effect_registry.h"
#include "../valid_selector.h"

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

ChooseSpec ChooseSpec::parse(const ScriptAbility &link, const QStringList *creatureTypes)
{
    ChooseSpec spec;
    if (link.api == QLatin1String("ChooseColor")) {
        spec.kind = Color;
        spec.options = kColors;
        if (link.has(QStringLiteral("Random")) || link.has(QStringLiteral("TwoColors")) ||
            link.has(QStringLiteral("OrColors")) || link.has(QStringLiteral("ColorsFrom")) ||
            link.has(QStringLiteral("ExcludeColorsFrom")) || link.has(QStringLiteral("Choices")) ||
            link.has(QStringLiteral("UpTo"))) {
            spec.reasons.append(QStringLiteral("choose:color-shape"));
        }
        for (const QString &excluded : splitList(link.param(QStringLiteral("Exclude")))) {
            spec.options.removeAll(capitalised(excluded));
        }
    } else {
        spec.kind = Type;
        const QString type = link.param(QStringLiteral("Type")).trimmed();
        if (link.has(QStringLiteral("AtRandom")) || link.has(QStringLiteral("Secretly")) ||
            link.has(QStringLiteral("MostPrevalentInDefinedZone")) || link.has(QStringLiteral("TypesFromDefined")) ||
            link.has(QStringLiteral("ChooseType2")) || link.has(QStringLiteral("ChooseNoted"))) {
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
        } else if (type == QLatin1String("Card")) {
            spec.options = kCardTypes;
        } else if (type == QLatin1String("Basic Land")) {
            spec.options = kBasicLandTypes;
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
    if (spec.reasons.isEmpty() && spec.options.isEmpty()) {
        spec.reasons.append(QStringLiteral("choose:no-options"));
    }
    return spec;
}

namespace
{

QStringList checkChoose(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> typeKeys = {"Type",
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
                                            "ColorsFrom", "ExcludeColorsFrom", "Choices", "UpTo"};
    const bool color = ability.api == QLatin1String("ChooseColor");
    QStringList reasons = checkLinkParams(ability, color ? colorKeys : typeKeys, playerChosen);
    // Another player making the choice, or one made from a target, would need a prompt for someone else.
    const QString defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (defined != QLatin1String("You")) {
        reasons.append(QStringLiteral("choose:defined"));
    }
    reasons.append(ChooseSpec::parse(ability).reasons);
    return reasons;
}

} // namespace

QStringList checkChooseLink(const ScriptAbility &link)
{
    return checkChoose(link, false);
}

EtbChooseSpec EtbChooseSpec::parseLine(const QString &line, const CardFace &face)
{
    EtbChooseSpec out;
    const QStringList parts = line.split(QLatin1Char(':'));
    if (parts.value(0).trimmed() != QLatin1String("ETBReplacement") ||
        parts.value(1).trimmed() != QLatin1String("Other")) {
        return out;
    }
    const ScriptAbility link = ScriptAbility::parse(face.svars.value(parts.value(2).trimmed()));
    if (!link.isValid() || link.kind != QLatin1String("DB") ||
        (link.api != QLatin1String("ChooseType") && link.api != QLatin1String("ChooseColor"))) {
        return out; // some other "as it enters" choice: not this spec
    }
    out.present = true;
    out.svar = parts.value(2).trimmed();
    out.link = link;
    if (parts.size() != 3) {
        out.unsupported.append(QStringLiteral("etbchoose:variant"));
    }
    for (const QString &reason : checkChooseLink(link)) {
        out.unsupported.append(QStringLiteral("etbchoose:%1").arg(reason));
    }
    return out;
}

EtbChooseSpec EtbChooseSpec::parse(const CardFace &face)
{
    EtbChooseSpec out;
    for (const QString &keyword : face.keywords) {
        const EtbChooseSpec one = parseLine(keyword, face);
        if (!one.present) {
            continue;
        }
        if (out.present) {
            out.unsupported.append(QStringLiteral("etbchoose:several"));
            return out;
        }
        out = one;
    }
    return out;
}

ChooseCardSpec ChooseCardSpec::parse(const ScriptAbility &link)
{
    ChooseCardSpec spec;
    const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    if (isRememberedPlayer(defined)) {
        spec.chooserId = rememberedPlayerId(defined);
    } else if (defined != QLatin1String("You")) {
        spec.reasons.append(QStringLiteral("choosecard:defined"));
    }
    const QString of = link.param(QStringLiteral("ChoiceController")).trimmed();
    spec.ofRememberedPlayer = isRememberedPlayer(of);
    spec.controllerId = rememberedPlayerId(of);
    const QString controlledBy = link.param(QStringLiteral("ControlledByPlayer")).trimmed();
    if (link.has(QStringLiteral("ControlledByPlayer"))) {
        // "a permanent the chooser controls"; Left, Right, Remembered and several choosers stay by hand
        const bool chooser = controlledBy == QLatin1String("Chooser");
        const bool you = controlledBy == QLatin1String("You") && spec.chooserId < 0;
        if ((!chooser && !you) || !of.isEmpty()) {
            spec.reasons.append(QStringLiteral("choosecard:controlledby"));
        }
        spec.chooserCards = chooser || you;
    }
    spec.greatest = link.param(QStringLiteral("ChoiceGreatest")).trimmed();
    const QString zone = link.param(QStringLiteral("ChoiceZone"), QStringLiteral("Battlefield")).trimmed();
    spec.exile = zone == QLatin1String("Exile");
    spec.graveyard = (spec.ofRememberedPlayer || spec.chooserCards) && zone == QLatin1String("Graveyard");
    spec.hand = zone == QLatin1String("Hand");
    if (spec.hand && !of.isEmpty()) {
        // another player's hand is hidden from the chooser
        spec.reasons.append(QStringLiteral("choosecard:zone.Hand"));
    } else if (!spec.exile && !spec.graveyard && !spec.hand && zone != QLatin1String("Battlefield")) {
        spec.reasons.append(QStringLiteral("choosecard:zone.") + zone);
    }
    spec.choices = link.param(QStringLiteral("Choices")).trimmed();
    if (spec.choices.isEmpty()) {
        spec.reasons.append(QStringLiteral("choosecard:no-choices"));
    } else {
        for (const QString &part : ValidSelector::parse(spec.choices).unsupported) {
            spec.reasons.append(QStringLiteral("valid:") + part);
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
    if (link.has(QStringLiteral("ChooseEach"))) {
        for (const QString &part :
             link.param(QStringLiteral("ChooseEach")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
            spec.each.append(part.trimmed());
            for (const QString &bad : ValidSelector::parse(part.trimmed()).unsupported) {
                spec.reasons.append(QStringLiteral("valid:") + bad);
            }
        }
        if (spec.each.isEmpty() || link.has(QStringLiteral("Amount")) || link.has(QStringLiteral("MinAmount")) ||
            !spec.greatest.isEmpty()) {
            spec.reasons.append(QStringLiteral("choosecard:each"));
        }
    }
    spec.forgetOthers = link.param(QStringLiteral("ForgetOtherRemembered")).trimmed() == QLatin1String("True");
    bool ok = true;
    if (link.has(QStringLiteral("Amount"))) {
        spec.amount = link.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        if (!ok || spec.amount < 1) {
            spec.reasons.append(QStringLiteral("choosecard:amount"));
        }
    }
    if (link.has(QStringLiteral("MinAmount"))) {
        spec.minAmount = link.param(QStringLiteral("MinAmount")).trimmed().toInt(&ok);
        if (!ok || spec.minAmount < 0 || spec.minAmount > spec.amount) {
            spec.reasons.append(QStringLiteral("choosecard:amount"));
        }
    }
    spec.mandatory = link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True");
    spec.rememberChosen = link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True");
    spec.imprintChosen = link.param(QStringLiteral("ImprintChosen")).trimmed() == QLatin1String("True");
    return spec;
}

namespace
{

QStringList checkChooseCard(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> keys = {
        "Defined",          "ChoiceZone",           "Choices",    "Amount",         "MinAmount",
        "Mandatory",        "ChoiceTitle",          "ChooseEach", "RememberChosen", "ImprintChosen",
        "Reveal",           // every zone read here is public
        "ChoiceController", // written by RepeatEachPlan
        "ChoiceGreatest",   // written by RepeatEachPlan
        "AILogic",          "ForgetOtherRemembered", "ControlledByPlayer"};
    QStringList reasons = checkLinkParams(ability, keys, playerChosen);
    const ChooseCardSpec spec = ChooseCardSpec::parse(ability);
    reasons.append(spec.reasons);
    if (spec.hand && ability.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True")) {
        reasons.append(QStringLiteral("choosecard:reveal")); // a hidden-hand choice emits no reveal
    }
    return reasons;
}

} // namespace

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

QStringList
checkChooseDirection(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> keys = {"Defined"};
    QStringList reasons = checkLinkParams(ability, keys, playerChosen);
    reasons.append(ChooseDirectionSpec::parse(ability).reasons);
    // The direction is only kept for the rest of this resolve, so the next link must be one that reads it. A choice
    // something else reads later (an attack restriction, another resolve) stays manual.
    const QString sub = ability.param(QStringLiteral("SubAbility")).trimmed();
    const bool read =
        !sub.isEmpty() && (!svars || ScriptAbility::parse(svars->value(sub)).param(QStringLiteral("ChangeController")) ==
                                         QLatin1String("NextPlayerInChosenDirection"));
    if (!read) {
        reasons.append(QStringLiteral("choosedirection:unused"));
    }
    return reasons;
}

} // namespace

void registerChooseChecks(EffectRegistry &registry)
{
    EffectCheck card;
    card.check = checkChooseCard;
    registry.add(QStringLiteral("ChooseCard"), card);
    EffectCheck check;
    check.check = checkChoose;
    registry.add(QStringLiteral("ChooseType"), check);
    registry.add(QStringLiteral("ChooseColor"), check);
    EffectCheck direction;
    direction.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChooseDirection(ability, playerChosen, nullptr);
    };
    direction.checkWithSvars = checkChooseDirection;
    registry.add(QStringLiteral("ChooseDirection"), direction);
}

} // namespace rules
