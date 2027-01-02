// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "combat_restriction.h"

#include "count_expr.h"
#include "goad_static.h"
#include "keyword_grant.h"
#include "rules_primitives.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

/// Parses the selector in @p key (or Card when absent) and records why it can't be used.
ValidSelector selectorParam(const ScriptAbility &ability, const QString &key, QStringList &reasons, bool allowX = false)
{
    const ValidSelector selector =
        ValidSelector::parse(ability.has(key) ? ability.param(key).trimmed() : QStringLiteral("Card"),
                             {.allowX = allowX, .allowY = allowX, .allowNamedVar = allowX});
    for (const QString &part : selector.unsupported) {
        reasons.append(QStringLiteral("selector:") + part);
    }
    return selector;
}

bool parseCount(const ScriptAbility &ability, const QString &key, int &value, QStringList &reasons)
{
    bool ok = false;
    value = ability.param(key).trimmed().toInt(&ok);
    if (!ok || value < 0) {
        reasons.append(QStringLiteral("count:") + ability.param(key));
    }
    return ok;
}

/// Moves the properties ValidSelector can't read out of a single-alternative ValidCard$ into @p tests.
void extractCardTests(ScriptAbility &ability,
                      QList<CombatRestriction::CardTest> &tests,
                      const QString &param = QStringLiteral("ValidCard"))
{
    const bool forBlocker = param == QLatin1String("ValidBlocker");
    using Test = CombatRestriction::CardTest;
    for (auto &[key, value] : ability.params) {
        const int dot = value.indexOf(QLatin1Char('.'));
        if (key != param || dot < 0 || value.contains(QLatin1Char(','))) {
            continue;
        }
        QStringList kept;
        for (const QString &raw : value.mid(dot + 1).trimmed().split(QLatin1Char('+'))) {
            Test test;
            test.negate = raw.startsWith(QLatin1Char('!'));
            const QString prop = test.negate ? raw.mid(1) : raw;
            if (prop.startsWith(QLatin1String("named")) && prop.size() > 5) {
                test.test = Test::Named;
                test.value = prop.mid(5);
            } else if (prop.startsWith(QLatin1String("hasKeywordLandwalk:"))) {
                test.test = Test::Keyword;
                test.value = prop.mid(10);
            } else if (prop == QLatin1String("EnchantedBy Aura.YouCtrl")) {
                test.test = Test::EnchantedByYourAura;
            } else if (prop == QLatin1String("powerLTtoughness")) {
                test.test = Test::ToughnessAbovePower;
            } else if (prop == QLatin1String("cmcEven")) {
                test.test = Test::ManaValueEven;
            } else if (prop == QLatin1String("IsGoaded")) {
                test.test = Test::IsGoaded;
            } else if (prop == QLatin1String("ControlledBy Opponent.castSpellThisTurn") ||
                       prop == QLatin1String("ControlledBy You.castSpellThisTurn")) {
                test.test = Test::ControllerCastSpell;
                test.value = prop.mid(13, prop.indexOf(QLatin1Char('.')) - 13);
            } else if (forBlocker && prop == QLatin1String("noName")) {
                test.test = Test::NoName;
            } else if (forBlocker && prop == QLatin1String("ControlledBy Player.isMonarch")) {
                test.test = Test::ControllerIsMonarch;
            } else if (forBlocker && prop == QLatin1String("ControlledBy EnchantedOwner")) {
                test.test = Test::ControlledByEnchantedOwner;
            } else {
                kept.append(raw);
                continue;
            }
            tests.append(test);
        }
        value = value.left(dot);
        if (!kept.isEmpty()) {
            value += QLatin1Char('.') + kept.join(QLatin1Char('+'));
        }
    }
}

/// Reads a hand or exile presence gate (which StaticCondition doesn't measure) and removes its params.
void extractZoneGate(ScriptAbility &ability, CombatRestriction::ZoneGate &gate)
{
    const QString zone = ability.param(QStringLiteral("PresentZone")).trimmed();
    const QString present = ability.param(QStringLiteral("IsPresent")).trimmed();
    static const QRegularExpression shape(QStringLiteral("^(GE|LE|EQ|NE|GT|LT)([0-9]+)$"));
    const auto compare = shape.match(ability.param(QStringLiteral("PresentCompare"), QStringLiteral("GE1")).trimmed());
    if ((zone != QLatin1String("Hand") && zone != QLatin1String("Exile")) || !compare.hasMatch() ||
        (present != QLatin1String("Card") && present != QLatin1String("Card.YouOwn"))) {
        return;
    }
    gate = {zone, present != QLatin1String("Card"), compare.captured(1), compare.captured(2).toInt()};
    ability.params.removeIf([](const auto &param) {
        return param.first == QLatin1String("IsPresent") || param.first == QLatin1String("PresentZone") ||
               param.first == QLatin1String("PresentCompare");
    });
}

} // namespace

bool CombatRestriction::ZoneGate::holds(int count) const
{
    return op == QLatin1String("GE")   ? count >= value
           : op == QLatin1String("LE") ? count <= value
           : op == QLatin1String("EQ") ? count == value
           : op == QLatin1String("NE") ? count != value
           : op == QLatin1String("GT") ? count > value
                                       : count < value;
}

AttackRequirement AttackRequirement::parse(const ScriptAbility &ability)
{
    AttackRequirement result;
    if (ability.api != QLatin1String("AttackRequirement")) {
        return result;
    }
    // The gate ("as long as ...", a count of creatures) is judged when attackers are declared.
    result.condition = StaticCondition::parseParams(ability);
    if (result.condition.conditional) {
        result.reasons.append(result.condition.reasons);
    }
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || StaticCondition::isGateKey(key) ||
            key == QLatin1String("EffectZone")) {
            continue;
        }
        if (key != QLatin1String("ValidCard") && key != QLatin1String("ValidAttacker")) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    // A requirement from the battlefield or the command zone (an emblem or effect) is read.
    staticZoneOk(ability, {QStringLiteral("Battlefield"), QStringLiteral("Command")}, result.reasons);
    for (const QString &key : {QStringLiteral("ValidCard"), QStringLiteral("ValidAttacker")}) {
        if (!ability.has(key)) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            continue;
        }
        const ValidSelector selector = ValidSelector::parse(ability.param(key).trimmed());
        for (const QString &part : selector.unsupported) {
            result.reasons.append(QStringLiteral("selector:") + part);
        }
        (key == QLatin1String("ValidCard") ? result.ifAttacks : result.mustAttack) = selector;
    }
    return result;
}

/// The NeedsCompanions sentences: `CARDNAME can't attack|block|attack or block alone.` and `CARDNAME can't
/// attack|block unless <who> also|other attack|block.` (<who>: `at least two|three other creatures`, `a creature with
/// greater power`, `a <color>[ or <color>] creature`). False for any other text.
static bool parseCompanionSentence(const QString &text, CombatRestriction &result)
{
    using R = CombatRestriction;
    static const QLatin1String prefix("CARDNAME can't ");
    if (!text.startsWith(prefix) || !text.endsWith(QLatin1Char('.'))) {
        return false;
    }
    QString rest = text.mid(prefix.size());
    rest.chop(1);
    R out;
    out.kind = R::NeedsCompanions;
    out.companionSelector = ValidSelector::parse(QStringLiteral("Creature"));
    const auto setSides = [&out](const QString &verb) {
        out.needsAttackCompanions = verb == QLatin1String("attack or block") || verb == QLatin1String("attack");
        out.needsBlockCompanions = verb == QLatin1String("attack or block") || verb == QLatin1String("block");
        return out.needsAttackCompanions || out.needsBlockCompanions;
    };
    if (rest.endsWith(QLatin1String(" alone"))) {
        if (!setSides(rest.left(rest.size() - 6))) {
            return false;
        }
    } else {
        const int unless = rest.indexOf(QLatin1String(" unless "));
        if (unless < 0) {
            return false;
        }
        const QString verb = rest.left(unless);
        if ((verb != QLatin1String("attack") && verb != QLatin1String("block")) || !setSides(verb)) {
            return false;
        }
        const QString tail = rest.mid(unless + 8);
        const QString doneS = verb + QLatin1Char('s');
        if (tail == QLatin1String("at least two other creatures ") + verb) {
            out.companionCount = 2;
        } else if (tail == QLatin1String("at least three other creatures ") + verb) {
            out.companionCount = 3;
        } else if (tail == QLatin1String("a creature with greater power also ") + doneS) {
            out.greaterPower = true;
        } else if (tail.startsWith(QLatin1String("a ")) && tail.endsWith(QLatin1String(" creature also ") + doneS)) {
            const QStringList &colors = wubrgLowerNames();
            const QString names = tail.mid(2, tail.size() - 2 - 15 - doneS.size());
            QStringList parts;
            for (const QString &color : names.split(QLatin1String(" or "))) {
                if (!colors.contains(color)) {
                    return false;
                }
                parts.append(QStringLiteral("Creature.") + color[0].toUpper() + color.mid(1));
            }
            out.companionSelector = ValidSelector::parse(parts.join(QLatin1Char(',')));
        } else {
            return false;
        }
    }
    result.kind = out.kind;
    result.needsAttackCompanions = out.needsAttackCompanions;
    result.needsBlockCompanions = out.needsBlockCompanions;
    result.companionCount = out.companionCount;
    result.companionSelector = out.companionSelector;
    result.greaterPower = out.greaterPower;
    for (const QString &part : out.companionSelector.unsupported) {
        result.reasons.append(QStringLiteral("selector:") + part);
    }
    return true;
}

bool CombatRestriction::isCompanionOrFilteredKeyword(const QString &keywordText)
{
    const QString text = keywordText.trimmed();
    CombatRestriction probe;
    return (text.startsWith(QLatin1String("MustBeBlockedByAll:")) && !text.section(QLatin1Char(':'), 1, 1).isEmpty()) ||
           parseCompanionSentence(text, probe);
}

CombatRestriction CombatRestriction::fromHiddenKeyword(const QString &keywordText, const ValidSelector &affected)
{
    CombatRestriction result;
    const QString text = keywordText.trimmed();
    if (text == QLatin1String("CARDNAME can't block.")) {
        result.kind = CantBlock;
        result.blocker = affected;
    } else if (text == QLatin1String("CARDNAME can't attack.")) {
        result.kind = CantAttack;
        result.attacker = affected;
    } else if (text == QLatin1String("CARDNAME can't attack or block.")) {
        result.kind = CantAttack;
        result.attacker = affected;
        result.blocker = affected;
        result.alsoCantBlock = true;
    } else if (text == QLatin1String("CARDNAME must be blocked if able.")) {
        result.kind = MustBeBlocked;
        result.attacker = affected;
    } else if (text == QLatin1String("All creatures able to block CARDNAME do so.")) {
        result.kind = AllMustBlock;
        result.attacker = affected;
    } else if (text == QLatin1String("CARDNAME must be blocked by two or more creatures if able.") ||
               text == QLatin1String("CARDNAME must be blocked by exactly one creature if able.")) {
        const bool exactlyOne = text.contains(QLatin1String("exactly one"));
        result.kind = BlockerCount;
        result.attacker = affected;
        result.hasMin = true;
        result.minBlockers = exactlyOne ? 1 : 2;
        result.hasMax = exactlyOne;
        result.maxBlockers = 1;
        result.ifAble = true;
    } else if (text == QLatin1String("CARDNAME can only attack alone.")) {
        result.kind = OnlyAttackAlone;
        result.attacker = affected;
    } else if (text.startsWith(QLatin1String("MustBeBlockedByAll:"))) {
        // MustBeBlockedByAll:<valid>[:reminder]: only the creatures matching <valid> must block it.
        const QString filter = text.section(QLatin1Char(':'), 1, 1).trimmed();
        if (filter.isEmpty()) {
            return result;
        }
        result.kind = AllMustBlock;
        result.attacker = affected;
        result.blocker = ValidSelector::parse(filter);
        result.hasBlockerFilter = true;
        for (const QString &part : result.blocker.unsupported) {
            result.reasons.append(QStringLiteral("selector:") + part);
        }
    } else if (parseCompanionSentence(text, result)) {
        result.attacker = affected;
        result.blocker = affected;
    } else {
        return result;
    }
    for (const QString &part : affected.unsupported) {
        result.reasons.append(QStringLiteral("selector:") + part);
    }
    return result;
}

QStringList CombatRestriction::unreadableX(const QMap<QString, QString> &svars) const
{
    QStringList out;
    for (const ValidSelector *selector : {&attacker, &blocker}) {
        const QString definition = svars.value(selector->xVar).trimmed();
        const bool handSize = (kind == CantAttack || kind == CantBlock) && definition == QLatin1String(HandSizeX);
        const bool boardCount = kind == CantBeBlocked && definition.startsWith(QLatin1String("Count$Valid ")) &&
                                CountExpr::parseAmount(selector->xVar, svars).isSupported();
        // `X:Count$ChosenNumber`: the number an Effect stamped with `SetChosenNumber$`, bound by the combat reader.
        // `ChosenNumber` is the built-in count a `cmcEQChosen` test names directly.
        const bool chosenNumber =
            definition == QLatin1String("Count$ChosenNumber") || selector->xVar == QLatin1String("ChosenNumber");
        if (selector->usesX() && !handSize && !boardCount && !chosenNumber &&
            definition != QLatin1String("Count$CardPower")) {
            out.append(QStringLiteral("x:") + selector->xVar);
        }
    }
    if (!relativeVar.isEmpty()) {
        const QString definition = svars.value(relativeVar).trimmed();
        if (definition != QLatin1String("Count$CardPower") && definition != QLatin1String("Count$CardToughness")) {
            out.append(QStringLiteral("x:") + relativeVar);
        }
    }
    return out;
}

DeclaresCombat DeclaresCombat::parse(const ScriptAbility &ability)
{
    DeclaresCombat result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        (!ability.has(QStringLiteral("DeclaresAttackers")) && !ability.has(QStringLiteral("DeclaresBlockers"))) ||
        ability.has(QStringLiteral("AddHiddenKeyword"))) {
        return result;
    }
    result.present = true;
    ScriptAbility rest = ability;
    auto read = [&rest, &result](const QString &key, bool &flag, Declarer &declarer) {
        if (!rest.has(key)) {
            return;
        }
        flag = true;
        const QString value = rest.param(key).trimmed();
        if (value == QLatin1String("You")) {
            declarer = Controller;
        } else if (value == QLatin1String("AttackingPlayer")) {
            declarer = AttackingPlayer;
        } else {
            result.reasons.append(QStringLiteral("declares:") + value);
        }
        rest.params.removeIf([&key](const auto &param) { return param.first == key; });
    };
    read(QStringLiteral("DeclaresAttackers"), result.attackers, result.attackerDeclarer);
    read(QStringLiteral("DeclaresBlockers"), result.blockers, result.blockerDeclarer);

    QStringList affectedReasons;
    result.affected = continuousAffectedSelector(rest, affectedReasons);
    result.reasons.append(affectedReasons);
    // Only the player forms the server judges (declaresAppliesTo).
    static const QSet<QString> playerForms = {"Player",          "You",         "Opponent", "Player.You",
                                              "Player.Opponent", "Player.Other"};
    const QStringList affectedParts = result.affected.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (affectedParts.isEmpty()) {
        result.reasons.append(QStringLiteral("affected:missing"));
    }
    for (const QString &raw : affectedParts) {
        if (!playerForms.contains(raw.trimmed())) {
            result.reasons.append(QStringLiteral("affected:") + raw.trimmed());
        }
    }
    // "As long as ...": judged when a declaration is made.
    result.condition = StaticCondition::parseParams(rest);
    result.reasons.append(result.condition.reasons);
    static const QSet<QString> allowed = {"Affected", "AffectedDefined", "AffectedZone", "EffectZone"};
    for (const auto &[key, value] : rest.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key) ||
            StaticCondition::isGateKey(key) ||
            result.condition.reasons.contains(attributedParamReason(ability.api, QStringLiteral("param:") + key))) {
            continue;
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }
    const QString affectedZone = rest.param(QStringLiteral("AffectedZone"), QStringLiteral("Battlefield")).trimmed();
    if (affectedZone != QLatin1String("Battlefield")) {
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:AffectedZone")));
    }
    // A restriction from the battlefield or the command zone (an emblem or effect) is read.
    staticZoneOk(rest, {QStringLiteral("Battlefield"), QStringLiteral("Command")}, result.reasons);
    return result;
}

CombatRestriction CombatRestriction::parseImpl(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    CombatRestriction result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode")) {
        return result;
    }
    if (ability.api == QLatin1String("Continuous") && ability.has(QStringLiteral("AddHiddenKeyword"))) {
        // A static that only grants a combat-restricting hidden keyword. Anything else it also does
        // (power, keywords, ...) stays with the other parsers.
        // A keyword grant on the same line is read by KeywordGrant: judge it without the hidden keyword, which is
        // this reader's.
        ScriptAbility keywordLine = ability;
        keywordLine.params.removeIf([](const auto &param) { return param.first == QLatin1String("AddHiddenKeyword"); });
        for (const auto &[key, value] : ability.params) {
            if (key.startsWith(QLatin1String("Add")) || key.startsWith(QLatin1String("Remove")) ||
                key.startsWith(QLatin1String("Set")) || key == QLatin1String("GainControl") ||
                key == QLatin1String("CharacteristicDefining")) {
                // Additive P/T rides along ("gets +1/+1 and can only attack alone"); PtStatic reads that half and
                // checkCombatRestriction refuses the line when it can't. A keyword grant does the same through
                // KeywordGrant.
                if (key == QLatin1String("AddPower") || key == QLatin1String("AddToughness") ||
                    (key == QLatin1String("AddKeyword") && KeywordGrant::parse(keywordLine).supported())) {
                    continue;
                }
                if (key != QLatin1String("AddHiddenKeyword")) {
                    return result;
                }
            }
        }
        QStringList affectedReasons;
        const QString affected = continuousAffectedSelector(ability, affectedReasons);
        result = fromHiddenKeyword(ability.param(QStringLiteral("AddHiddenKeyword")), ValidSelector::parse(affected));
        if (result.kind == None) {
            return result;
        }
        result.reasons.append(affectedReasons);
        // "As long as ...": the server evaluates the gate when it judges the combat.
        result.condition = StaticCondition::parseParams(ability);
        result.reasons.append(result.condition.reasons);
        if (result.condition.hasPresence && result.condition.presentSelector.usesDefender()) {
            result.reasons.append(QStringLiteral("selector:DefenderCtrl")); // only CantBlockBy is judged per attack
        }
        static const QSet<QString> allowed = {"Affected",   "AffectedDefined", "AffectedZone", "AddHiddenKeyword",
                                              "EffectZone", "AddPower",        "AddToughness"};
        // A keyword grant or Goad on the same line is read by its own server path (KeywordGrant / GoadStatic).
        const bool keywordGranted =
            ability.has(QStringLiteral("AddKeyword")) && KeywordGrant::parse(keywordLine).supported();
        const bool goadGranted = ability.has(QStringLiteral("Goad")) && GoadStatic::parse(ability).supported();
        for (const auto &[key, value] : ability.params) {
            if (!isIgnoredParam(key) && key != QLatin1String("Secondary") && !allowed.contains(key) &&
                !StaticCondition::isGateKey(key) &&
                !result.condition.reasons.contains(
                    attributedParamReason(ability.api, QStringLiteral("param:") + key))) {
                if ((key == QLatin1String("AddKeyword") && keywordGranted) ||
                    (key == QLatin1String("Goad") && goadGranted)) {
                    continue;
                }
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
        const QString affectedZone =
            ability.param(QStringLiteral("AffectedZone"), QStringLiteral("Battlefield")).trimmed();
        if (affectedZone != QLatin1String("Battlefield")) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:AffectedZone")));
        }
        // A restriction from the battlefield or the command zone (an emblem or effect) is read.
        staticZoneOk(ability, {QStringLiteral("Battlefield"), QStringLiteral("Command")}, result.reasons);
        return result;
    }
    if (ability.api == QLatin1String("Continuous")) {
        // Who chooses the affected players' attackers / blockers (a controller override).
        result.declares = DeclaresCombat::parse(ability);
        if (result.declares.present) {
            result.kind = Declares;
            result.condition = result.declares.condition;
            result.reasons = result.declares.reasons;
            return result;
        }
    }
    // Which parameter names the attacker and the blocker, and the other keys each mode understands.
    QString attackerKey;
    QString blockerKey;
    QSet<QString> allowed = {"EffectZone"};
    QString mode = ability.api;
    // A `Continuous`-led line (`Continuous,CantAttack,CantBlock,CantBeActivated`) hosts one static
    // per mode, all sharing the parameters; its Affected$/AffectedDefined$ belong to the Continuous part.
    bool hosted = false;
    if (mode.contains(QLatin1Char(','))) {
        // Combined statics: `CantAttack,CantBlock` (+ CantBeActivated / CantCrew / CantTransform), optionally led
        // by `Continuous`. Only the combat modes are enforced here; the others stay manual (CantBeActivated is read
        // by CastRestriction) or are named.
        const QStringList modes = mode.split(QLatin1Char(','), Qt::SkipEmptyParts);
        hosted = modes.contains(QLatin1String("Continuous"));
        const bool attack = modes.contains(QLatin1String("CantAttack"));
        const bool block = modes.contains(QLatin1String("CantBlock"));
        if (attack || block) {
            for (const QString &part : modes) {
                if (part == QLatin1String("Continuous") || part == QLatin1String("CantAttack") ||
                    part == QLatin1String("CantBlock") || part == QLatin1String("CantCrew") ||
                    part == QLatin1String("CantTransform")) {
                    continue;
                }
                if (part == QLatin1String("CantBeActivated")) {
                    result.manualModes.append(part);
                } else {
                    result.reasons.append(QStringLiteral("mode:") + part);
                }
            }
            mode = attack ? QStringLiteral("CantAttack") : QStringLiteral("CantBlock");
            result.alsoCantBlock = attack && block;
            if (!result.manualModes.isEmpty()) {
                allowed |= {"ValidSA", "AffectedZone"};
            }
            if (hosted) {
                allowed |= {"Affected", "AffectedDefined", "IgnoreEffectCost"};
            }
        }
    }
    if (mode == QLatin1String("CantBlockBy")) {
        result.kind = CantBeBlocked;
        attackerKey = QStringLiteral("ValidAttacker");
        blockerKey = QStringLiteral("ValidBlocker");
        allowed |= {"ValidAttacker", "ValidBlocker", "ValidAttackerRelative"};
    } else if (mode == QLatin1String("CantAttack")) {
        result.kind = CantAttack;
        attackerKey = QStringLiteral("ValidCard");
        allowed |= {"ValidCard", "Target"};
        if (result.alsoCantBlock) {
            blockerKey = QStringLiteral("ValidCard");
        }
    } else if (mode == QLatin1String("CantBlock")) {
        result.kind = CantBlock;
        blockerKey = QStringLiteral("ValidCard");
        allowed.insert(QStringLiteral("ValidCard"));
    } else if (mode == QLatin1String("MustAttack")) {
        result.kind = MustAttack;
        attackerKey = QStringLiteral("ValidCreature");
        // AffectedZone$ Battlefield is the ordinary case (Siren's Call's "attack this turn if able"): the affected
        // creatures are on the battlefield. Any other zone is refused below.
        allowed |= {"ValidCreature", "MustAttack", "AffectedZone"};
    } else if (mode == QLatin1String("MustBlock")) {
        result.kind = MustBlock;
        blockerKey = QStringLiteral("ValidCreature");
        allowed.insert(QStringLiteral("ValidCreature"));
    } else if (mode == QLatin1String("CantAttackUnless")) {
        result.kind = AttackCost;
        attackerKey = QStringLiteral("ValidCard");
        allowed |= {"ValidCard", "Cost", "Target", "RememberingAttacker"};
    } else if (mode == QLatin1String("CantBlockUnless")) {
        result.kind = BlockCost;
        attackerKey = QStringLiteral("Attacker");
        blockerKey = QStringLiteral("ValidCard");
        allowed |= {"ValidCard", "Attacker", "Cost"};
    } else if (mode == QLatin1String("MinMaxBlocker")) {
        result.kind = BlockerCount;
        attackerKey = QStringLiteral("ValidCard");
        allowed |= {"ValidCard", "Min", "Max"};
    } else if (mode == QLatin1String("CanAttackDefender")) {
        result.kind = IgnoreDefender;
        attackerKey = QStringLiteral("ValidCard");
        allowed.insert(QStringLiteral("ValidCard"));
        if (ability.has(QStringLiteral("ValidAttacked"))) {
            allowed.insert(QStringLiteral("ValidAttacked"));
            if (ability.param(QStringLiteral("ValidAttacked")).trimmed() ==
                QLatin1String("Player.attackedYouTheirLastTurn")) {
                result.defenderAttackedYouLastTurn = true;
            } else {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidAttacked")));
            }
        }
    } else if (mode == QLatin1String("CanAttackIfHaste")) {
        result.kind = HasteAttack;
        attackerKey = QStringLiteral("ValidCard");
        allowed |= {"ValidCard", "ValidTarget"};
        if (ability.has(QStringLiteral("ValidTarget"))) {
            // Only the shape that means "whatever the controller's opponents own"; any other target filter is unread.
            const QStringList parts =
                ability.param(QStringLiteral("ValidTarget")).split(QLatin1Char(','), Qt::SkipEmptyParts);
            QStringList trimmed;
            for (const QString &part : parts) {
                trimmed.append(part.trimmed());
            }
            trimmed.sort();
            if (trimmed == QStringList{QStringLiteral("Opponent"), QStringLiteral("Planeswalker.OppCtrl")}) {
                result.hasteOpponentsOnly = true;
            } else {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidTarget")));
            }
        }
    } else if (mode == QLatin1String("BlockTapped")) {
        result.kind = BlockTapped;
        attackerKey = QStringLiteral("ValidCard");
        allowed.insert(QStringLiteral("ValidCard"));
    } else if (mode == QLatin1String("CanBlockIfReach")) {
        result.kind = ReachBlock;
        attackerKey = QStringLiteral("ValidAttacker");
        blockerKey = QStringLiteral("ValidBlocker");
        allowed |= {"ValidAttacker", "ValidBlocker"};
    } else if (mode == QLatin1String("PlayerMustAttack")) {
        result.kind = PlayerMustAttack;
        allowed.insert(QStringLiteral("ValidPlayer"));
        if (ability.has(QStringLiteral("MustAttack"))) {
            // "attack you or a planeswalker you control": the creature must go at the controller or their walkers.
            const QString target = ability.param(QStringLiteral("MustAttack")).trimmed();
            QStringList parts = splitTrimmed(target, QLatin1Char(','));
            parts.sort();
            if (parts == QStringList{QStringLiteral("Planeswalker.YouCtrl"), QStringLiteral("You")}) {
                result.defenderMask = ControllerPlayer;
                result.defender = target;
                allowed.insert(QStringLiteral("MustAttack"));
            } else {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:MustAttack")));
            }
        }
        const QString players = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        if (players != QLatin1String("Opponent")) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidPlayer")));
        }
    } else if (mode == QLatin1String("CombatDamageToughness")) {
        result.kind = ToughnessDamage;
        attackerKey = QStringLiteral("ValidCard");
        allowed.insert(QStringLiteral("ValidCard"));
    } else if (mode == QLatin1String("CombatDamageNegatePower")) {
        result.kind = NegativePowerDamage;
        attackerKey = QStringLiteral("ValidCard");
        allowed.insert(QStringLiteral("ValidCard"));
    } else if (mode == QLatin1String("AssignNoCombatDamage")) {
        result.kind = NoCombatDamage;
        attackerKey = QStringLiteral("ValidCard");
        allowed.insert(QStringLiteral("ValidCard"));
    } else if (mode == QLatin1String("AssignCombatDamageAsUnblocked")) {
        result.kind = AssignUnblocked;
        attackerKey = QStringLiteral("ValidCard");
        // `Optional$ True` ("you may"): the attacker's controller chooses at combat damage (the server asks).
        allowed.insert(QStringLiteral("ValidCard"));
        allowed.insert(QStringLiteral("Optional"));
        result.optional = ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
    } else {
        return result;
    }

    ScriptAbility rest = ability;
    if (result.kind == CantBeBlocked) {
        extractCardTests(rest, result.blockerTests, blockerKey);
        if (ability.has(QStringLiteral("ValidAttackerRelative"))) {
            static const QRegularExpression shape(
                QStringLiteral("^Creature\\.(power|toughness)(GE|LE|EQ|GT|LT)([A-Za-z]+)$"));
            const auto match = shape.match(ability.param(QStringLiteral("ValidAttackerRelative")).trimmed());
            if (match.hasMatch() && !ability.has(attackerKey)) {
                result.relativeStat = match.captured(1);
                result.relativeOp = match.captured(2);
                result.relativeVar = match.captured(3);
            } else {
                result.reasons.append(
                    attributedParamReason(ability.api, QStringLiteral("param:ValidAttackerRelative")));
            }
        }
    }
    if (result.kind == ToughnessDamage || result.kind == NegativePowerDamage) {
        extractCardTests(rest, result.cardTests);
    }
    if (result.kind == CantAttack || result.kind == CantBlock) {
        extractCardTests(rest, result.cardTests);
        extractZoneGate(rest, result.zoneGate);
        if (rest.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Monarch")) {
            result.whileMonarch = true;
            rest.params.removeIf([](const auto &param) { return param.first == QLatin1String("Condition"); });
        }
    }
    // The gate: CheckSVar/IsPresent/Condition ... the server evaluates it at declare time.
    result.condition = StaticCondition::parseParams(rest);
    if (result.condition.conditional) {
        result.reasons.append(result.condition.reasons);
        allowed |= {"IsPresent", "PresentCompare", "PresentZone", "CheckSVar", "SVarCompare", "Condition"};
    }
    if (result.kind == BlockCost && result.condition.hasPresence && result.condition.presentSelector.usesDefender()) {
        result.reasons.append(QStringLiteral("selector:DefenderCtrl")); // only CantBlockBy is judged per attack
    }
    if (result.kind == CantAttack) {
        allowed.insert(QStringLiteral("UnlessDefender"));
        result.defenderNotNearestChosen =
            rest.param(QStringLiteral("DefenderNotNearestToYouInChosenDirection")).trimmed() == QLatin1String("True");
        if (svars && result.defenderNotNearestChosen && !result.alsoCantBlock) {
            // A face's own static (not an Effect's) can read the direction its permanent chose as it entered; the
            // caller checks the face has that choice.
            allowed.insert(QStringLiteral("DefenderNotNearestToYouInChosenDirection"));
        }
    }
    if (hosted) {
        // The Continuous part's affected set must be one the server can name. The payment to ignore the static is not
        // offered, so a line with one is left to the players.
        if (rest.has(QStringLiteral("Affected")) || rest.has(QStringLiteral("AffectedDefined"))) {
            continuousAffectedSelector(rest, result.reasons);
        }
        if (rest.has(QStringLiteral("IgnoreEffectCost"))) {
            result.reasons.append(QStringLiteral("param:Continuous.IgnoreEffectCost"));
        }
    }
    for (const auto &[key, value] : rest.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key)) {
            continue;
        }
        if (result.condition.conditional &&
            result.condition.reasons.contains(attributedParamReason(ability.api, QStringLiteral("param:") + key))) {
            continue; // already named by the condition
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }
    if (ability.has(QStringLiteral("UnlessDefender")) && result.kind == CantAttack) {
        const QStringList parts =
            ability.param(QStringLiteral("UnlessDefender")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (parts.isEmpty()) {
            result.reasons.append(QStringLiteral("unless:"));
        }
        for (const QString &rawPart : parts) {
            DefenderTest test;
            QString part = rawPart.trimmed();
            if (part.startsWith(QLatin1Char('!'))) {
                test.negate = true;
                part = part.mid(1);
            }
            if (part == QLatin1String("isMonarch")) {
                test.test = DefenderTest::Monarch;
            } else if (part == QLatin1String("IsPoisoned")) {
                test.test = DefenderTest::Poisoned;
            } else if (part == QLatin1String("hasFewerCreaturesInPlayThanYou")) {
                test.test = DefenderTest::FewerCreatures;
            } else if (part == QLatin1String("hasFewerLandsInPlayThanYou")) {
                test.test = DefenderTest::FewerLands;
            } else if (part.startsWith(QLatin1String("HasCardsInGraveyard_Card_GE"))) {
                test.test = DefenderTest::GraveyardAtLeast;
                bool ok = false;
                test.count = part.mid(27).toInt(&ok);
                if (!ok) {
                    result.reasons.append(QStringLiteral("unless:") + part);
                }
            } else if ((part.startsWith(QLatin1String("controls")) && part.size() > 8) ||
                       (part.startsWith(QLatin1String("Permanent.")) && !test.negate &&
                        !result.unlessDefender.isEmpty() &&
                        result.unlessDefender.last().test == DefenderTest::Controls &&
                        !result.unlessDefender.last().negate)) {
                // `controlsA,Permanent.b`: the second alternative of the same controls test.
                test.test = DefenderTest::Controls;
                test.selector = ValidSelector::parse(part.startsWith(QLatin1String("controls")) ? part.mid(8) : part);
                if (!test.selector.unsupported.isEmpty()) {
                    result.reasons.append(QStringLiteral("unless:") + part);
                }
            } else {
                result.reasons.append(QStringLiteral("unless:") + part);
                continue;
            }
            result.unlessDefender.append(test);
        }
    }
    // A static from the command zone (an emblem or effect) is as active as one on the battlefield.
    staticZoneOk(ability, {QStringLiteral("Battlefield"), QStringLiteral("Command")}, result.reasons);
    // A MustAttack requirement only makes sense for creatures on the battlefield; any other affected zone is not
    // enforced and keeps its reason.
    if (result.kind == MustAttack && ability.has(QStringLiteral("AffectedZone")) &&
        ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Battlefield")) {
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:AffectedZone")));
    }

    const bool allowX = result.kind == CantBeBlocked || result.kind == CantAttack || result.kind == CantBlock;
    if (!attackerKey.isEmpty()) {
        result.attacker = selectorParam(rest, attackerKey, result.reasons, allowX);
    }
    if (!blockerKey.isEmpty()) {
        result.blocker = selectorParam(rest, blockerKey, result.reasons, allowX);
    }
    if (ability.has(QStringLiteral("Target"))) {
        result.defender = ability.param(QStringLiteral("Target")).trimmed();
        const QStringList parts = result.defender.split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (parts.isEmpty()) {
            result.reasons.append(QStringLiteral("defender:"));
        }
        for (const QString &rawPart : parts) {
            const QString part = rawPart.trimmed();
            if (part == QLatin1String("You")) {
                result.defenderMask |= ControllerPlayer;
                continue;
            }
            if (part == QLatin1String("Player.attackedBySourceThisTurn")) {
                result.targetAttackedBySourceThisTurn = true;
                continue;
            }
            // "can't attack its owner": the owner only, so the owner's planeswalkers stay attackable.
            if (part == QLatin1String("Player.CardOwner") && result.kind == CantAttack) {
                result.defenderMask |= CardOwner;
                continue;
            }
            // "can't attack the planeswalkers its owner controls": judged by the walker's current controller.
            if (part == QLatin1String("Planeswalker.ControlledBy Player.CardOwner") && result.kind == CantAttack) {
                result.defenderMask |= CardOwnerWalkers;
                continue;
            }
            // A player the Effect stored: remembered (`RememberObjects$`) or chosen (`ChoosePlayer`). The server
            // compares the attacked player with it when the static is judged.
            if (part == QLatin1String("Player.IsRemembered") || part == QLatin1String("Player.Remembered") ||
                part == QLatin1String("RememberedPlayer")) {
                result.defenderMask |= RememberedPlayer;
                continue;
            }
            if (part == QLatin1String("ChosenPlayer") || part == QLatin1String("Player.Chosen")) {
                result.defenderMask |= ChosenPlayer;
                continue;
            }
            // A permanent/planeswalker/battle selector (ValidCard$ syntax): `Planeswalker.YouCtrl`,
            // `Jace.YouCtrl`, `Card.Self`, `Permanent.OppCtrl`, matched against the attacked card's facts.
            const ValidSelector selector = ValidSelector::parse(part);
            if (!selector.isSupported()) {
                result.reasons.append(QStringLiteral("defender:") + part);
                continue;
            }
            result.defenderSelectors.append(selector);
        }
    }
    if (result.kind == MustAttack && ability.has(QStringLiteral("MustAttack"))) {
        // "attacks you / another player / this planeswalker / that remembered or chosen player if able".
        result.defender = ability.param(QStringLiteral("MustAttack")).trimmed();
        if (result.defender == QLatin1String("You")) {
            result.defenderMask = ControllerPlayer;
        } else if (result.defender == QLatin1String("Player.Other")) {
            result.defenderMask = OtherPlayer;
        } else if (result.defender == QLatin1String("EffectSource")) {
            result.defenderMask = SourcePermanent;
        } else if (result.defender == QLatin1String("EnchantedController")) {
            result.defenderMask = EnchantedController;
        } else if (result.defender == QLatin1String("Player")) {
            // Any player: it attacks if able, no defender to name.
        } else if (result.defender == QLatin1String("ChosenPlayer") ||
                   result.defender == QLatin1String("Player.Chosen")) {
            result.defenderMask = ChosenPlayer;
        } else if (result.defender == QLatin1String("Remembered") ||
                   result.defender == QLatin1String("Player.IsRemembered") ||
                   result.defender == QLatin1String("RememberedPlayer")) {
            result.defenderMask = RememberedPlayer;
        } else {
            result.reasons.append(QStringLiteral("defender:") + result.defender);
        }
    }
    if (result.kind == AttackCost && ability.has(QStringLiteral("RememberingAttacker"))) {
        // `RememberingAttacker$ True`: the cost is priced from each attacker (Nils, Discipline Enforcer).
        if (ability.param(QStringLiteral("RememberingAttacker")).trimmed() == QLatin1String("True")) {
            result.rememberingAttacker = true;
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:RememberingAttacker")));
        }
    }
    if (result.kind == AttackCost || result.kind == BlockCost) {
        result.hasCost = ability.has(QStringLiteral("Cost"));
        if (result.hasCost) {
            const QString costText = ability.param(QStringLiteral("Cost")).trimmed();
            result.cost = Cost::parse(costText);
            // `Cost$ XChosen` (War Cadence, War Tax): the number the Effect stamped with `SetChosenNumber$`, read
            // from the effect when it is judged. A plain X the player must be told the value of stays manual.
            if (costText == QLatin1String("XChosen") || costText == QLatin1String("ChosenNumber") ||
                costText == QLatin1String("Count$ChosenNumber")) {
                result.costVar = costText;
            } else {
                // `Cost$ X/Y/Z` (War Cadence) and any named SVar the card defines as a count (Whipgrass Entangler's
                // `Cost$ WhipgrassClericNum`). The server prices it from the same SVar when the attack is declared.
                // Counts of the board, the hand size (public; what is in the hand is not) or the source's own
                // counters; an announced or chosen X is not known here. A `RememberingAttacker$ True` line prices from
                // the attacker instead, so its `Remembered$CardCounters.<KIND|ALL>` SVar is read there.
                bool varCostReadable = false;
                if (svars && !costText.isEmpty() && svars->contains(costText)) {
                    const QString definition = svars->value(costText).trimmed();
                    const bool attackerCounters =
                        result.rememberingAttacker && definition.startsWith(QLatin1String("Remembered$CardCounters."));
                    if ((definition.startsWith(QLatin1String("Count$Valid ")) ||
                         definition == QLatin1String(HandSizeX) ||
                         definition.startsWith(QLatin1String("Count$CardCounters.")) || attackerCounters) &&
                        (attackerCounters || CountExpr::parseAmount(costText, *svars).isSupported())) {
                        result.costVar = costText;
                        result.costFromAttacker = attackerCounters;
                        varCostReadable = true;
                    }
                }
                if (!varCostReadable) {
                    result.reasons.append(result.cost.unknownTokens.isEmpty()
                                              ? QStringList()
                                              : QStringList{QStringLiteral("cost:unknown")});
                    if (result.kind == BlockCost && costText == QLatin1String("X")) {
                        // an X the player must be told the value of
                        result.reasons.append(QStringLiteral("cost:unknown"));
                    }
                }
            }
        } else {
            result.reasons.append(QStringLiteral("cost:missing"));
        }
    }
    if (result.kind == BlockerCount) {
        result.hasMin = ability.has(QStringLiteral("Min"));
        result.hasMax = ability.has(QStringLiteral("Max"));
        if (result.hasMin) {
            // `Min$ All`: can't be blocked unless every creature the defender controls blocks it.
            if (ability.param(QStringLiteral("Min")).trimmed() == QLatin1String("All")) {
                result.minAll = true;
            } else {
                parseCount(ability, QStringLiteral("Min"), result.minBlockers, result.reasons);
            }
        }
        if (result.hasMax) {
            parseCount(ability, QStringLiteral("Max"), result.maxBlockers, result.reasons);
        }
        if (!result.hasMin && !result.hasMax) {
            result.reasons.append(QStringLiteral("count:missing"));
        }
    }
    return result;
}

CombatRestriction CombatRestriction::parse(const ScriptAbility &ability)
{
    return parseImpl(ability, nullptr);
}

CombatRestriction CombatRestriction::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    return parseImpl(ability, &svars);
}

QString landwalkSelectorText(const QString &keyword)
{
    const QString text = keyword.trimmed();
    if (isChosenTypeLandwalk(text) || isYourBasicLandwalk(text)) {
        return {}; // resolved from the board by the caller (the chosen type, the controller's basics)
    }
    if (text.startsWith(QLatin1String("Landwalk:"))) {
        // The reminder text ("Landwalk:Land.nonBasic:Nonbasic land") is the third field.
        return text.section(QLatin1Char(':'), 1, 1).trimmed();
    }
    static const QStringList basics = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    for (const QString &basic : basics) {
        if (text == basic + QLatin1String("walk")) {
            return basic;
        }
    }
    return {};
}

} // namespace rules
