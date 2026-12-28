// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "ability_facts.h"

#include "ability_grant.h"
#include "cost.h"

#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{
const QStringList &basicLandTypes()
{
    static const QStringList types = {QStringLiteral("Plains"), QStringLiteral("Island"), QStringLiteral("Swamp"),
                                      QStringLiteral("Mountain"), QStringLiteral("Forest")};
    return types;
}

QStringList namesIn(const ScriptAbility &line, const QString &key)
{
    QStringList names;
    for (const QString &name : line.param(key).split(QStringLiteral(" & "), Qt::SkipEmptyParts)) {
        names.append(name.trimmed());
    }
    return names;
}

/// What an ability's whole effect does, as far as CR 605.1 asks.
struct ManaReach
{
    bool mana = false;    ///< some link adds mana
    bool targets = false; ///< some link has a target: not a mana ability
    bool unread = false;  ///< a link names an SVar the face doesn't have
    QStringList letters;  ///< types of mana its links add
    bool lettersKnown = true;
};

/// `Produced$` of one Mana link; ManaReflected and the chosen, noted or identity colours can't be listed.
void readProduced(const ScriptAbility &link, ManaReach &reach)
{
    QStringList words = link.param(QStringLiteral("Produced")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (link.api != QLatin1String("Mana") || words.isEmpty()) {
        reach.lettersKnown = false;
        return;
    }
    if (words.first() == QLatin1String("Combo")) {
        words.removeFirst();
    }
    static const QString symbols = QStringLiteral("WUBRGC");
    for (const QString &word : words) {
        if (word == QLatin1String("Any") || word == QLatin1String("AnyDifferent")) {
            reach.letters.append({QStringLiteral("W"), QStringLiteral("U"), QStringLiteral("B"), QStringLiteral("R"),
                                  QStringLiteral("G")});
        } else if (word.size() == 1 && symbols.contains(word)) {
            reach.letters.append(word);
        } else {
            reach.lettersKnown = false;
        }
    }
}

/// Follows @p link and every part that resolves with it (SubAbility$, the branches of a coin flip, a die roll or a
/// choice). A delayed trigger or a granted ability it sets up is not part of its own effect.
void followLinks(const CardFace &face, const ScriptAbility &link, QSet<QString> &seen, ManaReach &reach)
{
    reach.targets = reach.targets || link.has(QStringLiteral("ValidTgts"));
    if ((link.api == QLatin1String("Mana") || link.api == QLatin1String("ManaReflected")) &&
        link.param(QStringLiteral("Amount")).trimmed() != QLatin1String("0")) {
        reach.mana = true;
        readProduced(link, reach);
    }
    for (const auto &[key, value] : link.params) {
        const bool sub = key.endsWith(QLatin1String("SubAbility")) || key.endsWith(QLatin1String("SubAbilities"));
        if (!sub && key != QLatin1String("Choices")) {
            continue;
        }
        for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            // `ResultSubAbilities$ 1:DBSac,2:AddW`: the SVar follows the result.
            const QString name = part.mid(part.lastIndexOf(QLatin1Char(':')) + 1).trimmed();
            const auto svar = face.svars.constFind(name);
            if (svar == face.svars.cend()) {
                reach.unread = reach.unread || sub; // Choices$ is a selector for most effects
                continue;
            }
            if (seen.contains(name)) {
                continue;
            }
            seen.insert(name);
            const ScriptAbility next = ScriptAbility::parse(*svar);
            if (next.kind == QLatin1String("DB") || next.kind == QLatin1String("AB") ||
                next.kind == QLatin1String("SP")) {
                followLinks(face, next, seen, reach);
            }
        }
    }
}

ManaReach manaReachOf(const CardFace &face, const ScriptAbility &line)
{
    ManaReach reach;
    QSet<QString> seen;
    followLinks(face, line, seen, reach);
    return reach;
}

/// `Affected$ You` / `Player.Opponent`: a keyword a player has gives no card an ability.
bool affectsPlayersOnly(const ScriptAbility &line)
{
    const QStringList parts = line.param(QStringLiteral("Affected")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    static const QSet<QString> players = {"You", "Opponent", "Player"};
    return !parts.isEmpty() && std::all_of(parts.cbegin(), parts.cend(), [](const QString &part) {
        return players.contains(part.section(QLatin1Char('.'), 0, 0).trimmed());
    });
}

bool grantsAbilityChangingStatic(const CardFace &face, const ScriptAbility &line, int depth)
{
    for (const QString &name : namesIn(line, QStringLiteral("AddStaticAbility"))) {
        const ScriptAbility granted = ScriptAbility::parse(face.svars.value(name));
        if (depth > 3 || granted.has(QStringLiteral("AddAbility")) || granted.has(QStringLiteral("GainsAbilitiesOf")) ||
            granted.has(QStringLiteral("GainsAbilitiesOfDefined")) ||
            granted.has(QStringLiteral("RemoveNonManaAbilities")) || changesLandTypes(granted) ||
            grantsAbilityChangingStatic(face, granted, depth + 1)) {
            return true;
        }
        for (const QString &keyword : namesIn(granted, QStringLiteral("AddKeyword"))) {
            if (keywordAbility(keyword) != KeywordAbility::None) {
                return true;
            }
        }
    }
    return false;
}

bool staticMayCarry(const CardFace &face, const ScriptAbility &line, const QString &key, int depth)
{
    if (line.has(key)) {
        return true;
    }
    if (!line.has(QStringLiteral("AddStaticAbility"))) {
        return false;
    }
    const QStringList names = namesIn(line, QStringLiteral("AddStaticAbility"));
    if (names.isEmpty() || depth > 3) {
        return true; // nothing to read, or a chain too long to follow (it may name itself)
    }
    return std::any_of(names.cbegin(), names.cend(), [&](const QString &name) {
        const ScriptAbility granted = grantedAbilityLine(face, name);
        return !granted.isValid() || staticMayCarry(face, granted, key, depth + 1);
    });
}
} // namespace

bool isManaAbility(const CardFace &face, const ScriptAbility &line)
{
    return (line.api == QLatin1String("Mana") || line.api == QLatin1String("ManaReflected")) &&
           !isLoyaltyAbility(line) && !manaReachOf(face, line).targets;
}

KeywordAbility keywordAbility(const QString &keyword)
{
    const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed().toLower();
    static const QSet<QString> activated = {
        "aura swap",   "class",   "commander ninjutsu", "craft",      "crew",     "cycling",     "embalm",
        "encore",      "equip",   "eternalize",         "fortify",    "level up", "ninjutsu",    "reconfigure",
        "reinforce",   "saddle",  "scavenge",           "specialize", "station",  "transfigure", "transmute",
        "typecycling", "unearth",
    };
    if (name == QLatin1String("outlast")) {
        return KeywordAbility::ActivatedTap;
    }
    if (activated.contains(name)) {
        const Cost cost = Cost::parse(keyword.section(QLatin1Char(':'), 1, 1));
        return cost.tap ? KeywordAbility::ActivatedTap : KeywordAbility::Activated;
    }
    static const QSet<QString> none = {
        "absorb",
        "affinity",
        "afflict",
        "afterlife",
        "aftermath",
        "alternateadditionalcost",
        "amplify",
        "annihilator",
        "ascend",
        "assist",
        "awaken",
        "backup",
        "banding",
        "bargain",
        "battle cry",
        "bestow",
        "blitz",
        "bloodthirst",
        "bushido",
        "buyback",
        "cantsearchlibrary",
        "cascade",
        "casualty",
        "champion",
        "changeling",
        "chapter",
        "choose a background",
        "cipher",
        "companion",
        "compleated",
        "conspire",
        "convoke",
        "cumulative upkeep",
        "dash",
        "daybound",
        "deathtouch",
        "decayed",
        "decklimit",
        "defender",
        "delve",
        "demonstrate",
        "dethrone",
        "devoid",
        "devour",
        "disguise",
        "disturb",
        "doctor's companion",
        "double agenda",
        "double strike",
        "double team",
        "dredge",
        "echo",
        "emerge",
        "enchant",
        "enlist",
        "entwine",
        "epic",
        "escalate",
        "escape",
        "etbcounter",
        "etbreplacement",
        "evoke",
        "evolve",
        "exalted",
        "exploit",
        "extort",
        "fabricate",
        "fading",
        "fear",
        "firebending",
        "first strike",
        "flanking",
        "flash",
        "flashback",
        "flying",
        "for mirrodin",
        "foretell",
        "freerunning",
        "fuse",
        "gift",
        "graft",
        "gravestorm",
        "harmonize",
        "haste",
        "haunt",
        "hexproof",
        "hidden agenda",
        "hideaway",
        "horsemanship",
        "impending",
        "improvise",
        "increment",
        "indestructible",
        "infect",
        "ingest",
        "intimidate",
        "job select",
        "jump-start",
        "kicker",
        "landwalk",
        "lifelink",
        "limitsearchlibrary",
        "living metal",
        "living weapon",
        "madness",
        "mayeffectfromopeningdeck",
        "mayeffectfromopeninghand",
        "mayflashcost",
        "mayflashsac",
        "mayhem",
        "megamorph",
        "melee",
        "menace",
        "mentor",
        "miracle",
        "mobilize",
        "modular",
        "more than meets the eye",
        "morph",
        "multikicker",
        "mustbeblockedbyall",
        "mutate",
        "myriad",
        "nightbound",
        "offering",
        "offspring",
        "onlyuntapchosen",
        "overload",
        "paradigm",
        "partner",
        "partner with",
        "paylifeinsteadof",
        "persist",
        "phasing",
        "plot",
        "poisonous",
        "prototype",
        "provoke",
        "prowess",
        "prowl",
        "rampage",
        "ravenous",
        "reach",
        "read ahead",
        "rebound",
        "recover",
        "renown",
        "replicate",
        "retrace",
        "riot",
        "ripple",
        "shadow",
        "shroud",
        "skulk",
        "sneak",
        "soulbond",
        "soulshift",
        "spectacle",
        "splice",
        "split second",
        "spree",
        "squad",
        "start your engines",
        "starting intensity",
        "stickersheet",
        "storied",
        "storm",
        "strive",
        "sunburst",
        "surge",
        "suspend",
        "teamwork",
        "tiered",
        "toxic",
        "training",
        "trample",
        "tribute",
        "umbra armor",
        "undaunted",
        "undying",
        "unleash",
        "untapadjust",
        "vanishing",
        "vigilance",
        "visit",
        "ward",
        "warp",
        "web-slinging",
        "wither",
    };
    if (none.contains(name) || name.startsWith(QLatin1String("protection")) ||
        name.startsWith(QLatin1String("hexproof from")) || name.startsWith(QLatin1String("mustbeblockedby ")) ||
        name.startsWith(QLatin1String("bands with other")) || name.endsWith(QLatin1String("walk")) ||
        name.startsWith(QLatin1String("prevent all")) || name.contains(QLatin1String("cardname"))) {
        return KeywordAbility::None; // the last two are rules text about the card, never an ability with a cost
    }
    return name.isEmpty() ? KeywordAbility::None : KeywordAbility::Unknown;
}

AbilityFacts AbilityFacts::none()
{
    AbilityFacts facts;
    facts.manaKnown = true;
    facts.producedKnown = true;
    facts.activatedKnown = true;
    return facts;
}

AbilityFacts AbilityFacts::ofFace(const CardFace &face)
{
    AbilityFacts facts = none();
    for (const ScriptAbility &line : face.abilities) {
        facts.addLine(face, line);
    }
    for (const QString &keyword : face.keywords) {
        facts.addKeyword(keyword);
    }
    for (const ScriptAbility &trigger : face.triggers) {
        if (trigger.kind != QLatin1String("Mode") ||
            (trigger.api != QLatin1String("TapsForMana") && trigger.api != QLatin1String("ManaAdded"))) {
            continue;
        }
        // CR 605.1b: a trigger on mana being made that adds mana is a mana ability too.
        const ScriptAbility effect =
            ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute")).trimmed()));
        const ManaReach reach = manaReachOf(face, effect);
        if (reach.mana && !reach.targets) {
            facts.hasMana = true;
            facts.producedKnown = false; // what it adds depends on the permanent tapped
        } else if (reach.unread) {
            facts.manaKnown = false;
            facts.producedKnown = false;
        }
    }
    return facts;
}

void AbilityFacts::addLandTypes(const QStringList &types)
{
    if (!types.contains(QLatin1String("Land"))) {
        return;
    }
    static const QString letters = QStringLiteral("WUBRG"); // in basicLandTypes() order
    for (int i = 0; i < basicLandTypes().size(); ++i) {
        if (!types.contains(basicLandTypes()[i])) {
            continue;
        }
        hasMana = true;
        hasActivated = true;
        hasOther = true;
        hasTap = true;
        if (const QString letter(letters[i]); !produced.contains(letter)) {
            produced.append(letter);
        }
    }
}

void AbilityFacts::addLine(const CardFace &face, const ScriptAbility &line, bool certain)
{
    if (!line.isValid()) {
        addUnread(); // the name leads nowhere: whatever it is can't be judged
        return;
    }
    if (line.kind != QLatin1String("AB")) {
        return;
    }
    const ManaReach reach = manaReachOf(face, line);
    if (!certain) {
        activatedKnown = false;
        if (reach.mana || reach.unread) {
            manaKnown = false;
            producedKnown = false;
        }
        return;
    }
    hasActivated = true;
    const bool asks = std::any_of(line.params.cbegin(), line.params.cend(), [](const auto &param) {
        return param.second.contains(QLatin1String("Activated.otherAbility"));
    });
    askingLines += asks ? 1 : 0;
    hasOther = hasOther || !asks || askingLines > 1;
    hasExhaust = hasExhaust || line.param(QStringLiteral("Exhaust")).trimmed() == QLatin1String("True");
    if (Cost::parse(line.param(QStringLiteral("Cost"))).tap) {
        hasTap = true;
    } else {
        hasNonTap = true;
    }
    if (reach.unread) {
        producedKnown = false;
    }
    if (!reach.mana) {
        manaKnown = manaKnown && !reach.unread;
        return;
    }
    if (reach.targets || isLoyaltyAbility(line)) {
        // CR 605.1a: not a mana ability, though the permanent can make mana with it, so no type is ruled out.
        producedKnown = false;
        return;
    }
    if (reach.unread) {
        manaKnown = false; // the part that can't be read may have a target
        return;
    }
    hasMana = true;
    producedKnown = producedKnown && reach.lettersKnown;
    for (const QString &letter : reach.letters) {
        if (!produced.contains(letter)) {
            produced.append(letter);
        }
    }
}

void AbilityFacts::addKeyword(const QString &keyword, bool certain)
{
    const KeywordAbility ability = keywordAbility(keyword);
    if (ability == KeywordAbility::None) {
        return;
    }
    if (ability == KeywordAbility::Unknown) {
        addUnread();
    } else if (!certain) {
        activatedKnown = false; // no listed keyword makes mana
    } else {
        hasActivated = true;
        hasOther = true;
        hasTap = hasTap || ability == KeywordAbility::ActivatedTap;
        hasNonTap = hasNonTap || ability == KeywordAbility::Activated;
    }
}

void AbilityFacts::dropActivated()
{
    if (activatedKnown && !hasActivated) {
        return; // none to lose
    }
    hasActivated = false;
    hasOther = false;
    askingLines = 0;
    hasTap = false;
    hasNonTap = false;
    hasExhaust = false;
    activatedKnown = false;
}

void AbilityFacts::addUnread()
{
    manaKnown = false;
    producedKnown = false;
    activatedKnown = false;
}

bool takesLandTypes(const ScriptAbility &line)
{
    return line.has(QStringLiteral("RemoveLandTypes")) || line.has(QStringLiteral("RemoveCardTypes")) ||
           line.has(QStringLiteral("RemoveSubTypes")) || line.has(QStringLiteral("SetType")) ||
           line.param(QStringLiteral("RemoveType")).contains(QLatin1String("Land"));
}

bool namesLandType(const QStringList &types)
{
    return types.contains(QLatin1String("Land")) ||
           std::any_of(basicLandTypes().cbegin(), basicLandTypes().cend(),
                       [&types](const QString &basic) { return types.contains(basic); });
}

bool changesLandTypes(const ScriptAbility &line)
{
    if (takesLandTypes(line)) {
        return true;
    }
    const QString added = line.param(QStringLiteral("AddType"));
    if (added.isEmpty()) {
        return false;
    }
    if (added.contains(QLatin1String("Land")) || added.contains(QLatin1String("Chosen"))) {
        return true; // Land itself, AllBasicLandType, ChosenType
    }
    for (const QString &basic : basicLandTypes()) {
        if (added.contains(basic)) {
            return true;
        }
    }
    return false;
}

bool grantsAbilityChangingStatic(const CardFace &face, const ScriptAbility &line)
{
    return grantsAbilityChangingStatic(face, line, 0);
}

bool staticMayCarry(const CardFace &face, const ScriptAbility &line, const QString &key)
{
    return staticMayCarry(face, line, key, 0);
}

bool changesAbilityFacts(const CardFace &face, const ScriptAbility &line)
{
    if (affectsPlayersOnly(line)) {
        return false;
    }
    if (line.has(QStringLiteral("AddAbility")) || line.has(QStringLiteral("GainsAbilitiesOf")) ||
        line.has(QStringLiteral("GainsAbilitiesOfDefined")) || line.has(QStringLiteral("RemoveNonManaAbilities")) ||
        changesLandTypes(line) || grantsAbilityChangingStatic(face, line)) {
        return true;
    }
    for (const QString &keyword : namesIn(line, QStringLiteral("AddKeyword"))) {
        if (keywordAbility(keyword) != KeywordAbility::None) {
            return true;
        }
    }
    return false;
}

} // namespace rules
