// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "valid_selector.h"

#include "animate_spec.h"
#include "attach_spec.h"
#include "cost.h"
#include "count_expr.h"
#include "gap_report.h"
#include "player_spec.h"
#include "rules_primitives.h"
#include "zone_words.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

thread_local quint64 t_boardReadMisses = 0;

/// A board comparison the facts carry no board read for: Unknown, counted for boardReadMissCount().
Match boardReadMiss()
{
    ++t_boardReadMisses;
    return Match::Unknown;
}

/// `Targeted` / `TargetedCard` as a base word names the effect's target card itself.
bool isTargetedBase(const QString &word)
{
    return word == QLatin1String("Targeted") || word == QLatin1String("TargetedCard");
}

/// `Any` as a card base matches every card (the `Count$Valid Any` of an "any number of targets" bound counts the
/// battlefield). As a `ValidTgts$` word it also names players; TargetSpec reads that side, not this.
bool isAnyBase(const QString &word)
{
    return word == QLatin1String("Any");
}

/// `Spell` as a base is a card spell on the stack (not an ability token on it): `ConditionPresent$ Spell.Blue`.
bool isSpellBase(const QString &word)
{
    return word == QLatin1String("Spell");
}

/// A base that names a player rather than a card (`Player`, `You`, `Opponent`; `Player.Opponent` splits to
/// `Player`). The player readers take these words themselves, so a card selector never guesses what they mean.
bool isPlayerBase(const QString &word)
{
    return word == QLatin1String("Player") || word == QLatin1String("You") || word == QLatin1String("Opponent");
}

// Defined below with the type tables; isTypeWord reads them to accept every subtype word.
const QSet<QString> &typeProps();
const QSet<QString> &subtypeProps();

bool isTypeWord(const QString &word)
{
    // The table decides first. Its words are not all one capitalised word:
    // "Assembly-Worker" (hyphen), "Time Lord" (two words) and "Urza's" (apostrophe) are subtypes too.
    if (typeProps().contains(word) || subtypeProps().contains(word)) {
        return true;
    }
    // Card types, supertypes and subtypes are single capitalised words. Words that name players,
    // spells or other non-card things are not types.
    static const QRegularExpression shape(QStringLiteral("^[A-Z][A-Za-z]*$"));
    static const QSet<QString> notTypes = {"Player", "Opponent", "You",     "Any",       "Spell",      "Ability",
                                           "Emblem", "Targeted", "Defined", "Triggered", "Remembered", "ParentTarget"};
    return shape.match(word).hasMatch() && !notTypes.contains(word);
}

/// `dealtCombatDamageThisTurn` names the combat damage the card dealt this turn, and Forge glues a
/// recipient selector on with a space (`dealtCombatDamageThisTurn Creature`). Only the creature recipient is read
/// here, plus the ` Player` (any player) and ` You` (the resolving player) recipients; the bare
/// `dealtCombatDamagetoAny` is a state property beside `dealtDamagetoAny`.
bool parseDealtCombatDamageProp(const QString &prop, bool &toCreature, bool &toPlayer, bool &toYou)
{
    static const QLatin1String creatureForm("dealtCombatDamageThisTurn Creature");
    static const QLatin1String playerForm("dealtCombatDamageThisTurn Player");
    static const QLatin1String youForm("dealtCombatDamageThisTurn You");
    toCreature = prop == creatureForm;
    toPlayer = prop == playerForm;
    toYou = prop == youForm;
    return toCreature || toPlayer || toYou || prop == QLatin1String("dealtCombatDamageThisTurn");
}

/// The nested selector for @p text: the one compiled when the outer selector was parsed, or a fresh parse when none
/// was compiled for that text.
std::shared_ptr<const ValidSelector> nestedSelector(const QList<PrecompiledNested> *pre, const QString &text)
{
    if (pre) {
        for (const PrecompiledNested &n : *pre) {
            if (n.text == text) {
                return n.selector;
            }
        }
    }
    return std::make_shared<const ValidSelector>(ValidSelector::parse(text));
}

/// `DamagedBy` and `DamagedBy <selector>` name the cards that damaged this card this turn. Forge also
/// glues the selector on (`DamagedBySpider.YouCtrl`), and a bare `DamagedBy` means the resolving source itself.
bool parseDamagedByProp(const QString &prop, QString &nested)
{
    if (!prop.startsWith(QLatin1String("DamagedBy"))) {
        return false;
    }
    const QString rest = prop.mid(9);
    if (rest.isEmpty()) {
        nested = QStringLiteral("Self");
        return true;
    }
    if (rest.startsWith(QLatin1Char(' '))) {
        nested = rest.trimmed();
    } else if (rest.at(0).isUpper()) {
        nested = rest;
    } else {
        return false;
    }
    return !nested.isEmpty();
}

/// The nested selector of `DamagedBy <selector>` in the words ValidSelector reads. `Equipped` /
/// `Enchanted` name the creature the resolving source is attached to (the source-relative `EquippedBy` /
/// `EnchantedBy`), and `RememberedLKI` is the remembered set as last known (`Remembered`).
QString damagedByNested(const QString &nested)
{
    if (nested == QLatin1String("Equipped")) {
        return QStringLiteral("EquippedBy");
    }
    if (nested == QLatin1String("Enchanted")) {
        return QStringLiteral("EnchantedBy");
    }
    if (nested == QLatin1String("RememberedLKI")) {
        return QStringLiteral("Remembered");
    }
    if (nested.startsWith(QLatin1String("RememberedLKI."))) {
        return QStringLiteral("Remembered") + nested.mid(13);
    }
    return nested;
}

/// Yes when one of the related cards in @p related matches @p selector; Unknown when one can't be judged (a null
/// entry, or an Unknown match) and none matches; No when every one is a firm no (or there is none).
Match matchAnyRelated(const ValidSelector &selector, const QList<std::shared_ptr<const CardFacts>> &related)
{
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &other : related) {
        if (!other) {
            result = Match::Unknown;
            continue;
        }
        const Match m = selector.matches(*other);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

/// DAMAGED-BY: the damage sources the facts carry, judged by @p nested; Unknown when the history was not read.
Match matchDamagedBy(const QString &nested, const CardFacts &card, const QList<PrecompiledNested> *pre)
{
    if (!card.damagedByKnown) {
        return Match::Unknown;
    }
    return matchAnyRelated(*nestedSelector(pre, damagedByNested(nested)), card.damagedBySources);
}

bool isTargetReference(const QString &nested)
{
    return nested == QLatin1String("ParentTarget") || nested == QLatin1String("Targeted");
}

/// A combat property's argument that names objects the ability refers to (Forge's Defined$ words), not a selector.
bool isDefinedReference(const QString &nested)
{
    static const QSet<QString> words = {
        "Targeted", "TargetedCard", "ThisTargetedCard",  "ParentTarget",     "Remembered",    "Imprinted", "Enchanted",
        "Equipped", "ChosenCard",   "TriggeredAttacker", "TriggeredBlocker", "TriggeredCard", "Self",      "Defined"};
    return words.contains(nested.section(QLatin1Char('.'), 0, 0));
}

/// BLOCK-PARTNERS: `blockingValid` / `blockedValidThisTurn` / `blockedByValidThisTurn <selector>` over the partners the
/// facts carry. Where the blocks were not read, only a card not in that role at all is certain.
Match matchBlockPartners(const QString &prop,
                         const QString &nested,
                         const CardFacts &card,
                         const QList<PrecompiledNested> *pre)
{
    const bool now = prop.startsWith(QLatin1String("blockingValid"));
    if (!card.blockPartnersKnown) {
        const bool blockedBy = prop.startsWith(QLatin1String("blockedByValidThisTurn"));
        const bool outOfRole = blockedBy ? card.blockedKnown && !card.blocked : card.blockingKnown && !card.blocking;
        return outOfRole ? Match::No : Match::Unknown;
    }
    const bool blockedValid = prop.startsWith(QLatin1String("blockedValidThisTurn"));
    const QList<CardFacts::ObjectRef> &objects = now            ? card.blockingNowObjects
                                                 : blockedValid ? card.blockedThisTurnObjects
                                                                : card.blockedByThisTurnObjects;
    if (isDefinedReference(nested)) {
        const auto &refs = nested == QLatin1String("ParentTarget") ? card.parentTargetObjects : card.targetedObjects;
        if (now || !isTargetReference(nested) || !refs) {
            return Match::Unknown;
        }
        const bool any = std::any_of(objects.cbegin(), objects.cend(),
                                     [&refs](const CardFacts::ObjectRef &object) { return refs->contains(object); });
        return any ? Match::Yes : Match::No;
    }
    const QList<std::shared_ptr<const CardFacts>> &partners = now            ? card.blockingNow
                                                              : blockedValid ? card.blockedThisTurnPartners
                                                                             : card.blockedByThisTurnPartners;
    if (!partners.isEmpty()) {
        return matchAnyRelated(*nestedSelector(pre, nested), partners);
    }
    if (objects.isEmpty()) {
        return Match::No; // nothing to judge, and most permanents block nothing
    }
    if (!card.blockPartnerSource) {
        return Match::Unknown;
    }
    return matchAnyRelated(*nestedSelector(pre, nested), card.blockPartnerSource->load(objects));
}

/// `attackingSame`, `attackedBattleThisTurn` and `attackingBattle` (the attack's defender is a Battle permanent):
/// Unknown unless the facts carry the record each reads.
Match matchAttackRecord(const QString &prop, const CardFacts &card)
{
    if (prop == QLatin1String("attackedBattleThisTurn")) {
        return !card.attackedBattleKnown ? Match::Unknown : card.attackedBattleThisTurn ? Match::Yes : Match::No;
    }
    if (prop == QLatin1String("attackingSame")) {
        return !card.combat.attackingSameKnown ? Match::Unknown : card.combat.attackingSame ? Match::Yes : Match::No;
    }
    return !card.attacking                     ? Match::No
           : !card.combat.attackingBattleKnown ? Match::Unknown
           : card.combat.attackingBattle       ? Match::Yes
                                               : Match::No;
}

/// The creature types (CR 205.3d): the words a changeling is and a creature filter may name as a subtype
/// (`Permanent.Sliver`). The long tail names many more than a hand-picked few, so the
/// whole official list lives here.
const QSet<QString> &creatureTypeWords()
{
    static const QSet<QString> words = {
        "Advisor",   "Aetherborn",   "Alien",      "Ally",        "Angel",        "Antelope",  "Ape",
        "Archer",    "Archon",       "Armadillo",  "Army",        "Artificer",    "Assassin",  "Assembly-Worker",
        "Atog",      "Aurochs",      "Avatar",     "Badger",      "Balloon",      "Barbarian", "Bard",
        "Basilisk",  "Bat",          "Bear",       "Beaver",      "Beeble",       "Beast",     "Berserker",
        "Bird",      "Blinkmoth",    "Boar",       "Borg",        "Bringer",      "Brushwagg", "Camarid",
        "Camel",     "Caribou",      "Cat",        "Centaur",     "Cephalid",     "Chameleon", "Chimera",
        "Citizen",   "Cleric",       "Clown",      "Cockatrice",  "Construct",    "Coward",    "Crab",
        "Crocodile", "Cyclops",      "Dalek",      "Dauthi",      "Demon",        "Detective", "Devil",
        "Dinosaur",  "Djinn",        "Doctor",     "Dog",         "Dragon",       "Drake",     "Drone",
        "Druid",     "Dryad",        "Dwarf",      "Efreet",      "Elder",        "Eldrazi",   "Elemental",
        "Elephant",  "Elf",          "Elk",        "Employee",    "Eye",          "Faerie",    "Ferret",
        "Fish",      "Flagbearer",   "Fox",        "Fractal",     "Frog",         "Fungus",    "Gamma",
        "Gargoyle",  "Germ",         "Giant",      "Glimmer",     "Gnome",        "Goat",      "Goblin",
        "God",       "Golem",        "Gorgon",     "Graveborn",   "Gremlin",      "Griffin",   "Guest",
        "Hag",       "Halfling",     "Hamster",    "Hedgehog",    "Hero",         "Hippo",     "Hippogriff",
        "Homarid",   "Homunculus",   "Horror",     "Horse",       "Hound",        "Human",     "Hydra",
        "Hyena",     "Illusion",     "Imp",        "Incarnation", "Inkling",      "Insect",    "Jackal",
        "Jellyfish", "Juggernaut",   "Kavu",       "Kirin",       "Kithkin",      "Klingon",   "Knight",
        "Kobold",    "Kor",          "Kraken",     "Kree",        "Lamia",        "Lammasu",   "Leech",
        "Lemur",     "Leviathan",    "Lhurgoyf",   "Licid",       "Lizard",       "Llama",     "Lobster",
        "Manticore", "Masticore",    "Mercenary",  "Merfolk",     "Metathran",    "Minion",    "Minotaur",
        "Mite",      "Mole",         "Monger",     "Mongoose",    "Monkey",       "Monk",      "Moonfolk",
        "Mount",     "Mouse",        "Mutant",     "Myr",         "Naga",         "Nautilus",  "Nephilim",
        "Nightmare", "Nightstalker", "Ninja",      "Noble",       "Noggle",       "Nomad",     "Nymph",
        "Octopus",   "Ogre",         "Ooze",       "Orc",         "Orgg",         "Otter",     "Ouphe",
        "Ox",        "Oyster",       "Pangolin",   "Peasant",     "Pegasus",      "Pentavite", "Performer",
        "Pest",      "Pheasant",     "Phoenix",    "Phyrexian",   "Pilot",        "Pirate",    "Plant",
        "Porcupine", "Possum",       "Praetor",    "Processor",   "Professional", "Rabbit",    "Raccoon",
        "Ranger",    "Rat",          "Rebel",      "Reflection",  "Rhino",        "Rigger",    "Robot",
        "Rogue",     "Sable",        "Salamander", "Samurai",     "Sand",         "Saproling", "Satyr",
        "Scarecrow", "Scientist",    "Scion",      "Scorpion",    "Scout",        "Sculpture", "Serf",
        "Serpent",   "Servo",        "Shade",      "Shaman",      "Shapeshifter", "Shark",     "Sheep",
        "Siren",     "Skeleton",     "Slith",      "Sliver",      "Slug",         "Snail",     "Snake",
        "Soldier",   "Soltari",      "Spawn",      "Specter",     "Spellshaper",  "Sphinx",    "Spider",
        "Spike",     "Spirit",       "Splinter",   "Sponge",      "Squid",        "Squirrel",  "Starfish",
        "Surrakar",  "Survivor",     "Teddy",      "Tentacle",    "Tetravite",    "Thalakos",  "Thopter",
        "Thrull",    "Tiefling",     "Time Lord",  "Toy",         "Treefolk",     "Troll",     "Turtle",
        "Unicorn",   "Vampire",      "Vedalken",   "Viashino",    "Villain",      "Volver",    "Wall",
        "Warlock",   "Warrior",      "Weasel",     "Weird",       "Werewolf",     "Whale",     "Wizard",
        "Wolf",      "Wolverine",    "Wombat",     "Worm",        "Wraith",       "Wurm",      "Yeti",
        "Zombie",    "Zubera"};
    return words;
}

/// The other subtypes (CR 205.3a-c, e-k): artifact, battle, enchantment, land, spell and planeswalker types.
/// A changeling is every creature type and none of these.
const QSet<QString> &nonCreatureSubtypeWords()
{
    static const QSet<QString> words = {
        "Attraction", "Blood", "Bobblehead", "Clue", "Contraption", "Equipment", "Food", "Fortification", "Gold",
        "Incubator", "Junk", "Lander", "Map", "Powerstone", "Spacecraft", "Treasure", "Vehicle", "Siege", "Aura",
        "Background", "Cartouche", "Case", "Class", "Curse", "Role", "Room", "Rune", "Saga", "Shrine", "Cave", "Desert",
        "Forest", "Gate", "Island", "Lair", "Locus", "Mine", "Mountain", "Plains", "Power-Plant", "Sphere", "Swamp",
        "Tower", "Town", "Urza's", "Adventure", "Arcane", "Lesson", "Trap",
        // Planeswalker types (CR 205.3j), the same list count_expr.cpp reads.
        "Ajani", "Aminatou", "Angrath", "Arlinn", "Ashiok", "Bahamut", "Basri", "Bolas", "Calix", "Chandra", "Comet",
        "Dack", "Dakkon", "Daretti", "Davriel", "Dellian", "Dihada", "Domri", "Dovin", "Ellywick", "Elminster",
        "Elspeth", "Estrid", "Freyalise", "Garruk", "Gideon", "Grist", "Guff", "Huatli", "Jace", "Jared", "Jaya",
        "Jeska", "Kaito", "Karn", "Kasmina", "Kaya", "Kiora", "Koth", "Liliana", "Lolth", "Lukka", "Minsc",
        "Mordenkainen", "Nahiri", "Narset", "Niko", "Nissa", "Nixilis", "Oko", "Quintorius", "Ral", "Rowan", "Saheeli",
        "Samut", "Sarkhan", "Serra", "Sivitri", "Sorin", "Szat", "Tamiyo", "Tasha", "Teferi", "Teyo", "Tezzeret",
        "Tibalt", "Tyvar", "Ugin", "Urza", "Venser", "Vivien", "Vraska", "Vronos", "Will", "Windgrace", "Wrenn",
        "Xenagos", "Yanggu", "Yanling", "Zariel"};
    return words;
}

/// Words a changeling is not: card types, supertypes, basic land types and other non-creature subtypes.
const QSet<QString> &nonCreatureWords()
{
    static const QSet<QString> words = [] {
        QSet<QString> all = {"Basic",    "Legendary",   "Snow",    "World", "Ongoing",      "Artifact",
                             "Creature", "Enchantment", "Instant", "Land",  "Planeswalker", "Sorcery",
                             "Battle",   "Kindred",     "Tribal",  "Plane", "Phenomenon",   "Scheme",
                             "Vanguard", "Conspiracy",  "Dungeon", "Shard", "Spell"};
        all.unite(nonCreatureSubtypeWords());
        return all;
    }();
    return words;
}

/// Words that look like types but whose meaning here is not a creature subtype either way.
bool isUnsureWord(const QString &word)
{
    static const QSet<QString> words = {"Token",    "Historic", "Colorless", "Multicolored", "Monocolored", "Colored",
                                        "Nontoken", "Red",      "Blue",      "Green",        "White",       "Black"};
    return words.contains(word);
}

/// The card type word of `AttachedTo <type>` (plain card types only: a host with further properties, such as
/// `AttachedTo Creature.YouCtrl`, goes through parseAttachmentProp), or empty.
QString attachedToWord(const QString &prop)
{
    static const QString prefix = QStringLiteral("AttachedTo ");
    static const QSet<QString> words = {"Creature",    "Permanent",    "Land",   "Artifact",
                                        "Enchantment", "Planeswalker", "Battle", "Card"};
    if (!prop.startsWith(prefix)) {
        return QString();
    }
    const QString word = prop.mid(prefix.size());
    return words.contains(word) ? word : QString();
}

/// A player host of `AttachedTo <word>`: a Curse is attached to a player, not a permanent (`AttachedTo You`,
/// `AttachedTo Player.EnchantedBy`). Only words matchAttachedTo can answer are accepted: `Player.EquippedBy` and
/// `Player.AttachedBy` are not read from the host facts, so they stay unsupported and the line stays manual.
bool isPlayerHostText(const QString &text)
{
    if (text == QLatin1String("You") || text == QLatin1String("Player") || text == QLatin1String("Opponent")) {
        return true;
    }
    static const QSet<QString> props = {"Player.You", "Player.Opponent", "Player.Other", "Player.EnchantedBy"};
    return props.contains(text);
}

/// The keyword and the nested selector of an attachment property (`AttachedTo Creature.YouCtrl`,
/// `EnchantedBy Aura.YouCtrl`, `EquippedByValid Equipment.Legendary`). False for the plain forms (`EnchantedBy`,
/// `AttachedTo Creature`), which have their own readers.
bool parseAttachmentProp(const QString &prop, QString &keyword, QString &nested)
{
    static const QSet<QString> keywords = {"AttachedTo",  "EnchantedBy", "EquippedBy",     "EquippedByValid",
                                           "FortifiedBy", "AttachedBy",  "AttachedByValid"};
    const qsizetype space = prop.indexOf(QLatin1Char(' '));
    if (space < 0) {
        return false;
    }
    const QString head = prop.left(space);
    if (!keywords.contains(head)) {
        return false;
    }
    keyword = head;
    nested = prop.mid(space + 1).trimmed();
    return !nested.isEmpty();
}

/// Whether the nested selector after an attachment keyword is one the parser understands: a player host word, or
/// an ordinary card selector (which may itself carry attachment properties), read with the same allowances as the
/// selector it sits in.
bool attachmentSelectorSupported(const QString &text,
                                 bool allowX,
                                 bool allowY,
                                 bool allowCombatRefs,
                                 bool allowNamedVar)
{
    return isPlayerHostText(text) ||
           ValidSelector::parse(
               text,
               {.allowX = allowX, .allowY = allowY, .allowCombatRefs = allowCombatRefs, .allowNamedVar = allowNamedVar})
               .isSupported();
}

/// `Spell.IsTargeting <selector>`: the stack object targets a card or player the nested selector names. The
/// property's own text is the whole word (it holds a space), so it is taken before the ordinary property readers.
bool parseIsTargetingProp(const QString &prop, QString &nested)
{
    static const QString prefix = QStringLiteral("IsTargeting ");
    if (!prop.startsWith(prefix)) {
        return false;
    }
    nested = prop.mid(prefix.size()).trimmed();
    return !nested.isEmpty();
}

/// The nested selector as the card selector reads it: Forge writes a leading `Valid ` (`IsTargeting Valid
/// Permanent.YouCtrl`) and `~` for a further property (`Permanent.YouCtrl~Other`, which the cards mean as
/// `+Other`).
QString isTargetingNestedText(const QString &nested)
{
    QString text = nested;
    if (text.startsWith(QLatin1String("Valid "))) {
        text = text.mid(6).trimmed();
    }
    return text.replace(QLatin1Char('~'), QLatin1Char('+'));
}

/// The player forms an IsTargeting can judge: any player, you, or an opponent. The target facts carry only the
/// targeted player ids and the caster, so a narrower player property stays unsupported.
bool isTargetingPlayerForm(const QString &nested)
{
    const PlayerSpec spec = PlayerSpec::parse(nested);
    return spec.kind == PlayerSpec::Kind::Each || spec.kind == PlayerSpec::Kind::You ||
           spec.kind == PlayerSpec::Kind::Opponents;
}

/// Whether the type line @p types has @p word. A subtype may be several words ("Time Lord"), which the
/// type line stores as separate words.
bool typesContainWord(const QStringList &types, const QString &word)
{
    if (types.contains(word)) {
        return true;
    }
    const QStringList parts = word.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() < 2 || parts.size() > types.size()) {
        return false;
    }
    for (qsizetype i = 0; i + parts.size() <= types.size(); ++i) {
        if (types.mid(i, parts.size()) == parts) {
            return true;
        }
    }
    return false;
}

Match hasType(const CardFacts &card, const QString &word)
{
    if (card.typesMutable) {
        return Match::Unknown; // a static may have added or removed types
    }
    if (typesContainWord(card.types, word)) {
        return Match::Yes;
    }
    if (!card.typesKnown) {
        return Match::Unknown;
    }
    if (card.changeling) {
        if (nonCreatureWords().contains(word)) {
            return Match::No;
        }
        return isUnsureWord(word) ? Match::Unknown : Match::Yes;
    }
    return Match::No;
}

/// Yes when the card has a permanent type (Creature, Artifact, Enchantment, Land, Planeswalker, Battle).
Match hasPermanentType(const CardFacts &card)
{
    Match result = Match::No;
    for (const QString &word : permanentTypeWords()) {
        const Match m = hasType(card, word);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

/// Outlaw (Assassin, Mercenary, Pirate, Rogue or Warlock) as a property.
Match outlawMatch(const CardFacts &card)
{
    Match m = Match::No;
    for (const char *word : {"Assassin", "Mercenary", "Pirate", "Rogue", "Warlock"}) {
        const Match t = hasType(card, QLatin1String(word));
        if (t == Match::Yes) {
            return Match::Yes;
        }
        if (t == Match::Unknown) {
            m = Match::Unknown;
        }
    }
    return m;
}

/// `Permanent` as a property: like the base word, any card on the battlefield, else one with a permanent type.
Match permanentPropMatch(const CardFacts &card)
{
    return (!card.onStackZone && !card.offBattlefield) ? Match::Yes : hasPermanentType(card);
}

/// `AttachedTo <selector>`: the nested selector is judged on the host's facts (the server reads them beside this
/// card's). A card attached to nothing is a firm No; a host the caller did not read leaves the question open.
Match matchAttachedTo(const QString &nested, const CardFacts &card, const QList<PrecompiledNested> *pre)
{
    if (isPlayerHostText(nested)) {
        const bool hostPlayerKnown = card.attachedToPlayerKnown && card.attachedToPlayerId >= 0;
        if (nested == QLatin1String("Player")) {
            return !card.attachedToPlayerKnown ? Match::Unknown : hostPlayerKnown ? Match::Yes : Match::No;
        }
        if (nested == QLatin1String("You") || nested == QLatin1String("Player.You")) {
            // An unresolved "you" id cannot say the host is you or not: never a firm No.
            return (!card.attachedToPlayerKnown || !card.attachedToPlayerIsYouKnown) ? Match::Unknown
                   : card.attachedToPlayerIsYou                                      ? Match::Yes
                                                                                     : Match::No;
        }
        if (nested == QLatin1String("Opponent") || nested == QLatin1String("Player.Opponent") ||
            nested == QLatin1String("Player.Other")) {
            return (!card.attachedToPlayerKnown || !card.attachedToPlayerIsYouKnown) ? Match::Unknown
                   : hostPlayerKnown && !card.attachedToPlayerIsYou                  ? Match::Yes
                                                                                     : Match::No;
        }
        if (nested == QLatin1String("Player.EnchantedBy")) {
            return !card.attachedToPlayerKnown                                 ? Match::Unknown
                   : hostPlayerKnown && card.attachedToPlayerEnchantedBySource ? Match::Yes
                                                                               : Match::No;
        }
        return Match::Unknown; // another player property: the host player's identity is not read
    }
    if (!card.attachedKnown) {
        return Match::Unknown;
    }
    if (!card.attached) {
        return Match::No; // attached to nothing, or to a player (read above)
    }
    if (!card.attachedToFacts) {
        return Match::Unknown;
    }
    return nestedSelector(pre, nested)->matches(*card.attachedToFacts);
}

/// `EnchantedBy <sel>` / `EquippedBy[Valid] <sel>` / `FortifiedBy <sel>` / `AttachedBy <sel>`: Yes when one card
/// attached to this one matches, with the attachment kind the keyword implies (Aura, Equipment, Fortification, any).
Match matchAttachedCards(const QString &keyword,
                         const QString &nested,
                         const CardFacts &card,
                         const QList<PrecompiledNested> *pre)
{
    const QString wanted = keyword == QLatin1String("EnchantedBy")           ? QStringLiteral("Aura")
                           : keyword.startsWith(QLatin1String("EquippedBy")) ? QStringLiteral("Equipment")
                           : keyword == QLatin1String("FortifiedBy")         ? QStringLiteral("Fortification")
                                                                             : QString();
    if (!card.attachedCardsKnown && card.attachedCardFacts.isEmpty()) {
        // Only a tracked absence is certain without the attachment list.
        if (wanted == QLatin1String("Aura") && card.enchantedKnown && !card.enchanted) {
            return Match::No;
        }
        if (wanted == QLatin1String("Equipment") && card.equippedKnown && !card.equipped) {
            return Match::No;
        }
        return Match::Unknown;
    }
    const std::shared_ptr<const ValidSelector> selector = nestedSelector(pre, nested);
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &attached : card.attachedCardFacts) {
        if (!attached) {
            result = Match::Unknown;
            continue;
        }
        if (!wanted.isEmpty()) {
            // hasType honours a mutable type line: a static may have added or removed the kind, so an attached
            // card whose types are not certain is Unknown, never skipped as a firm No.
            const Match kind = hasType(*attached, wanted);
            if (kind == Match::No) {
                continue;
            }
            if (kind == Match::Unknown) {
                result = Match::Unknown; // might be the kind the keyword reads
                continue;
            }
        }
        const Match m = selector->matches(*attached);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    return result;
}

/// The plain `FortifiedBy`: the source is a Fortification attached to this card, like the plain `EnchantedBy` /
/// `EquippedBy` forms read `sourceAttachedTo`. A Fortification that is not the source is a firm No.
Match matchFortifiedBy(const CardFacts &card)
{
    if (card.sourceAttachedTo) {
        return Match::Yes;
    }
    if (!card.attachedCardsKnown && card.attachedCardFacts.isEmpty()) {
        return Match::Unknown;
    }
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &attached : card.attachedCardFacts) {
        if (!attached) {
            result = Match::Unknown;
            continue;
        }
        if (hasType(*attached, QStringLiteral("Fortification")) == Match::Unknown) {
            result = Match::Unknown; // it might be the source Fortification
        }
    }
    return result;
}

/// `EquippedByEnchanted`: an Equipment attached to this card is the card the source is attached to (the Aura's
/// host). Yes only for the Equipment the source enchants.
Match matchEquippedByEnchanted(const CardFacts &card)
{
    if (!card.attachedCardsKnown && card.attachedCardFacts.isEmpty()) {
        return card.equippedKnown && !card.equipped ? Match::No : Match::Unknown;
    }
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &attached : card.attachedCardFacts) {
        if (!attached) {
            result = Match::Unknown;
            continue;
        }
        const Match equipment = hasType(*attached, QStringLiteral("Equipment"));
        if (equipment == Match::No) {
            continue;
        }
        if (equipment == Match::Unknown) {
            result = Match::Unknown; // it might be the Equipment the source enchants
            continue;
        }
        if (attached->sourceAttachedTo) {
            return Match::Yes;
        }
    }
    return result;
}

/// `Spell.IsTargeting <selector>`: one of the stack object's targets is a card or player the nested selector
/// matches. Unanswerable when the targets were not read (the property never guesses "targets nothing").
Match matchIsTargeting(const QString &nested, const CardFacts &card, const QList<PrecompiledNested> *pre)
{
    if (!card.stackTargetsKnown) {
        return Match::Unknown;
    }
    Match found = Match::No;
    const auto take = [&found](Match one) {
        if (one == Match::Yes) {
            found = Match::Yes;
        } else if (one == Match::Unknown && found != Match::Yes) {
            found = Match::Unknown;
        }
    };
    if (isTargetingPlayerForm(nested)) {
        const PlayerSpec spec = PlayerSpec::parse(nested);
        for (const int id : card.targetPlayerIds) {
            if (spec.kind == PlayerSpec::Kind::Each || card.stackCasterId < 0) {
                take(spec.kind == PlayerSpec::Kind::Each ? Match::Yes : Match::Unknown);
            } else if (spec.kind == PlayerSpec::Kind::You) {
                take(id == card.stackCasterId ? Match::Yes : Match::No);
            } else {
                take(id != card.stackCasterId ? Match::Yes : Match::No);
            }
        }
        return found;
    }
    const std::shared_ptr<const ValidSelector> nestedSel = nestedSelector(pre, isTargetingNestedText(nested));
    if (!nestedSel->isSupported()) {
        return Match::Unknown;
    }
    for (const std::shared_ptr<const CardFacts> &target : card.targetCardFacts) {
        take(target ? nestedSel->matches(*target) : Match::Unknown);
    }
    return found;
}

/// The attach restriction of @p attacher (an Aura's Enchant or an Equipment's Equip keyword) against @p host. Every
/// restriction line is ORed: Yes when any matches, Unknown when none matches but one is unreadable, else No.
Match canAttach(const CardFacts &attacher, const CardFacts &host)
{
    Match result = Match::No;
    bool sawRestriction = false;
    auto judge = [&result, &sawRestriction](Match m) {
        sawRestriction = true;
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
        return m == Match::Yes;
    };
    for (const QString &keyword : attacher.keywords) {
        if (!keyword.startsWith(QLatin1String("Enchant:"))) {
            continue;
        }
        AttachSpec::Enchant enchant;
        if (!AttachSpec::parseEnchant(keyword, enchant)) {
            continue;
        }
        if (!enchant.isSupported()) {
            // An Enchant restriction that parses but is not read keeps the question open: the host may still be
            // one the Aura can legally enchant, so it must never fall through to a firm No.
            sawRestriction = true;
            result = Match::Unknown;
            continue;
        }
        if (judge(enchant.matchesCard(host))) {
            return Match::Yes;
        }
    }
    for (const QString &keyword : attacher.keywords) {
        if (!keyword.startsWith(QLatin1String("Equip:"))) {
            continue;
        }
        AttachSpec::Equip equip;
        if (!AttachSpec::parseEquip(keyword, equip)) {
            continue;
        }
        if (!equip.valid.isEmpty()) {
            const Match m = equip.isSupported() ? equip.selector.matches(host) : Match::Unknown;
            if (judge(m)) {
                return Match::Yes;
            }
            continue;
        }
        // No restriction: any creature you control (CR 301.5).
        const Match m = both(hasType(host, QStringLiteral("Creature")), !host.youControlKnown ? Match::Unknown
                                                                        : host.youControl     ? Match::Yes
                                                                                              : Match::No);
        if (judge(m)) {
            return Match::Yes;
        }
    }
    if (sawRestriction) {
        return result;
    }
    return attacher.keywordsKnown && !attacher.keywordsIncomplete ? Match::No : Match::Unknown;
}

/// Type words that may follow a dot as a property (`Land.Snow`, `Creature.Legendary`). Colours and
/// anything the server doesn't know (Token, Colorless, subtypes) stay unsupported; Historic is a property of its own.
const QSet<QString> &typeProps()
{
    static const QSet<QString> words = {"Basic",       "Legendary", "Snow",  "World",        "Artifact", "Creature",
                                        "Enchantment", "Instant",   "Land",  "Planeswalker", "Sorcery",  "Battle",
                                        "Plains",      "Island",    "Swamp", "Mountain",     "Forest"};
    return words;
}

/// Creature (and a few other) subtypes the server reads from a card's type line: tribal filters such as
/// `Permanent.Sliver`. The word lists live with nonCreatureWords() so the changeling test and the selector share
/// them; a Forge property that merely looks like a type word stays unsupported.
const QSet<QString> &subtypeProps()
{
    static const QSet<QString> words = [] {
        QSet<QString> all = creatureTypeWords();
        all.unite(nonCreatureSubtypeWords());
        return all;
    }();
    return words;
}

/// `Count$<name>` forms the count evaluator knows without a card SVar entry (it reads them from the board or the
/// event): a selector may name them without a caller-provided SVar scope.
bool builtinCountVar(const QString &name)
{
    return name == QLatin1String("ChosenNumber") || name == QLatin1String("CardPower") ||
           name == QLatin1String("CardToughness") || name == QLatin1String("CardManaCost");
}

/// `counters_GE1_P1P1`: at least / at most / exactly / fewer than / more than / not N counters of one kind on the card.
/// The kind is as Forge writes it
/// (`P1P1`, `LORE`, `Flying`); the card's counters are keyed in upper case, so @p kind is returned upper-cased.
/// The amount may be a dynamic value instead of a number (`counters_GEX_CHARGE`, `counters_LTX_P1P1`): it is then
/// named in @p var (with @p allowX / @p allowNamed, as a numeric test) and read from the facts' value. A missing
/// amount (`counters_GE_M1M1`) means one counter.
bool parseCounterProp(const QString &prop,
                      QString &op,
                      int &value,
                      QString &kind,
                      bool allowX = false,
                      bool allowNamed = false,
                      QString *var = nullptr)
{
    static const QRegularExpression shape(QStringLiteral(
        "^counters_(GE|LE|EQ|LT|GT|NE)([0-9]+|(?:Count\\$)?(?:__kw_)?[A-Z][A-Za-z0-9_]*|)_([A-Za-z0-9]+)$"));
    const QRegularExpressionMatch m = shape.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    op = m.captured(1);
    kind = m.captured(3).toUpper();
    if (var) {
        var->clear();
    }
    const QString amount = m.captured(2);
    if (amount.isEmpty()) {
        value = 1;
        return true;
    }
    bool literal = false;
    value = amount.toInt(&literal);
    if (literal) {
        return true;
    }
    const bool countForm = amount.startsWith(QLatin1String("Count$"));
    const QString name = countForm ? amount.mid(6) : amount;
    const bool plainVar = name == QLatin1String("X") || name == QLatin1String("Y");
    if (!allowX || (!plainVar && !builtinCountVar(name) && !allowNamed)) {
        return false;
    }
    if (var) {
        *var = name;
    }
    return true;
}

/// `powerLTtoughness`: the card's power compared with its own toughness.
bool parsePowerVsToughness(const QString &prop, QString &op)
{
    static const QRegularExpression shape(QStringLiteral("^power(GE|LE|EQ|LT|GT)toughness$"));
    const QRegularExpressionMatch m = shape.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    op = m.captured(1);
    return true;
}

/// The number of card types in a type line: supertypes (Legendary, Basic, ...) and subtypes are not card types.
int countCardTypes(const QStringList &types)
{
    static const QSet<QString> cardTypes = {
        "Artifact", "Battle",     "Conspiracy", "Creature",     "Dungeon", "Enchantment", "Instant", "Kindred",
        "Land",     "Phenomenon", "Plane",      "Planeswalker", "Scheme",  "Sorcery",     "Tribal",  "Vanguard"};
    int count = 0;
    for (const QString &type : types) {
        if (cardTypes.contains(type)) {
            ++count;
        }
    }
    return count;
}

/// A numeric comparison, a parity test (`Even` / `Odd`) or a modulo `M<modulus><remainder>` (`cmcM20`: even,
/// `cmcM21`: odd).
bool compareNumbers(const QString &op, int have, int rhs)
{
    if (op == QLatin1String("GE")) {
        return have >= rhs;
    }
    if (op == QLatin1String("LE")) {
        return have <= rhs;
    }
    if (op == QLatin1String("LT")) {
        return have < rhs;
    }
    if (op == QLatin1String("GT")) {
        return have > rhs;
    }
    if (op == QLatin1String("NE") || op == QLatin1String("NOT")) {
        return have != rhs;
    }
    if (op == QLatin1String("Even")) {
        return have % 2 == 0;
    }
    if (op == QLatin1String("Odd")) {
        return have % 2 != 0;
    }
    if (op.startsWith(QLatin1Char('M'))) {
        const QString digits = op.mid(1);
        const int remainder = digits.back().digitValue();
        const int modulus = digits.size() > 1 ? digits.left(digits.size() - 1).toInt() : 10;
        return modulus > 0 && have % modulus == remainder;
    }
    return have == rhs;
}

/// `powerGE3`, `toughnessLE2`, `cmcGE4`, `totalPT_LE5`, `powerEven`, `cmcChosenEvenOdd`, or (when @p allowX)
/// `cmcLEX`, `powerGEX`; `powerLTY` also needs @p allowY, and any other SVar name (`cmcLEFoo`) needs @p allowNamed.
/// The built-in `Count$` values (`ChosenNumber`, `CardPower`, ...) are read from the board or the event, so they need
/// no X scope. @p var receives the SVar name of a non-literal value; @p rhsStat is the stat name when the right-hand
/// side is another stat (`powerGTbasePower`).
bool parseNumeric(const QString &prop,
                  QString &stat,
                  QString &op,
                  int &value,
                  bool &isX,
                  bool allowX,
                  bool allowY = true,
                  bool allowNamed = false,
                  QString *var = nullptr,
                  QString *rhsStat = nullptr)
{
    if (var) {
        var->clear();
    }
    if (rhsStat) {
        rhsStat->clear();
    }
    // `cmcChosenEvenOdd`: the mana value's parity against the even/odd quality chosen with ChooseEvenOdd.
    if (prop == QLatin1String("cmcChosenEvenOdd")) {
        stat = QStringLiteral("cmc");
        op = QStringLiteral("ChosenEvenOdd");
        value = 0;
        isX = false;
        return true;
    }
    static const QRegularExpression parity(
        QStringLiteral("^(basePower|baseToughness|totalPT|numColors|toughness|power|cmc|numTypes)(Even|Odd)$"));
    if (const QRegularExpressionMatch p = parity.match(prop); p.hasMatch()) {
        stat = p.captured(1);
        op = p.captured(2);
        value = 0;
        isX = false;
        return true;
    }
    // Modulo (`cmcM20`: even, `cmcM21`: odd): the digits are modulus then remainder, so the whole tail is the
    // operator and there is no separate right-hand value.
    static const QRegularExpression modulo(
        QStringLiteral("^(basePower|baseToughness|totalPT|numColors|toughness|power|cmc|numTypes)M([0-9]+)$"));
    if (const QRegularExpressionMatch p = modulo.match(prop); p.hasMatch()) {
        stat = p.captured(1);
        op = QStringLiteral("M") + p.captured(2);
        value = 0;
        isX = false;
        return true;
    }
    static const QRegularExpression shape(QStringLiteral(
        // `totalPT` is written `totalPT_EQX` with an underscore in Forge scripts, the others without one: the
        // optional `_` after the stat group covers both.
        "^(basePower|baseToughness|baseLoyalty|totalPT|numColors|toughness|power|cmc|numTypes)_?"
        "(GE|LE|EQ|LT|GT|NE|NOT)"
        "([0-9]+|Count\\$(?:__kw_)?[A-Z][A-Za-z0-9_]*|"
        "(?:basePower|baseToughness|totalPT|numColors|toughness|power|cmc|numTypes)|(?:__kw_)?[A-Z][A-Za-z0-9_]*)$"));
    const QRegularExpressionMatch m = shape.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    stat = m.captured(1);
    op = m.captured(2);
    const QString rhs = m.captured(3);
    isX = !rhs.at(0).isDigit();
    value = isX ? 0 : rhs.toInt();
    static const QSet<QString> statWords = {"basePower", "baseToughness", "totalPT", "numColors",
                                            "toughness", "power",         "cmc",     "numTypes"};
    if (statWords.contains(rhs)) {
        if (rhsStat) {
            *rhsStat = rhs;
        }
        isX = false;
        return true;
    }
    if (!isX) {
        return true;
    }
    const bool countForm = rhs.startsWith(QLatin1String("Count$"));
    const QString name = rhs == QLatin1String("Chosen") ? QStringLiteral("ChosenNumber") : countForm ? rhs.mid(6) : rhs;
    const bool plainXY = name == QLatin1String("X") || name == QLatin1String("Y");
    // A built-in Count$ value (`ChosenNumber`, `CardPower`, ...) is read from the board or the event, not from a
    // caller-bound SVar, so it needs no X scope; X/Y and other names still do.
    const bool builtin = builtinCountVar(name);
    if ((plainXY && (!allowX || (!allowY && name == QLatin1String("Y")))) ||
        (!plainXY && !builtin && (!allowX || !allowNamed))) {
        return false;
    }
    if (var) {
        *var = name;
    }
    return true;
}

/// `ControllerControls<selector>[_<op><n>]`: the card's controller controls that many permanents matching the
/// selector (Sheltering Prayers' `ControllerControlsLand_LE3`). Without a count suffix the property means at least
/// one (`ControllerControlsIsland`). @p selectorText is the selector as written, the key the facts count under.
bool parseControllerControlsProp(const QString &prop, QString &selectorText, QString &op, int &amount)
{
    static const QString prefix = QStringLiteral("ControllerControls");
    if (!prop.startsWith(prefix) || prop.size() == prefix.size()) {
        return false;
    }
    QString rest = prop.mid(prefix.size());
    op.clear();
    amount = 1;
    const int underscore = rest.lastIndexOf(QLatin1Char('_'));
    if (underscore > 0) {
        static const QRegularExpression cmp(QStringLiteral("^(GE|LE|EQ|LT|GT|NE)([0-9]+)$"));
        const QRegularExpressionMatch m = cmp.match(rest.mid(underscore + 1));
        if (m.hasMatch()) {
            op = m.captured(1);
            amount = m.captured(2).toInt();
            rest = rest.left(underscore);
        }
    }
    if (rest.isEmpty()) {
        return false;
    }
    selectorText = rest;
    return true;
}

/// `ManaSpent EQ0`: the mana spent to cast the card (the per-colour counts summed) compared with a number.
bool parseManaSpentProp(const QString &prop, QString &op, int &value)
{
    static const QRegularExpression shape(QStringLiteral("^ManaSpent\\s*(GE|LE|EQ|LT|GT|NE)([0-9]+)$"));
    const QRegularExpressionMatch m = shape.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    op = m.captured(1);
    value = m.captured(2).toInt();
    return true;
}

/// `ManaCost1` (Urza's Saga's `Artifact.ManaCost0,Artifact.ManaCost1`): the printed mana cost is
/// exactly that much generic mana, as Forge compares the cost's short text. Only the all-generic form is read; a cost
/// with coloured symbols in the property (`ManaCost2 W`) is not.
bool parseManaCostProp(const QString &prop, int &generic)
{
    static const QRegularExpression shape(QStringLiteral("^ManaCost([0-9]{1,2})$"));
    const QRegularExpressionMatch m = shape.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    generic = m.captured(1).toInt();
    return true;
}

/// Whether @p manaCost (a face's `ManaCost:` text) is exactly @p generic generic mana: `0` for {0}, `1` for {1}. No
/// cost at all (`no cost`, or empty for a land or token) is not {0}, and an X, a colour or any other symbol is not
/// generic.
bool manaCostIsExactly(const QString &manaCost, int generic)
{
    const ManaCost cost = ManaCost::parse(manaCost);
    if (cost.noCost || !cost.valid || cost.shards.isEmpty()) {
        return false;
    }
    for (const ManaShard &shard : cost.shards) {
        if (shard.kind != ManaShard::Generic) {
            return false;
        }
    }
    return cost.genericAmount() == generic;
}

/// `ThisTurnEntered`, `ThisTurnEnteredFrom_<Zone>` and their `!` forms. @p from is the server zone
/// name the card must have come from (empty: any), @p negated is true for the `!` forms. False for anything else,
/// including a zone word Forge does not use.
bool parseEnteredProp(const QString &prop, QString &from, bool &negated)
{
    negated = prop.startsWith(QLatin1Char('!'));
    const QString body = negated ? prop.mid(1) : prop;
    from.clear();
    if (body == QLatin1String("ThisTurnEntered")) {
        return true;
    }
    if (!body.startsWith(QLatin1String("ThisTurnEnteredFrom_"))) {
        return false;
    }
    const QString zone = body.mid(20);
    from = forgeZoneToServerZone(zone);
    if (from.isEmpty()) {
        return false;
    }
    return true;
}

/// Stands for a comma that belongs to a name (`namedToothy\, Imaginary Friend`, a sentence keyword) while a
/// selector is split into alternatives.
constexpr QChar kEscapedComma = QChar(0x1F);

/// A keyword that is a whole rules sentence starts like this (Musician's `Keywords$ At the beginning of
/// your upkeep, ...`), and `with` / `without` it names it with its commas.
constexpr QLatin1String kSentenceKeywordStart("At the beginning of ");

/// Keeps a sentence keyword's commas out of the alternative split: from the sentence to the next `+`. A comma of the
/// sentence is prose, followed by a space and a lower case word. Any other comma may start another alternative
/// (`...,Creature`), so the form is refused (false) and that sentence is left as written.
bool protectSentenceKeywords(QString &text)
{
    bool readable = true;
    const QString marker = QLatin1String("with");
    for (qsizetype at = text.indexOf(kSentenceKeywordStart); at >= 0;
         at = text.indexOf(kSentenceKeywordStart, at + 1)) {
        if (!text.left(at).endsWith(marker) && !text.left(at).endsWith(marker + QLatin1String("out"))) {
            continue;
        }
        QList<qsizetype> commas;
        bool prose = true;
        for (qsizetype i = at; i < text.size() && text.at(i) != QLatin1Char('+'); ++i) {
            if (text.at(i) == QLatin1Char(',')) {
                commas.append(i);
                prose = prose && i + 2 < text.size() && text.at(i + 1) == QLatin1Char(' ') && text.at(i + 2).isLower();
            }
        }
        if (!prose) {
            readable = false;
            continue;
        }
        for (const qsizetype i : std::as_const(commas)) {
            text[i] = kEscapedComma;
        }
    }
    return readable;
}

/// `withFlying` / `withoutFlying`: the keyword and whether it is negated. Counter and other
/// parameterised forms (`withCounterP1P1`) are not keywords.
bool parseKeywordProp(const QString &prop, QString &keyword, bool &negated)
{
    // A parameterised `hasKeyword` test: `hasKeywordEnchant:Creature` is the keyword `Enchant:Creature`,
    // `hasKeywordLandwalk:Island` the keyword `Landwalk:Island`.
    static const QString enchantPrefix = QStringLiteral("hasKeywordEnchant:");
    static const QString landwalkPrefix = QStringLiteral("hasKeywordLandwalk:");
    negated = false;
    static const QRegularExpression sentence(QStringLiteral("^with(out)?(") + kSentenceKeywordStart +
                                             QStringLiteral(".+)$"));
    const QRegularExpressionMatch whole = sentence.match(prop);
    if (whole.hasMatch()) {
        negated = !whole.captured(1).isEmpty();
        keyword = whole.captured(2).replace(kEscapedComma, QLatin1Char(','));
        return true;
    }
    if (prop.startsWith(enchantPrefix) && prop.size() > enchantPrefix.size()) {
        keyword = QStringLiteral("Enchant:") + prop.mid(enchantPrefix.size());
        return true;
    }
    if (prop.startsWith(landwalkPrefix) && prop.size() > landwalkPrefix.size()) {
        keyword = QStringLiteral("Landwalk:") + prop.mid(landwalkPrefix.size());
        return true;
    }
    // `hasKeywordFlash` is the same test as `withFlash`.
    static const QRegularExpression shape(
        QStringLiteral("^(?:with(out)?|hasKeyword)([A-Z][A-Za-z]*(?: [A-Za-z']+)*(?:'s(?: [A-Za-z]+)*)?)$"));
    const QRegularExpressionMatch m = shape.match(prop);
    // The name may have more words (`withFirst Strike`, `withStart your engines`). Player and card-set tests
    // that share the `with` prefix (`withMostLife`, `withSharedCardType`) are not keywords. `withTypeCycling` is one
    // after all: a type cycling ability is a keyword (`K:TypeCycling:Basic:2`), like `withCycling`.
    static const QStringList notKeywords = {"Counter", "Total", "Lethal", "Most", "More",
                                            "Lowest",  "Types", "Shared", "At"};
    if (!m.hasMatch() || std::any_of(notKeywords.cbegin(), notKeywords.cend(),
                                     [&m](const QString &prefix) { return m.captured(2).startsWith(prefix); })) {
        // A hidden keyword is arbitrary text (`hasKeywordCARDNAME count as Flame Burst.`), which the
        // shape above does not match. `hasKeyword` always names a keyword, so the rest is kept as written and matched
        // against the card's keyword list.
        if (prop.startsWith(QLatin1String("hasKeyword")) && prop.size() > 10) {
            keyword = prop.mid(10);
            negated = false;
            return true;
        }
        return false;
    }
    negated = !m.captured(1).isEmpty();
    keyword = m.captured(2);
    return true;
}

/// `canProduceManaColor <colour>`: what a card's mana abilities can produce. Forge writes the
/// colour as a word after the property (`canProduceManaColor Colorless`), so the word is read with or without a space.
bool parseCanProduceManaColorProp(const QString &prop, QString &color)
{
    static const QString prefix = QStringLiteral("canProduceManaColor");
    if (!prop.startsWith(prefix) || prop.size() <= prefix.size()) {
        return false;
    }
    const QString word = prop.mid(prefix.size()).trimmed();
    if (!isWubrgOrColorlessName(word)) {
        return false;
    }
    color = word;
    return true;
}

/// `hasAbility <spec>`: the card has an ability matching the spec. Only the activated
/// forms are read here; any other predicate stays manual rather than being guessed.
bool parseHasAbilityProp(const QString &prop, QString &spec)
{
    static const QString prefix = QStringLiteral("hasAbility ");
    if (!prop.startsWith(prefix)) {
        return false;
    }
    spec = prop.mid(prefix.size()).trimmed();
    return spec == QLatin1String("Activated") || spec == QLatin1String("Activated.hasTapCost") ||
           spec == QLatin1String("Activated.!hasTapCost") ||
           // `Activated.otherAbility`: an activated ability other than the one whose gate asks. The facts count
           // granted abilities too, so they keep that answer apart (CardFacts::hasOtherActivatedAbility).
           spec == QLatin1String("Activated.otherAbility") ||
           // `Activated.Exhaust`: an exhaust ability (Sala, Deck Boss).
           spec == QLatin1String("Activated.Exhaust");
}

/// Forge's indexed kicker test `kicked <n>` (the n-th kicker was paid). The server records only how
/// many kickers were paid, so the count is the most it can read. False when @p prop is not that shape.
bool parseKickedCountProp(const QString &prop, int &count)
{
    static const QRegularExpression form(QStringLiteral("^kicked (\\d+)$"));
    const QRegularExpressionMatch m = form.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    count = m.captured(1).toInt();
    return count > 0;
}

/// A property answered from a recorded fact: Unknown until the caller set the Known flag.
Match flagMatch(bool known, bool holds)
{
    return !known ? Match::Unknown : holds ? Match::Yes : Match::No;
}

Match hasKeywordFact(const CardFacts &card, const QString &keyword)
{
    if (!card.keywordsKnown) {
        return Match::Unknown;
    }
    for (const QString &k : card.keywords) {
        const QString t = k.trimmed();
        if (t == keyword || t.startsWith(keyword + QLatin1Char(':')) || t.startsWith(keyword + QLatin1Char(' '))) {
            return Match::Yes;
        }
    }
    return card.keywordsIncomplete ? Match::Unknown : Match::No;
}

/// `namedFoo`: the card's name is "Foo". Returns false when @p prop is not that form.
bool parseNamedProp(const QString &prop, QString &name)
{
    static const QString prefix = QStringLiteral("named");
    if (!prop.startsWith(prefix) || prop.size() <= prefix.size()) {
        return false;
    }
    const QChar first = prop.at(prefix.size());
    if (!first.isUpper() && !first.isDigit() && first != QLatin1Char('"') && first != QLatin1Char('\'')) {
        return false;
    }
    // Forge writes `;` for the comma in a name (`namedEzio; Blade of Vengeance`) where it is not a `\,` escape.
    name = prop.mid(prefix.size()).trimmed().replace(kEscapedComma, QLatin1Char(','));
    name.replace(QLatin1Char(';'), QLatin1Char(','));
    return true;
}

/// A face-down card has no name (CR 708.2), so it is named nothing; a name the server can't read is Unknown. A split
/// card away from the stack is named by both halves, which the facts do not tell apart, so a half match is Unknown.
Match namedMatch(const CardFacts &card, const QString &name)
{
    if (card.nameless) {
        return Match::No;
    }
    if (!card.nameKnown) {
        return Match::Unknown;
    }
    if (card.name == name) {
        return Match::Yes;
    }
    for (const QString &half : card.name.split(QStringLiteral(" // "))) {
        if (card.name.contains(QLatin1String(" // ")) && half.trimmed() == name) {
            return Match::Unknown;
        }
    }
    return Match::No;
}

enum class SharesKind
{
    None,
    SharesName,
    DoesNotShareName,
    SharesCreatureType,
    SharesCardType,
    SharesPermanentType,
    SharesColor,
    SharesLandType,
    SharesCMC,
    SharesOwner,
};

/// The reference words every shares-with test reads: the card sets the facts carry for a name and a type test
/// alike. A kind adds only the words it alone can answer.
const QSet<QString> &sharedShareRefs()
{
    static const QSet<QString> refs = {
        QStringLiteral("Self"), QStringLiteral("Enchanted"), QStringLiteral("Equipped"), QStringLiteral("ChosenCard"),
        QStringLiteral("Imprinted"), QStringLiteral("Targeted"), QStringLiteral("TriggeredCard"),
        QStringLiteral("TriggeredCardLKICopy"), QStringLiteral("TriggeredAttacker"),
        QStringLiteral("TriggeredAttackerLKICopy"), QStringLiteral("TriggeredCards"), QStringLiteral("Remembered"),
        QStringLiteral("Sacrificed"),
        // CONNECT: the host a sacrificed Aura was on.
        QStringLiteral("AttachedBy Sacrificed"), QStringLiteral("Exiled"), QStringLiteral("Discarded")};
    return refs;
}

/// The references only a name test answers: whole zones and sets of permanents, whose names the facts keep but
/// whose types they do not.
const QSet<QString> &nameOnlyShareRefs()
{
    static const QSet<QString> refs = {QStringLiteral("YourGraveyard"),        QStringLiteral("Graveyard"),
                                       QStringLiteral("Battlefield"),          QStringLiteral("NonToken"),
                                       QStringLiteral("OtherYourBattlefield"), QStringLiteral("Room.YouCtrl"),
                                       QStringLiteral("ThisTurnCast")};
    return refs;
}

/// A reference that is itself a selector (`sharesCreatureTypeWith Valid Creature.YouCtrl`, and
/// Forge's `ValidExile <selector>` spelling). The nested selector is parsed to know the form is supported; the cards
/// it matches are filled into CardFacts::selectorRefs by the server.
bool validShareRef(const QString &ref,
                   const QList<PrecompiledNested> *pre = nullptr,
                   QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    if (!ref.startsWith(QLatin1String("Valid ")) && !ref.startsWith(QLatin1String("ValidExile "))) {
        return false;
    }
    const QString inner = ref.section(QLatin1Char(' '), 1);
    if (pre) {
        for (const PrecompiledNested &n : *pre) {
            if (n.text == inner) {
                return n.selector && n.selector->isSupported();
            }
        }
    }
    if (nestedCache) {
        if (const auto it = nestedCache->constFind(inner); it != nestedCache->constEnd()) {
            return *it && (*it)->isSupported();
        }
    }
    // A nested selector may name a shares reference again; a few levels are read, deeper text is refused.
    static thread_local int depth = 0;
    if (depth >= 4) {
        return false;
    }
    ++depth;
    struct Guard
    {
        ~Guard()
        {
            --depth;
        }
    } guard;
    const auto parsed = std::make_shared<const ValidSelector>(ValidSelector::parse(inner));
    if (nestedCache) {
        nestedCache->insert(inner, parsed);
    }
    return parsed->isSupported();
}

bool shareTypeRef(const QString &ref,
                  const QSet<QString> &typeRefs,
                  const QList<PrecompiledNested> *pre = nullptr,
                  QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    return typeRefs.contains(ref) || validShareRef(ref, pre, nestedCache);
}

/// Splits a property list on '+', but keeps a nested `Valid <selector>` / `ValidExile <selector>`
/// whole: the reference is the rest of the text, and the nested selector uses '+' itself
/// (`SharesColorWith Valid Creature.Legendary+YouCtrl` is one reference).
QStringList splitPropsKeepingValidRefs(const QString &text)
{
    const QStringList parts = text.split(QLatin1Char('+'));
    QStringList out;
    for (int i = 0; i < parts.size(); ++i) {
        out.append(parts[i]);
        const QString &prop = parts[i];
        const bool refProp = prop.contains(QLatin1String(" Valid ")) || prop.contains(QLatin1String(" ValidExile ")) ||
                             prop.startsWith(QLatin1String("Valid ")) || prop.startsWith(QLatin1String("ValidExile "));
        if (refProp) {
            for (int j = i + 1; j < parts.size(); ++j) {
                out.last() += QLatin1Char('+') + parts[j];
            }
            break;
        }
    }
    return out;
}

bool parseSharesProp(const QString &rawProp,
                     SharesKind &kind,
                     QString &ref,
                     const QList<PrecompiledNested> *pre = nullptr,
                     QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    // `Imprinted.ExiledWithSource` names the imprinted cards still in exile, the record `Imprinted`
    // keeps (an imprint forget trigger drops a card that leaves exile). Read the suffix as the plain reference.
    // A nested `Valid <selector>` keeps its own text: ExiledWithSource is a property of the nested selector there.
    QString prop = rawProp;
    if (!prop.contains(QLatin1String(" Valid ")) && !prop.contains(QLatin1String(" ValidExile "))) {
        prop.replace(QLatin1String(" Imprinted.ExiledWithSource"), QLatin1String(" Imprinted"));
        // `ExiledWithSource` is the same reference as `Exiled`: the cards the source exiled that are still in exile.
        if (prop.endsWith(QLatin1String(" ExiledWithSource"))) {
            prop.chop(10); // "WithSource": "... ExiledWithSource" -> "... Exiled"
        }
    }
    // `RememberedCard` is Forge's other spelling of the chain's remembered cards (`sharesCardTypeWith RememberedCard`).
    if (prop.endsWith(QLatin1String(" RememberedCard"))) {
        prop.chop(4);
    }
    // The same card sets under the spellings a `CantBeCast` name test uses. `ExiledWith`,
    // `Remembered.ExiledWithSource` and `ValidExile Card.ExiledWithSource` are the cards the source exiled that are
    // still in exile (the `Exiled` slot); `RememberedLKI` is the card an Effect remembered (the `Remembered` slot).
    if (prop.startsWith(QLatin1String("sharesNameWith "))) {
        const QString named = prop.mid(15).trimmed();
        if (named == QLatin1String("ExiledWith") || named == QLatin1String("Remembered.ExiledWithSource") ||
            named == QLatin1String("ValidExile Card.ExiledWithSource")) {
            prop = QStringLiteral("sharesNameWith Exiled");
        } else if (named == QLatin1String("RememberedLKI")) {
            prop = QStringLiteral("sharesNameWith Remembered");
        }
    }
    kind = SharesKind::None;
    ref.clear();
    // One shared reference set for every shares-with test; the name test also reads the zone sets.
    static const QSet<QString> nameRefs = [] {
        QSet<QString> refs = sharedShareRefs();
        refs.unite(nameOnlyShareRefs());
        return refs;
    }();
    const QSet<QString> &typeRefs = sharedShareRefs();
    // A plain selector as the name reference (`doesNotShareNameWith Aura.YouCtrl`) is the nested-selector reference
    // `Valid Aura.YouCtrl`: the board cards it matches, filled by the server like any `Valid <selector>`.
    if (prop.startsWith(QLatin1String("doesNotShareNameWith "))) {
        const QString named = prop.mid(21).trimmed();
        if (named.contains(QLatin1Char('.')) && !named.contains(QLatin1Char(' ')) && !nameRefs.contains(named)) {
            prop = QStringLiteral("doesNotShareNameWith Valid ") + named;
        }
    }
    // `sameName` is the card having the same name as the source: the bare `sharesNameWith` (Self) test.
    if (prop == QLatin1String("sharesNameWith") || prop == QLatin1String("sameName")) {
        kind = SharesKind::SharesName;
        ref = QStringLiteral("Self");
        return true;
    }
    if (prop.startsWith(QLatin1String("sharesNameWith "))) {
        ref = prop.mid(15).trimmed();
        if (!nameRefs.contains(ref) && !validShareRef(ref, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesName;
        return true;
    }
    if (prop == QLatin1String("doesNotShareNameWith")) {
        kind = SharesKind::DoesNotShareName;
        ref = QStringLiteral("Self");
        return true;
    }
    if (prop.startsWith(QLatin1String("doesNotShareNameWith "))) {
        ref = prop.mid(21).trimmed();
        if (!nameRefs.contains(ref) && !validShareRef(ref, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::DoesNotShareName;
        return true;
    }
    // The card has the same owner as the card that set the trigger off (`sharesOwnerWith
    // TriggeredCard`, Reincarnation). Only that reference carries an owner in the facts.
    if (prop == QLatin1String("sharesOwnerWith TriggeredCard")) {
        kind = SharesKind::SharesOwner;
        ref = QStringLiteral("TriggeredCard");
        return true;
    }
    if (prop == QLatin1String("sharesCreatureTypeWith")) {
        kind = SharesKind::SharesCreatureType;
        ref = QStringLiteral("Self");
        return true;
    }
    if (prop.startsWith(QLatin1String("sharesCreatureTypeWith "))) {
        ref = prop.mid(23).trimmed();
        if (ref != QLatin1String("Commander") && !shareTypeRef(ref, typeRefs, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesCreatureType;
        return true;
    }
    if (prop == QLatin1String("sharesCardTypeWith")) {
        kind = SharesKind::SharesCardType;
        ref = QStringLiteral("Self");
        return true;
    }
    if (prop.startsWith(QLatin1String("sharesCardTypeWith "))) {
        ref = prop.mid(19).trimmed();
        if (!shareTypeRef(ref, typeRefs, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesCardType;
        return true;
    }
    if (prop.startsWith(QLatin1String("sharesPermanentTypeWith "))) {
        ref = prop.mid(24).trimmed();
        if (!shareTypeRef(ref, typeRefs, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesPermanentType;
        return true;
    }
    // Forge writes the colour form capitalised (`SharesColorWith`), unlike the other shares tests.
    if (prop.startsWith(QLatin1String("SharesColorWith")) || prop.startsWith(QLatin1String("sharesColorWith"))) {
        const QString refText = prop.mid(15).trimmed();
        ref = refText.isEmpty() ? QStringLiteral("Self") : refText;
        // MostProminentColor is a colour reference (the most common colours among the battlefield's permanents).
        // Only the references the facts carry colours for (colorRefFor); a card set such as `Remembered`
        // would answer Unknown forever, so it stays manual.
        static const QSet<QString> colorRefs = {QStringLiteral("Self"),
                                                QStringLiteral("Enchanted"),
                                                QStringLiteral("Equipped"),
                                                QStringLiteral("ChosenCard"),
                                                QStringLiteral("Imprinted"),
                                                QStringLiteral("Targeted"),
                                                QStringLiteral("TriggeredCard"),
                                                QStringLiteral("TriggeredCardLKICopy"),
                                                QStringLiteral("Sacrificed"),
                                                QStringLiteral("LastCastThisTurn"),
                                                QStringLiteral("MostProminentColor"),
                                                QStringLiteral("TopOfLibrary"),
                                                QStringLiteral("TriggeredProduced")};
        if (!colorRefs.contains(ref) && !validShareRef(ref, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesColor;
        return true;
    }
    if (prop == QLatin1String("sharesLandTypeWith")) {
        kind = SharesKind::SharesLandType;
        ref = QStringLiteral("Self");
        return true;
    }
    if (prop.startsWith(QLatin1String("sharesLandTypeWith "))) {
        ref = prop.mid(19).trimmed();
        if (!shareTypeRef(ref, typeRefs, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesLandType;
        return true;
    }
    // Forge writes the mana value form capitalised (`SharesCMCWith`).
    if (prop.startsWith(QLatin1String("SharesCMCWith")) || prop.startsWith(QLatin1String("sharesCMCWith"))) {
        const QString refText = prop.mid(13).trimmed();
        ref = refText.isEmpty() ? QStringLiteral("Self") : refText;
        if (!shareTypeRef(ref, typeRefs, pre, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesCMC;
        return true;
    }
    return false;
}

/// `TriggeredCard`, `TriggeredAttacker`, `TriggeredNewCard`, `TriggeredTarget` as selector words: the card is
/// that object of the offered trigger being resolved. Each answers Unknown unless the resolve supplied the object.
enum class TriggerObject
{
    None,
    Card,
    Attacker,
    NewCard,
    Target,
};

TriggerObject triggerObjectOf(const QString &word)
{
    if (word == QLatin1String("TriggeredCard")) {
        return TriggerObject::Card;
    }
    if (word == QLatin1String("TriggeredAttacker")) {
        return TriggerObject::Attacker;
    }
    if (word == QLatin1String("TriggeredNewCard")) {
        return TriggerObject::NewCard;
    }
    if (word == QLatin1String("TriggeredTarget")) {
        return TriggerObject::Target;
    }
    return TriggerObject::None;
}

const CardFacts::TriggerObjectRef &triggerObjectRef(const CardFacts &card, TriggerObject object)
{
    switch (object) {
        case TriggerObject::Attacker:
            return card.triggeredAttackerObject;
        case TriggerObject::NewCard:
            return card.triggeredNewCardObject;
        case TriggerObject::Target:
            return card.triggeredTargetObject;
        case TriggerObject::Card:
        case TriggerObject::None:
            break;
    }
    return card.triggeredCardObject;
}

Match matchTriggerObject(const CardFacts &card, TriggerObject object)
{
    const CardFacts::TriggerObjectRef &ref = triggerObjectRef(card, object);
    return !ref.known ? Match::Unknown : ref.isObject ? Match::Yes : Match::No;
}

/// The card is the selector's source itself.
bool isSourceProp(const QString &prop)
{
    return prop == QLatin1String("Self") || prop == QLatin1String("StrictlySelf") ||
           prop == QLatin1String("EffectSource");
}

/// `ChosenMode<Name>`: the source's chosen mode (a GenericChoice with `SetChosenMode$ True`) is `<Name>`.
bool parseChosenModeProp(const QString &prop, QString &mode)
{
    if (!prop.startsWith(QLatin1String("ChosenMode"))) {
        return false; // cheap test first
    }
    static const QRegularExpression shape(QStringLiteral("^ChosenMode([A-Za-z0-9_]+)$"));
    const QRegularExpressionMatch m = shape.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    mode = m.captured(1);
    return true;
}

QStringList splitNameHalves(const QString &name)
{
    QStringList halves;
    if (!name.contains(QLatin1String(" // "))) {
        if (!name.isEmpty()) {
            halves.append(name);
        }
        return halves;
    }
    for (const QString &half : name.split(QStringLiteral(" // "))) {
        const QString t = half.trimmed();
        if (!t.isEmpty()) {
            halves.append(t);
        }
    }
    return halves;
}

const CardFacts::NameRef *nameRefFor(const CardFacts &card, const QString &ref)
{
    if (ref == QLatin1String("Self")) {
        return &card.sourceNameRef;
    }
    if (ref == QLatin1String("Enchanted") || ref == QLatin1String("Equipped")) {
        return &card.attachedHostNameRef;
    }
    if (ref == QLatin1String("YourGraveyard")) {
        return &card.yourGraveyardNames;
    }
    if (ref == QLatin1String("Graveyard")) {
        return &card.graveyardNames;
    }
    if (ref == QLatin1String("Battlefield")) {
        return &card.battlefieldNames;
    }
    if (ref == QLatin1String("NonToken")) {
        return &card.nonTokenNames;
    }
    if (ref == QLatin1String("OtherYourBattlefield")) {
        return &card.otherYourBattlefieldNames;
    }
    if (ref == QLatin1String("Room.YouCtrl")) {
        return &card.roomYouCtrlNames;
    }
    if (ref == QLatin1String("ChosenCard")) {
        return &card.chosenCardNames;
    }
    if (ref == QLatin1String("Imprinted")) {
        return &card.imprintedNames;
    }
    if (ref == QLatin1String("ThisTurnCast")) {
        return &card.thisTurnCastNames;
    }
    if (ref == QLatin1String("Targeted")) {
        return &card.targetedNames;
    }
    if (ref == QLatin1String("TriggeredCard") || ref == QLatin1String("TriggeredCardLKICopy")) {
        return &card.triggeredCardNames;
    }
    if (ref == QLatin1String("TriggeredAttacker") || ref == QLatin1String("TriggeredAttackerLKICopy")) {
        return &card.triggeredAttackerRef.names;
    }
    if (ref == QLatin1String("TriggeredCards")) {
        return &card.triggeredCardsRef.names;
    }
    if (ref == QLatin1String("Remembered")) {
        return &card.rememberedRef.names;
    }
    if (ref == QLatin1String("Sacrificed")) {
        return &card.sacrificedRef.names;
    }
    if (ref == QLatin1String("Exiled")) {
        return &card.exiledRef.names;
    }
    if (ref == QLatin1String("Discarded")) {
        return &card.discardedRef.names;
    }
    return nullptr;
}

/// The cards a nested `Valid <selector>` reference matched, as the server filled them. Null when
/// the reference was not supplied, which makes the shares test Unknown.
const CardFacts::CardSetRef *selectorRefFor(const CardFacts &card, const QString &ref)
{
    if (!ref.startsWith(QLatin1String("Valid ")) && !ref.startsWith(QLatin1String("ValidExile "))) {
        return nullptr;
    }
    const auto found = card.selectorRefs.constFind(ref);
    return found == card.selectorRefs.constEnd() ? nullptr : &*found;
}

/// CR 201.2 / 708.2: a nameless (face-down) card has no name and shares a name with nothing.
Match matchSharesName(const CardFacts &card, const QString &ref)
{
    if (card.nameless) {
        return Match::No;
    }
    if (!card.nameKnown) {
        return Match::Unknown;
    }
    CardFacts::NameRef effective;
    if (ref == QLatin1String("Self") && card.isSource && !card.sourceNameRef.known) {
        effective.known = true;
        effective.names.append(card.name);
        if (card.nameBothHalves && card.name.contains(QLatin1String(" // "))) {
            effective.names.append(splitNameHalves(card.name));
        }
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, ref)) {
        effective = set->names;
    } else if (const CardFacts::NameRef *slot = nameRefFor(card, ref)) {
        effective = *slot;
    } else {
        return Match::Unknown;
    }

    QStringList candidateNames{card.name};
    if (card.nameBothHalves && card.name.contains(QLatin1String(" // "))) {
        candidateNames.append(splitNameHalves(card.name));
    }
    for (const QString &candidateName : candidateNames) {
        if (effective.names.contains(candidateName)) {
            return Match::Yes;
        }
    }
    // Away from the stack/battlefield (nameBothHalves) halves are already exact matches above; otherwise a half
    // comparison against a split name is ambiguous like namedMatch.
    if (!card.nameBothHalves && card.name.contains(QLatin1String(" // "))) {
        const QStringList cardHalves = splitNameHalves(card.name);
        for (const QString &refName : effective.names) {
            for (const QString &refHalf : splitNameHalves(refName)) {
                if (cardHalves.contains(refHalf)) {
                    return Match::Unknown;
                }
            }
        }
    } else {
        for (const QString &refName : effective.names) {
            if (refName.contains(QLatin1String(" // ")) && splitNameHalves(refName).contains(card.name)) {
                return Match::Unknown;
            }
        }
    }
    return effective.known ? Match::No : Match::Unknown;
}

/// CR 205.3m: only Creature, Kindred, and Tribal objects have creature subtypes.
QStringList creatureSubtypesOf(const QStringList &types)
{
    if (!types.contains(QLatin1String("Creature")) && !types.contains(QLatin1String("Kindred")) &&
        !types.contains(QLatin1String("Tribal"))) {
        return {};
    }
    static const QSet<QString> otherNonCreature = {"Ongoing", "Elite", "Host"};
    QStringList out;
    for (const QString &word : types) {
        if (!nonCreatureWords().contains(word) && !isCardTypeWord(word) && !otherNonCreature.contains(word) &&
            subtypeOwner(word) == QLatin1String("Creature")) {
            out.append(word);
        }
    }
    return out;
}

const CardFacts::CreatureTypeRef *typeRefFor(const CardFacts &card, const QString &ref)
{
    if (ref == QLatin1String("Commander")) {
        return &card.commanderTypeRef;
    }
    if (ref == QLatin1String("Targeted")) {
        return &card.targetedTypeRef;
    }
    if (ref == QLatin1String("TriggeredCard") || ref == QLatin1String("TriggeredCardLKICopy")) {
        return &card.triggeredCardTypeRef;
    }
    if (ref == QLatin1String("TriggeredAttacker") || ref == QLatin1String("TriggeredAttackerLKICopy")) {
        return &card.triggeredAttackerRef.types;
    }
    if (ref == QLatin1String("TriggeredCards")) {
        return &card.triggeredCardsRef.types;
    }
    if (ref == QLatin1String("Remembered")) {
        return &card.rememberedRef.types;
    }
    if (ref == QLatin1String("Sacrificed")) {
        return &card.sacrificedRef.types;
    }
    if (ref == QLatin1String("AttachedBy Sacrificed")) {
        // CONNECT: the creature types of the host a sacrificed Aura was on.
        return &card.attachedBySacrificedTypeRef;
    }
    if (ref == QLatin1String("Exiled")) {
        return &card.exiledRef.types;
    }
    if (ref == QLatin1String("Discarded")) {
        return &card.discardedRef.types;
    }
    return nullptr;
}

/// The card types two cards can share (CR 205.2a). Supertypes (Legendary, Snow, Basic, World) are not card types, so
/// isCardTypeWord(), which accepts them, is not the test here.
const QStringList &sharedCardTypeWords()
{
    static const QStringList words = [] {
        QStringList all = permanentTypeWords();
        all << QStringLiteral("Instant") << QStringLiteral("Sorcery") << QStringLiteral("Kindred");
        return all;
    }();
    return words;
}

/// `sharesCardTypeWith` / `sharesPermanentTypeWith`: the card and the reference share at least one of the types in
/// @p words.
Match matchSharesTypeOf(const CardFacts &card, const QString &ref, const QStringList &words)
{
    CardFacts::CreatureTypeRef effective;
    if (ref == QLatin1String("Self")) {
        if (card.sourceTypeRef.known || card.sourceTypeRef.typesMutable) {
            effective = card.sourceTypeRef;
        } else if (card.isSource) {
            effective.known = card.typesKnown;
            effective.typesMutable = card.typesMutable;
            effective.types = card.types;
        }
    } else if (ref == QLatin1String("Enchanted") || ref == QLatin1String("Equipped")) {
        effective = card.attachedHostTypeRef;
    } else if (ref == QLatin1String("ChosenCard")) {
        effective = card.chosenCardTypeRef;
    } else if (ref == QLatin1String("Imprinted")) {
        effective = card.imprintedTypeRef;
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, ref)) {
        effective = set->types;
    } else if (const CardFacts::CreatureTypeRef *slot = typeRefFor(card, ref)) {
        effective = *slot;
    }
    if (card.typesMutable || effective.typesMutable || !card.typesKnown || !effective.known) {
        return Match::Unknown;
    }
    const auto has = [](const QStringList &types, const QString &word) {
        // Tribal is the old name of Kindred.
        return types.contains(word) || (word == QLatin1String("Kindred") && types.contains(QLatin1String("Tribal")));
    };
    for (const QString &word : words) {
        if (has(card.types, word) && has(effective.types, word)) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// The card's owner against the owner of the card that set the offered trigger off. Unknown where
/// either id was not read, never "no".
Match matchSharesOwner(const CardFacts &card)
{
    if (card.ownerId < 0 || card.triggeredCardOwnerId < 0) {
        return Match::Unknown;
    }
    return card.ownerId == card.triggeredCardOwnerId ? Match::Yes : Match::No;
}

Match matchSharesCreatureType(const CardFacts &card, const QString &ref)
{
    CardFacts::CreatureTypeRef effective;
    if (ref == QLatin1String("Self")) {
        if (card.sourceTypeRef.known || card.sourceTypeRef.typesMutable) {
            effective = card.sourceTypeRef;
        } else if (card.isSource) {
            effective.known = card.typesKnown;
            effective.typesMutable = card.typesMutable;
            effective.changeling = card.changeling;
            effective.types = card.types;
        }
    } else if (ref == QLatin1String("Enchanted") || ref == QLatin1String("Equipped")) {
        effective = card.attachedHostTypeRef;
    } else if (ref == QLatin1String("ChosenCard")) {
        effective = card.chosenCardTypeRef;
    } else if (ref == QLatin1String("Imprinted")) {
        effective = card.imprintedTypeRef;
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, ref)) {
        effective = set->types;
    } else if (const CardFacts::CreatureTypeRef *slot = typeRefFor(card, ref)) {
        effective = *slot;
    }
    if (card.typesMutable || effective.typesMutable) {
        return Match::Unknown;
    }
    if (!card.typesKnown || !effective.known) {
        return Match::Unknown;
    }
    const QStringList cardSubs = creatureSubtypesOf(card.types);
    const QStringList refSubs = creatureSubtypesOf(effective.types);
    const bool cardHasAny = card.changeling || !cardSubs.isEmpty();
    const bool refHasAny = effective.changeling || !refSubs.isEmpty();
    if (!cardHasAny || !refHasAny) {
        return Match::No;
    }
    if (card.changeling || effective.changeling) {
        return Match::Yes;
    }
    for (const QString &sub : cardSubs) {
        if (refSubs.contains(sub)) {
            return Match::Yes;
        }
    }
    return Match::No;
}

const CardFacts::ColorRef *colorRefFor(const CardFacts &card, const QString &ref)
{
    if (ref == QLatin1String("Self")) {
        return &card.sourceColorRef;
    }
    if (ref == QLatin1String("Enchanted") || ref == QLatin1String("Equipped")) {
        return &card.attachedHostColorRef;
    }
    if (ref == QLatin1String("ChosenCard")) {
        return &card.chosenCardColorRef;
    }
    if (ref == QLatin1String("Imprinted")) {
        return &card.imprintedColorRef;
    }
    if (ref == QLatin1String("Targeted")) {
        return &card.targetedColorRef;
    }
    if (ref == QLatin1String("TriggeredCard") || ref == QLatin1String("TriggeredCardLKICopy")) {
        return &card.triggeredCardColorRef;
    }
    if (ref == QLatin1String("Sacrificed")) {
        return &card.sacrificedRef.colors; // the colours of the cards the cost sacrificed (Mind Extraction)
    }
    if (ref == QLatin1String("LastCastThisTurn")) {
        return &card.lastCastColorRef;
    }
    if (ref == QLatin1String("TopOfLibrary")) {
        return &card.topOfLibraryColorRef;
    }
    return nullptr;
}

/// The colour names of mana letters (WUBRG order; `C`, colourless, names no colour).
QStringList colorsOfManaLetters(const QString &letters)
{
    QStringList out;
    for (const QChar letter : letters) {
        const QString color = wubrgNameForLetter(letter);
        if (!color.isEmpty() && !out.contains(color)) {
            out.append(color);
        }
    }
    return out;
}

/// CR 105.2: `SharesColorWith`: the card and the reference share at least one colour (two colourless cards share none).
Match matchSharesColor(const CardFacts &card, const QString &ref)
{
    if (!card.colorsKnown) {
        return Match::Unknown;
    }
    CardFacts::ColorRef effective;
    if (ref == QLatin1String("MostProminentColor")) {
        // The most common colours among all permanents, ties included.
        if (!card.boardSummary.known) {
            return boardReadMiss();
        }
        effective.known = true;
        effective.colors = card.boardSummary.mostProminentColors;
    } else if (ref == QLatin1String("TriggeredProduced")) {
        // The mana the triggering tap produced, as the offer recorded its letters.
        effective.known = card.triggeredProducedManaKnown;
        effective.colors = colorsOfManaLetters(card.triggeredProducedMana);
    } else if (ref == QLatin1String("Self") && card.isSource && !card.sourceColorRef.known) {
        effective.known = card.colorsKnown;
        effective.colors = card.colors;
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, ref)) {
        effective = set->colors;
    } else if (const CardFacts::ColorRef *slot = colorRefFor(card, ref)) {
        effective = *slot;
    } else {
        return Match::Unknown;
    }
    if (!effective.known) {
        return Match::Unknown;
    }
    for (const QString &color : card.colors) {
        if (effective.colors.contains(color)) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// CR 305.6: `sharesLandTypeWith`: the card and the reference share at least one land subtype (a basic land type
/// or another land type such as Gate or Desert).
Match matchSharesLandType(const CardFacts &card, const QString &ref)
{
    CardFacts::CreatureTypeRef effective;
    if (ref == QLatin1String("Self")) {
        if (card.sourceTypeRef.known || card.sourceTypeRef.typesMutable) {
            effective = card.sourceTypeRef;
        } else if (card.isSource) {
            effective.known = card.typesKnown;
            effective.typesMutable = card.typesMutable;
            effective.types = card.types;
        }
    } else if (ref == QLatin1String("Enchanted") || ref == QLatin1String("Equipped")) {
        effective = card.attachedHostTypeRef;
    } else if (ref == QLatin1String("ChosenCard")) {
        effective = card.chosenCardTypeRef;
    } else if (ref == QLatin1String("Imprinted")) {
        effective = card.imprintedTypeRef;
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, ref)) {
        effective = set->types;
    } else if (const CardFacts::CreatureTypeRef *slot = typeRefFor(card, ref)) {
        effective = *slot;
    }
    if (card.typesMutable || effective.typesMutable || !card.typesKnown || !effective.known) {
        return Match::Unknown;
    }
    for (const QString &t : card.types) {
        if (subtypeOwner(t) == QLatin1String("Land") && effective.types.contains(t)) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// `SharesCMCWith <ref>`: the card's mana value equals one of the reference objects' (CR 202.3 compares the
/// mana value). A partially known reference can still answer Yes; a No needs every reference value read.
Match matchSharesCMC(const CardFacts &card, const QString &ref)
{
    if (!card.cmcKnown) {
        return Match::Unknown;
    }
    CardFacts::ManaValueRef effective;
    if (ref == QLatin1String("Self") && card.isSource && !card.sourceNameRef.manaValues.known) {
        effective.known = true;
        effective.values = {card.cmc};
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, ref)) {
        effective = set->names.manaValues;
    } else if (const CardFacts::NameRef *slot = nameRefFor(card, ref)) {
        effective = slot->manaValues;
    } else {
        return Match::Unknown;
    }
    if (effective.values.contains(card.cmc)) {
        return Match::Yes;
    }
    return effective.known ? Match::No : Match::Unknown;
}

/// `<colour>Source` ("a red source", `Card.RedSource` of a damage watcher): a source of that colour, read as the
/// colour itself. Returns the colour word, or empty when the property is not one of these.
QString colorSourceWord(const QString &prop)
{
    static const QString suffix = QStringLiteral("Source");
    if (!prop.endsWith(suffix)) {
        return QString();
    }
    const QString word = prop.left(prop.size() - suffix.size());
    return isWubrgOrColorlessName(word) ? word : QString();
}

/// Colour properties: a colour (`White`), its exclusion (`nonBlack`), `Colorless`, `MultiColor`, `MonoColor`, and a
/// `<colour>Source` ("a red source").
bool isColorProp(const QString &prop)
{
    static const QSet<QString> words = {"MultiColor", "Colorless", "MonoColor"};
    return words.contains(prop) || isWubrgName(prop) || prop == QLatin1String("nonColorless") ||
           !colorSourceWord(prop).isEmpty() || (prop.startsWith(QLatin1String("non")) && isWubrgName(prop.mid(3)));
}

Match colorPropMatch(const QString &prop, const CardFacts &card)
{
    if (!card.colorsKnown) {
        return Match::Unknown;
    }
    if (const QString source = colorSourceWord(prop); !source.isEmpty()) {
        return colorPropMatch(source, card);
    }
    const int count = card.colors.size();
    if (prop == QLatin1String("MultiColor")) {
        return count >= 2 ? Match::Yes : Match::No;
    }
    if (prop == QLatin1String("MonoColor")) {
        return count == 1 ? Match::Yes : Match::No;
    }
    if (prop == QLatin1String("Colorless")) {
        return count == 0 ? Match::Yes : Match::No;
    }
    if (prop == QLatin1String("nonColorless")) {
        return count > 0 ? Match::Yes : Match::No;
    }
    if (prop.startsWith(QLatin1String("non"))) {
        return card.colors.contains(prop.mid(3), Qt::CaseInsensitive) ? Match::No : Match::Yes;
    }
    return card.colors.contains(prop, Qt::CaseInsensitive) ? Match::Yes : Match::No;
}

/// Mana-cost shape properties: `CostsHybridMana` (a hybrid or twobrid symbol), `CostsPhyrexianMana` (a Phyrexian
/// symbol) and `ManaCostPartialBlue` (at least one blue mana symbol, hybrid and Phyrexian ones included).
bool isManaCostShapeProp(const QString &prop)
{
    return prop == QLatin1String("CostsHybridMana") || prop == QLatin1String("CostsPhyrexianMana") ||
           prop == QLatin1String("ManaCostPartialBlue");
}

Match manaCostShapeMatch(const QString &prop, const CardFacts &card)
{
    if (!card.manaCostKnown) {
        return Match::Unknown;
    }
    const ManaCost cost = ManaCost::parse(card.manaCost);
    if (!cost.valid) {
        return Match::Unknown;
    }
    if (prop == QLatin1String("CostsHybridMana")) {
        return cost.count(ManaShard::Hybrid) + cost.count(ManaShard::TwoBrid) > 0 ? Match::Yes : Match::No;
    }
    if (prop == QLatin1String("CostsPhyrexianMana")) {
        return cost.count(ManaShard::Phyrexian) > 0 ? Match::Yes : Match::No;
    }
    for (const ManaShard &shard : cost.shards) {
        if (shard.colors.contains(QLatin1Char('U'))) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// `CastSa Spell.<prop>`: a property of the spell the card was cast as (`Card.CastSa Spell.Mayhem`). The cast record
/// keeps the same facts on the card, so the inner property is read as itself. Returns the inner property, or empty.
QString castSaSpellProp(const QString &prop)
{
    static const QString prefix = QStringLiteral("CastSa Spell.");
    return prop.startsWith(prefix) ? prop.mid(prefix.size()) : QString();
}

/// The alternative-cost kind a `CastSa Spell.<kind>` property names (`Mayhem`, `Warp`, ...), or empty. Only this form
/// names them: they are not card properties of their own.
QString altCostKindWord(const QString &prop)
{
    static const QSet<QString> words = {"Mayhem", "Warp", "Prowl", "Sneak", "Spectacle", "Madness", "Freerunning"};
    return words.contains(prop) ? prop : QString();
}

Match altCostKindMatch(const QString &word, const CardFacts &card)
{
    if (!card.altCostKindKnown) {
        return Match::Unknown;
    }
    return card.altCostKind == word ? Match::Yes : Match::No;
}

/// `ManaFromTreasure` / `ManaFromArtifact` / `ManaFromCreature[_N]`: at least N (default 1) mana spent to cast the card
/// came from that kind of permanent.
bool parseManaFromProp(const QString &prop, int &fact, int &atLeast)
{
    static const QRegularExpression form(QStringLiteral("^ManaFrom(Treasure|Artifact|Creature)(?:_(\\d+))?$"));
    const QRegularExpressionMatch m = form.match(prop);
    if (!m.hasMatch()) {
        return false;
    }
    const QString word = m.captured(1);
    fact = word == QLatin1String("Treasure") ? 0 : word == QLatin1String("Artifact") ? 1 : 2;
    atLeast = m.captured(2).isEmpty() ? 1 : m.captured(2).toInt();
    return atLeast > 0;
}

Match manaFromMatch(int fact, int atLeast, const CardFacts &card)
{
    if (!card.spentFromKnown) {
        return Match::Unknown;
    }
    if (card.spentFromLow[fact] >= atLeast) {
        return Match::Yes;
    }
    return card.spentFromHigh[fact] < atLeast ? Match::No : Match::Unknown;
}

} // namespace

bool namesTerm(const QString &valid, const QString &term)
{
    const QRegularExpression re(QStringLiteral("(^|[.+,])") + QRegularExpression::escape(term) +
                                QStringLiteral("(?![A-Za-z0-9_])"));
    return re.match(valid).hasMatch();
}

/// The permanent types (CR 110.4). Kindred is a card type but not one of these.
const QStringList &permanentTypeWords()
{
    static const QStringList words = {"Artifact", "Battle", "Creature", "Enchantment", "Land", "Planeswalker"};
    return words;
}

ValidSelector keywordQualitySelector(const QString &quality)
{
    const QString q = quality.trimmed();
    const bool colorWord = isWubrgName(q) || q == QLatin1String("Colorless") || q == QLatin1String("MonoColor") ||
                           q == QLatin1String("MultiColor") ||
                           (q.startsWith(QLatin1String("non")) && isWubrgName(q.mid(3)));
    // A bare colour is a card property; without the `Card` base it would be read as a (nonexistent) card type.
    return ValidSelector::parse(colorWord ? QStringLiteral("Card.") + q : q);
}

bool keywordsHaveDevoid(const QStringList &keywords)
{
    for (const QString &k : keywords) {
        if (k.trimmed() == QLatin1String("Devoid")) {
            return true;
        }
    }
    return false;
}

bool faceColors(const QString &colorsLine, const QString &manaCost, QStringList &out)
{
    static const QList<QPair<QChar, QString>> order = {{QLatin1Char('W'), QStringLiteral("White")},
                                                       {QLatin1Char('U'), QStringLiteral("Blue")},
                                                       {QLatin1Char('B'), QStringLiteral("Black")},
                                                       {QLatin1Char('R'), QStringLiteral("Red")},
                                                       {QLatin1Char('G'), QStringLiteral("Green")}};
    out.clear();
    QSet<QChar> letters;
    if (!colorsLine.trimmed().isEmpty()) {
        for (const QString &word : colorsLine.toLower().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            for (const auto &[letter, name] : order) {
                if (word.trimmed() == name.toLower()) {
                    letters.insert(letter);
                }
            }
        }
    } else if (!manaCost.trimmed().isEmpty() && manaCost.trimmed() != QLatin1String("no cost")) {
        const ManaCost cost = ManaCost::parse(manaCost);
        if (!cost.valid) {
            return false;
        }
        for (const ManaShard &shard : cost.shards) {
            if (shard.kind != ManaShard::Colorless) {
                for (const QChar letter : shard.colors) {
                    letters.insert(letter);
                }
            }
        }
    }
    for (const auto &[letter, name] : order) {
        if (letters.contains(letter)) {
            out.append(name);
        }
    }
    return true;
}

ValidSelector::PlayerWord ValidSelector::parsePlayerWord(const QString &text)
{
    const PlayerTerm term = parsePlayerTerm(text);
    if (term.moreLandsThanYou || term.mostPermanents) {
        return PlayerWord::None; // the callers of the plain word can't judge the property
    }
    switch (term.base) {
        case PlayerTerm::Base::You:
            return PlayerWord::You;
        case PlayerTerm::Base::Player:
            return PlayerWord::Player;
        case PlayerTerm::Base::Opponent:
            return PlayerWord::Opponent;
        case PlayerTerm::Base::None:
            break;
    }
    return PlayerWord::None;
}

ValidSelector::PlayerTerm ValidSelector::parsePlayerTerm(const QString &text)
{
    PlayerTerm term;
    QStringList words = text.trimmed().split(QLatin1Char('+'));
    QString base = words.takeFirst().trimmed();
    // `Opponent.withMoreLandsThanYou` writes the property after a dot. `Player.Opponent` has a dot of its own, so only
    // a known property is split off.
    const int lastDot = base.lastIndexOf(QLatin1Char('.'));
    if (lastDot > 0) {
        const QString property = base.mid(lastDot + 1);
        if (property == QLatin1String("withMoreLandsThanYou") || property == QLatin1String("withMostPermanentInPlay")) {
            words.prepend(property);
            base = base.left(lastDot);
        }
    }
    if (base == QLatin1String("You") || base == QLatin1String("Player.You")) {
        term.base = PlayerTerm::Base::You;
    } else if (base == QLatin1String("Player")) {
        term.base = PlayerTerm::Base::Player;
    } else if (base == QLatin1String("Opponent") || base == QLatin1String("Player.Opponent") ||
               base == QLatin1String("Player.Other")) {
        term.base = PlayerTerm::Base::Opponent;
    }
    for (const QString &raw : words) {
        const QString prop = raw.trimmed();
        if (prop == QLatin1String("withMoreLandsThanYou")) {
            term.moreLandsThanYou = true;
        } else if (prop == QLatin1String("withMostPermanentInPlay")) {
            term.mostPermanents = true;
        } else if (!prop.isEmpty()) {
            term.base = PlayerTerm::Base::None; // a property this reader does not know: never guess
        }
    }
    return term;
}

/// `<reference>Ctrl` / `<reference>Own` are Forge's shorthands for `ControlledBy <reference>` /
/// `OwnedBy <reference>`. Forge matches the reference word by prefix and reads only the Ctrl/Own suffix, so a
/// script's `EnchantedPlayerCtr` still means the Ctrl form. A few reference words are spelled differently as a
/// property than as a player spec.
QString expandPlayerRefProp(const QString &prop)
{
    const bool negated = prop.startsWith(QLatin1Char('!'));
    const QString body = negated ? prop.mid(1) : prop;
    QString head;
    QString field;
    if (body.endsWith(QLatin1String("Ctrl"))) {
        head = QStringLiteral("ControlledBy ");
        field = body.chopped(4);
    } else if (body.endsWith(QLatin1String("Ctr"))) {
        head = QStringLiteral("ControlledBy ");
        field = body.chopped(3);
    } else if (body.endsWith(QLatin1String("Own"))) {
        head = QStringLiteral("OwnedBy ");
        field = body.chopped(3);
    } else {
        return prop;
    }
    // Only the reference words these shorthands are written for: `YouCtrl` and the other plain properties keep
    // their own meaning.
    static const QSet<QString> references = {QStringLiteral("EnchantedPlayer"),
                                             QStringLiteral("EnchantedController"),
                                             QStringLiteral("RememberedPlayer"),
                                             QStringLiteral("TargetedPlayer"),
                                             QStringLiteral("ActivePlayer"),
                                             QStringLiteral("DefendingPlayer"),
                                             QStringLiteral("ChosenPlayer"),
                                             QStringLiteral("TriggeredPlayer"),
                                             QStringLiteral("TriggeredTarget"),
                                             QStringLiteral("TriggeredDefendingPlayer"),
                                             QStringLiteral("TriggeredCardController"),
                                             QStringLiteral("TriggeredTargetController"),
                                             QStringLiteral("TriggeredSourceSAController"),
                                             QStringLiteral("Remembered")};
    if (!references.contains(field)) {
        return prop;
    }
    static const QMap<QString, QString> aliases = {
        {QStringLiteral("DefendingPlayer"), QStringLiteral("TriggeredDefendingPlayer")},
        // Forge reads RememberedPlayer as the source's remembered players, the form `Remembered` names.
        {QStringLiteral("RememberedPlayer"), QStringLiteral("Remembered")},
    };
    return (negated ? QStringLiteral("!") : QString()) + head + aliases.value(field, field);
}

/// The player spec of a `ControlledBy` property, reading Forge's alternate spellings as the form
/// the facts know. Unsupported stays Unsupported.
PlayerSpec controllerSpec(const QString &text)
{
    const QString who = text.trimmed();
    // The controller of the parent target is the same player `ParentTarget` reads.
    static const QMap<QString, QString> aliases = {
        {QStringLiteral("ParentTargetedController"), QStringLiteral("ParentTarget")},
        // A reflexive trigger's carried players are the remembered ones (`RememberObjects$ TriggeredPlayer`).
        {QStringLiteral("DelayTriggerRemembered"), QStringLiteral("Remembered")}};
    const PlayerSpec spec = PlayerSpec::parse(aliases.value(who, who));
    if (spec.kind != PlayerSpec::Kind::Unsupported) {
        return spec;
    }
    // `Player.<property>` is the bare property with the every-player base; some properties are only written bare.
    if (who.startsWith(QLatin1String("Player."))) {
        return PlayerSpec::parse(who.mid(7));
    }
    return spec;
}

/// The player spec of an `OwnedBy` property, reading `Player.<property>` as the bare property.
PlayerSpec ownerSpec(const QString &text)
{
    const QString who = text.trimmed();
    const PlayerSpec spec = PlayerSpec::parse(who);
    if (spec.kind == PlayerSpec::Kind::Unsupported && who.startsWith(QLatin1String("Player."))) {
        return PlayerSpec::parse(who.mid(7));
    }
    return spec;
}

/// Whether @p spec carries a qualifier the id-reading helpers below would drop: a `Spawner>` prefix (the kind is the
/// inner Triggered* kind, which reads the trigger's own ids, not its spawner's) or a property form's base and
/// negation (`Opponent.Chosen`, `Opponent.!IsRemembered`). Such a form is refused rather than read as the plain kind.
bool hasDroppedQualifier(const PlayerSpec &spec, bool spawnerOk)
{
    if (spec.negated || spec.base != PlayerSpec::Kind::Each) {
        return true;
    }
    if (!spec.form.startsWith(QLatin1String("Spawner>"))) {
        return false;
    }
    if (!spawnerOk) {
        return true;
    }
    // Only these have spawner facts (spawnerTargetKnown, spawnerDefenderKnown, spawnerPlayerKnown).
    return spec.kind != PlayerSpec::Kind::TriggeredTarget && spec.kind != PlayerSpec::Kind::TriggeredDefendingPlayer &&
           spec.kind != PlayerSpec::Kind::TriggeredPlayer;
}

/// Whether @p spec names players a `ControlledBy` property can resolve from the card facts.
bool namesController(const PlayerSpec &spec)
{
    if (spec.kind == PlayerSpec::Kind::IsCorrupted) {
        return true; // controllerMatch keeps the form's base, so `Opponent.IsCorrupted` is not dropped
    }
    if (hasDroppedQualifier(spec, true)) {
        return false;
    }
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::Each:
        case PlayerSpec::Kind::Opponents:
        case PlayerSpec::Kind::SourceController:
        case PlayerSpec::Kind::ChosenPlayer:
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TargetedController:
        case PlayerSpec::Kind::TargetedOrController:
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        case PlayerSpec::Kind::TriggeredAttackerController:
        case PlayerSpec::Kind::RememberedController:
        case PlayerSpec::Kind::TriggeredCardController:
        case PlayerSpec::Kind::TriggeredTargetController:
        case PlayerSpec::Kind::TriggeredSourceController:
        case PlayerSpec::Kind::RememberedPlayers:
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::ActivePlayer:
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::EnchantedController:
        case PlayerSpec::Kind::IsCorrupted:
        case PlayerSpec::Kind::NextOpponentToYourLeft:
        case PlayerSpec::Kind::ChoosingPlayer:
            return true;
        default:
            return spec.form == QLatin1String("ParentTarget");
    }
}

/// Whether @p spec names players an `EnteredUnder` property can resolve from the card facts.
bool namesEnteredUnder(const PlayerSpec &spec)
{
    if (hasDroppedQualifier(spec, false)) {
        return false;
    }
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::Each:
        case PlayerSpec::Kind::Opponents:
        case PlayerSpec::Kind::ChosenPlayer:
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        case PlayerSpec::Kind::RememberedPlayers:
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::EnchantedPlayer:
        case PlayerSpec::Kind::EnchantedController:
            return true;
        default:
            return spec.form == QLatin1String("ParentTarget");
    }
}

/// `OwnedBy <player spec>` / `!OwnedBy <player spec>`: the card's owner is one of the players the spec
/// names. @p who is the spec text and @p negated is true for the `!` form. Only the forms the facts can answer are
/// accepted; anything else stays unsupported so the ability stays manual.
bool parseOwnedByProp(const QString &prop, QString &who, bool &negated)
{
    static const QString name = QStringLiteral("OwnedBy");
    QString rest = prop;
    negated = rest.startsWith(QLatin1Char('!'));
    if (negated) {
        rest = rest.mid(1);
    }
    if (!rest.startsWith(name) || rest.size() <= name.size() || rest[name.size()] != QLatin1Char(' ')) {
        return false;
    }
    who = rest.mid(name.size()).trimmed();
    if (who.isEmpty()) {
        return false;
    }
    PlayerSpec spec = ownerSpec(who);
    if (hasDroppedQualifier(spec, true)) {
        return false;
    }
    return spec.namesOwner() || spec.kind == PlayerSpec::Kind::TargetedController ||
           spec.kind == PlayerSpec::Kind::RememberedPlayer || spec.kind == PlayerSpec::Kind::RememberedPlayers ||
           spec.kind == PlayerSpec::Kind::EnchantedPlayer || spec.kind == PlayerSpec::Kind::EnchantedController;
}

/// `Player.wasDealtCombatDamageThisTurnBy <selector> GE<n>`: the controller was dealt combat damage this turn by at
/// least n distinct sources matching the selector (Admiral Beckett Brass). False for any other text.
/// Only the text is read here: the selector is not parsed, so the caller decides whether to validate it.
bool splitDamagedController(const QString &who, QString &selector, int &count)
{
    static const QRegularExpression form{
        QStringLiteral("^(?:Player\\.)?wasDealtCombatDamageThisTurnBy (.+) GE(\\d+)$")};
    const auto m = form.match(who.trimmed());
    if (!m.hasMatch()) {
        return false;
    }
    selector = m.captured(1).trimmed();
    count = m.captured(2).toInt();
    return !selector.isEmpty();
}

/// splitDamagedController plus a check that the selector parses. @p pre supplies the selector compiled when the outer
/// selector was parsed, so matching a card does not parse it again.
bool parseDamagedController(const QString &who,
                            QString &selector,
                            int &count,
                            const QList<PrecompiledNested> *pre = nullptr)
{
    return splitDamagedController(who, selector, count) && nestedSelector(pre, selector)->isSupported();
}

/// `ControlledBy <player spec>` / `!ControlledBy <player spec>`: the card's controller is one of
/// the players the spec names. @p who is the spec text and @p negated is true for the `!` form.
bool splitControlledByProp(const QString &prop, QString &who, bool &negated)
{
    static const QString name = QStringLiteral("ControlledBy");
    QString rest = prop;
    negated = rest.startsWith(QLatin1Char('!'));
    if (negated) {
        rest = rest.mid(1);
    }
    if (!rest.startsWith(name) || rest.size() <= name.size() || rest[name.size()] != QLatin1Char(' ')) {
        return false;
    }
    who = rest.mid(name.size()).trimmed();
    return !who.isEmpty();
}

/// splitControlledByProp plus a check that the spec is one the matcher reads. @p pre is as for parseDamagedController.
bool parseControlledByProp(const QString &prop,
                           QString &who,
                           bool &negated,
                           const QList<PrecompiledNested> *pre = nullptr)
{
    if (!splitControlledByProp(prop, who, negated)) {
        return false;
    }
    QString damagedBy;
    int damagedCount = 0;
    return namesController(controllerSpec(who)) || parseDamagedController(who, damagedBy, damagedCount, pre) ||
           who == QLatin1String("Player.wasDealtCombatDamageThisTurnBySource");
}

/// `EnteredUnder <player spec>` / `!EnteredUnder <player spec>`: the card entered its current zone
/// under one of the players the spec names.
bool parseEnteredUnderProp(const QString &prop, QString &who, bool &negated)
{
    static const QString name = QStringLiteral("EnteredUnder");
    QString rest = prop;
    negated = rest.startsWith(QLatin1Char('!'));
    if (negated) {
        rest = rest.mid(1);
    }
    if (!rest.startsWith(name) || rest.size() <= name.size() || rest[name.size()] != QLatin1Char(' ')) {
        return false;
    }
    who = rest.mid(name.size()).trimmed();
    return !who.isEmpty() && namesEnteredUnder(PlayerSpec::parse(who));
}

/// The one player @p spec names from the ids the facts carry, or -1 when they don't name it.
int singlePlayerId(const PlayerSpec &spec, const CardFacts &facts)
{
    switch (spec.kind) {
        case PlayerSpec::Kind::ChosenPlayer:
            return facts.ownedBy.chosen;
        case PlayerSpec::Kind::TargetedPlayer:
            return facts.ownedBy.targeted;
        case PlayerSpec::Kind::TriggeredPlayer:
            return facts.ownedBy.triggered;
        case PlayerSpec::Kind::TriggeredTarget:
            return facts.ownedBy.triggeredTarget;
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            return facts.ownedBy.triggeredDefender;
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::RememberedPlayers:
            return facts.rememberedPlayerIds.size() == 1 ? facts.rememberedPlayerIds.first() : -1;
        case PlayerSpec::Kind::EnchantedPlayer:
            return facts.sourceEnchantedPlayerId;
        case PlayerSpec::Kind::EnchantedController:
            return facts.sourceHostControllerId;
        case PlayerSpec::Kind::TriggeredCardController:
            return facts.triggeredCardControllerId;
        case PlayerSpec::Kind::TriggeredTargetController:
            return facts.triggeredTargetControllerId;
        case PlayerSpec::Kind::TriggeredSourceController:
            return facts.triggeredSourceControllerId;
        default:
            return spec.form == QLatin1String("ParentTarget") ? facts.ownedBy.parentTarget : -1;
    }
}

/// Whether the card's controller is one of the players @p spec names.
Match controllerMatch(const PlayerSpec &spec, const CardFacts &facts)
{
    auto known = [](bool isKnown, bool holds) { return !isKnown ? Match::Unknown : holds ? Match::Yes : Match::No; };
    auto byId = [&facts](int id) {
        if (id < 0 || facts.controllerId < 0) {
            return Match::Unknown;
        }
        return facts.controllerId == id ? Match::Yes : Match::No;
    };
    const bool spawner = spec.form.startsWith(QLatin1String("Spawner>"));
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
            return facts.youControl ? Match::Yes : Match::No;
        case PlayerSpec::Kind::Opponents:
            return facts.youControl ? Match::No : Match::Yes;
        case PlayerSpec::Kind::Each:
            return (facts.youControl || facts.controllerId >= 0) ? Match::Yes : Match::Unknown;
        case PlayerSpec::Kind::SourceController:
            // `CardController`: the controller of the card the count is on, which the facts carry as
            // sourceControllerId.
            return byId(facts.sourceControllerId);
        case PlayerSpec::Kind::ChosenPlayer:
            return known(facts.chosenPlayerKnown, facts.controlledByChosenPlayer);
        case PlayerSpec::Kind::TargetedPlayer:
            return known(facts.targetPlayerKnown, facts.controlledByTarget);
        case PlayerSpec::Kind::TargetedController:
            return known(facts.targetedControllerKnown, facts.controlledByTargetedController);
        case PlayerSpec::Kind::TargetedOrController:
            return known(facts.targetedOrControllerKnown, facts.controlledByTargetedOrController);
        case PlayerSpec::Kind::TriggeredPlayer:
            return spawner ? known(facts.spawnerPlayerKnown, facts.controlledBySpawnerPlayer)
                           : known(facts.triggeredPlayerKnown, facts.controlledByTriggeredPlayer);
        case PlayerSpec::Kind::TriggeredTarget:
            return spawner ? known(facts.spawnerTargetKnown, facts.controlledBySpawnerTarget)
                           : known(facts.triggeredTargetKnown, facts.controlledByTriggeredTarget);
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            if (spawner) {
                return known(facts.spawnerDefenderKnown, facts.controlledBySpawnerDefender);
            }
            // The trigger's attacked player and a combat restriction's defending player are the same player.
            return facts.triggeredDefenderKnown ? known(true, facts.controlledByTriggeredDefender)
                                                : known(facts.defenderKnown, facts.defenderCtrl);
        case PlayerSpec::Kind::TriggeredAttackerController:
            return known(facts.triggeredAttackerKnown, facts.controlledByTriggeredAttacker);
        case PlayerSpec::Kind::RememberedController:
            return known(facts.rememberedControllerKnown, facts.controlledByRememberedController);
        case PlayerSpec::Kind::NextOpponentToYourLeft:
            return byId(facts.nextOpponentLeftId);
        case PlayerSpec::Kind::ChoosingPlayer:
            return byId(facts.choosingPlayerId);
        case PlayerSpec::Kind::TriggeredCardController:
            return byId(facts.triggeredCardControllerId);
        case PlayerSpec::Kind::TriggeredTargetController:
            return byId(facts.triggeredTargetControllerId);
        case PlayerSpec::Kind::TriggeredSourceController:
            return byId(facts.triggeredSourceControllerId);
        case PlayerSpec::Kind::RememberedPlayers:
        case PlayerSpec::Kind::RememberedPlayer:
            return known(facts.rememberedPlayerKnown, facts.controlledByRememberedPlayer);
        case PlayerSpec::Kind::ActivePlayer:
            return known(facts.activePlayerKnown, facts.controlledByActivePlayer);
        case PlayerSpec::Kind::EnchantedPlayer:
            if (!facts.sourceKnown) {
                return Match::Unknown;
            }
            return facts.sourceEnchantedPlayerId < 0 ? Match::No : byId(facts.sourceEnchantedPlayerId);
        case PlayerSpec::Kind::EnchantedController:
            if (!facts.sourceKnown) {
                return Match::Unknown;
            }
            return facts.sourceHostControllerId < 0 ? Match::No : byId(facts.sourceHostControllerId);
        case PlayerSpec::Kind::IsCorrupted:
            // The base is kept: `Opponent.IsCorrupted` excludes the resolving player's own permanents.
            if (spec.base == PlayerSpec::Kind::Opponents && facts.youControl) {
                return Match::No;
            }
            if (spec.base == PlayerSpec::Kind::You && !facts.youControl) {
                return Match::No;
            }
            if (!facts.controllerIsCorruptedKnown) {
                return Match::Unknown;
            }
            return facts.controllerIsCorrupted ? Match::Yes : Match::No;
        default:
            return spec.form == QLatin1String("ParentTarget")
                       ? known(facts.parentTargetKnown, facts.controlledByParentTarget)
                       : Match::Unknown;
    }
}

/// Whether the card's owner is one of the players @p spec names, extended with the references the
/// shorthand properties (`RememberedPlayerOwn`, `EnchantedPlayerOwn`) read.
Match ownedByMatch(const PlayerSpec &spec, const CardFacts &facts)
{
    auto single = [&facts](int id) {
        return (!facts.ownerKnown || facts.ownerId < 0 || id < 0) ? Match::Unknown
               : facts.ownerId == id                              ? Match::Yes
                                                                  : Match::No;
    };
    // `Spawner>...`: the players of the trigger that spawned this reflexive one, never the trigger's own.
    if (spec.form.startsWith(QLatin1String("Spawner>"))) {
        switch (spec.kind) {
            case PlayerSpec::Kind::TriggeredTarget:
                return single(facts.ownedBy.spawnerTarget);
            case PlayerSpec::Kind::TriggeredDefendingPlayer:
                return single(facts.ownedBy.spawnerDefender);
            case PlayerSpec::Kind::TriggeredPlayer:
                return single(facts.ownedBy.spawnerPlayer);
            default:
                return Match::Unknown;
        }
    }
    switch (spec.kind) {
        case PlayerSpec::Kind::EnchantedPlayer:
            return single(facts.sourceEnchantedPlayerId);
        case PlayerSpec::Kind::EnchantedController:
            // The owner of the card is the controller of the permanent the source is attached to.
            return single(facts.sourceHostControllerId);
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::RememberedPlayers:
            if (!facts.ownerKnown || facts.ownerId < 0 || facts.rememberedPlayerIds.isEmpty()) {
                return Match::Unknown;
            }
            return facts.rememberedPlayerIds.contains(facts.ownerId) ? Match::Yes : Match::No;
        case PlayerSpec::Kind::TargetedPlayer:
            // The older callers set only the boolean pair; the generic id is preferred where it was resolved.
            if (facts.ownedBy.targeted >= 0) {
                return spec.matchesOwner(facts);
            }
            return !facts.ownedByTargetKnown ? Match::Unknown : facts.ownedByTarget ? Match::Yes : Match::No;
        default:
            return spec.matchesOwner(facts);
    }
}

/// Whether the card entered its current zone under one of the players @p spec names.
Match enteredUnderMatch(const PlayerSpec &spec, const CardFacts &facts)
{
    auto byId = [&facts](int id) {
        if (id < 0 || facts.enteredUnderId < 0) {
            return Match::Unknown;
        }
        return facts.enteredUnderId == id ? Match::Yes : Match::No;
    };
    // The player the facts speak for: the source's controller, or the viewer of a history count.
    const int youId = facts.sourceControllerId >= 0
                          ? facts.sourceControllerId
                          : (facts.youControl && facts.controllerId >= 0 ? facts.controllerId : -1);
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
            return youId < 0 ? Match::Unknown : byId(youId);
        case PlayerSpec::Kind::Opponents:
            if (youId < 0 || facts.enteredUnderId < 0) {
                return Match::Unknown;
            }
            return facts.enteredUnderId == youId ? Match::No : Match::Yes;
        case PlayerSpec::Kind::Each:
            return facts.enteredUnderId < 0 ? Match::Unknown : Match::Yes;
        default:
            return byId(singlePlayerId(spec, facts));
    }
}

/// `attackedThisCombat <op><n>`: the number of creatures declared as attackers in this combat compared
/// with @p number. The operand must be a literal; an X/SVar operand does not match and stays refused.
bool parseAttackedThisCombatCount(const QString &prop, QString &op, int &number)
{
    static const QRegularExpression re(QStringLiteral("^attackedThisCombat (GE|GT|EQ|NE|LE|LT)(\\d+)$"));
    const QRegularExpressionMatch match = re.match(prop);
    if (!match.hasMatch()) {
        return false;
    }
    op = match.captured(1);
    number = match.captured(2).toInt();
    return true;
}

/// `attacking <player spec>` / `!attacking <player spec>`: the attacker is attacking a player the spec
/// names. @p who is the spec text and @p negated is true for the `!` form. The plain `attacking` property is not this
/// shape and is left to the caller.
bool parseAttackingPlayerProp(const QString &prop, QString &who, bool &negated)
{
    static const QString name = QStringLiteral("attacking");
    QString rest = prop;
    negated = rest.startsWith(QLatin1Char('!'));
    if (negated) {
        rest = rest.mid(1);
    }
    if (!rest.startsWith(name) || rest.size() <= name.size() || rest[name.size()] != QLatin1Char(' ')) {
        return false;
    }
    who = rest.mid(name.size()).trimmed();
    return !who.isEmpty();
}

/// The player forms `attacking <spec>` answers from the facts: the players OwnedBy knows, plus the
/// attack's own defender. A form the facts cannot name would answer Unknown forever, so parse() refuses it instead.
bool answersAttacking(const PlayerSpec &spec)
{
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::Each:
        case PlayerSpec::Kind::Opponents:
        case PlayerSpec::Kind::ChosenPlayer:
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TriggeredPlayer:
        case PlayerSpec::Kind::TriggeredTarget:
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        // The source's enchanted player is the one a Curse is attached to, known wherever the
        // facts were built with the source.
        case PlayerSpec::Kind::EnchantedPlayer:
            return true;
        default:
            // ParentTarget is read as the chain's targeted player.
            return spec.form == QLatin1String("ParentTarget");
    }
}

/// `blockingValid <selector>` / `blockedValidThisTurn <selector>` / `blockedByValidThisTurn
/// <selector>`: the creature blocks, or is blocked by, a card matching the nested selector. @p nested is the
/// selector text; empty when @p prop is not this shape.
bool parseCombatValidProp(const QString &prop, QString &nested)
{
    for (const char *head : {"blockingValid", "blockedValidThisTurn", "blockedByValidThisTurn"}) {
        const QString name = QLatin1String(head);
        if (prop.startsWith(name) && prop.size() > name.size() && prop[name.size()] == QLatin1Char(' ')) {
            nested = prop.mid(name.size()).trimmed();
            return !nested.isEmpty();
        }
    }
    return false;
}

bool ValidSelector::PlayerTerm::allows(bool isController) const
{
    switch (base) {
        case Base::Player:
            return true;
        case Base::You:
            return isController;
        case Base::Opponent:
            return !isController;
        case Base::None:
            break;
    }
    return false;
}

Match ValidSelector::PlayerTerm::moreLands(std::optional<bool> hasMoreLands) const
{
    if (!moreLandsThanYou) {
        return Match::Yes;
    }
    if (!hasMoreLands) {
        return Match::Unknown;
    }
    return *hasMoreLands ? Match::Yes : Match::No;
}

Match ValidSelector::PlayerTerm::mostPermanentsMatch(std::optional<bool> hasMost) const
{
    if (!mostPermanents) {
        return Match::Yes;
    }
    if (!hasMost) {
        return Match::Unknown;
    }
    return *hasMost ? Match::Yes : Match::No;
}

namespace
{
/// Whether the script variable @p name is a readable amount. A variable whose own text compares with itself
/// (`X:Targeted$Valid Creature.powerLEX`) comes back here while it is being read: that one is not readable.
bool variableReads(const QString &name, const QMap<QString, QString> &svars)
{
    thread_local QStringList reading;
    if (reading.contains(name)) {
        return false;
    }
    reading.append(name);
    struct Pop
    {
        QStringList &list;
        ~Pop()
        {
            list.removeLast();
        }
    } pop{reading};
    return CountExpr::parseAmount(name, svars).isSupported();
}
} // namespace

ValidSelector ValidSelector::parseWithSVars(const QString &text,
                                            const QMap<QString, QString> *svars,
                                            bool allowCombatRefs,
                                            bool allowAttackingRefs,
                                            bool allowTargetRefs)
{
    ValidSelector selector = parse(text, {.allowX = true,
                                          .allowY = true,
                                          .allowCombatRefs = allowCombatRefs,
                                          .allowNamedVar = true,
                                          .allowAttackingRefs = allowAttackingRefs,
                                          .allowTargetRefs = allowTargetRefs});
    // A built-in `Count$` value (`Count$ChosenNumber`) is read from the board or the event, not from a card SVar.
    if (selector.unsupported.isEmpty() && selector.usesX() && !builtinCountVar(selector.xVar) &&
        (!svars || !svars->contains(selector.xVar) || !variableReads(selector.xVar, *svars))) {
        // Name the stat tests themselves (`cmcLEX`), as without X; a selector with no named reason keeps its text.
        selector = parse(text, {.allowCombatRefs = allowCombatRefs,
                                .allowAttackingRefs = allowAttackingRefs,
                                .allowTargetRefs = allowTargetRefs});
        if (selector.unsupported.isEmpty()) {
            selector.unsupported.append(text);
        }
    }
    return selector;
}

QStringList ValidSelector::unsupportedWithSVars(const QString &text,
                                                const QMap<QString, QString> *svars,
                                                bool allowCombatRefs,
                                                bool allowAttackingRefs,
                                                bool allowTargetRefs)
{
    return parseWithSVars(text, svars, allowCombatRefs, allowAttackingRefs, allowTargetRefs).unsupported;
}

/// `TopGraveyard<N>` (`TopGraveyard2`): one of the top N cards of its graveyard. True when @p prop is that shape.
bool parseTopGraveyardDepthProp(const QString &prop, int &depth)
{
    static const QLatin1String prefix("TopGraveyard");
    if (!prop.startsWith(prefix) || prop.size() == prefix.size() || prop.size() > prefix.size() + 3) {
        return false;
    }
    bool ok = false;
    depth = prop.mid(prefix.size()).toInt(&ok);
    return ok && depth >= 1 && prop.at(prefix.size()) != QLatin1Char('+') && prop.at(prefix.size()) != QLatin1Char('-');
}

/// Forge fuses a card type onto a zone-edge word (`Card.BottomLibrary_Creature`, the bottom card of a
/// library if it is a creature; `TopLibrary_Creature`, the top card). True when @p prop is that shape and the suffix
/// names a type or subtype.
bool parseEdgeTypeProp(const QString &prop, QString &zone, QString &type)
{
    for (const char *edge : {"TopLibrary", "TopGraveyard", "BottomLibrary", "BottomGraveyard"}) {
        const QString prefix = QLatin1String(edge) + QLatin1Char('_');
        if (prop.startsWith(prefix)) {
            zone = QLatin1String(edge);
            type = prop.mid(prefix.size());
            return typeProps().contains(type) || subtypeProps().contains(type);
        }
    }
    return false;
}

/// `countersReceivedThisTurn_<cmp><n>_<kind>_<who>`, Forge's "you've put <n> or more
/// counters of <kind> on it this turn" (`Any` matches every kind). Only the `You` putter is read: the player the
/// facts speak for.
bool parseCountersReceivedProp(const QString &prop, QString &op, int &number, QString &kind)
{
    static const QString prefix = QStringLiteral("countersReceivedThisTurn_");
    if (!prop.startsWith(prefix)) {
        return false;
    }
    const QString rest = prop.mid(prefix.size());
    const int first = rest.indexOf(QLatin1Char('_'));
    const int last = rest.lastIndexOf(QLatin1Char('_'));
    if (first <= 0 || last <= first || rest.mid(last + 1) != QLatin1String("You")) {
        return false;
    }
    static const QRegularExpression amount(QStringLiteral("^(GE|GT|EQ|NE|LE|LT)(\\d+)$"));
    const QRegularExpressionMatch m = amount.match(rest.left(first));
    kind = rest.mid(first + 1, last - first - 1);
    if (!m.hasMatch() || kind.isEmpty()) {
        return false;
    }
    op = m.captured(1);
    number = m.captured(2).toInt();
    return true;
}

/// Compares the counters @p card received this turn from the player the facts speak for with
/// @p number. Unknown where the history was not read (or was truncated), never a wrong No.
Match matchCountersReceived(const CardFacts &card, const QString &op, int number, const QString &kind)
{
    if (!card.countersReceivedThisTurnKnown) {
        return Match::Unknown;
    }
    // The player the facts speak for: the source's controller, or the controller of a card judged YouCtrl.
    const int youId = card.sourceControllerId >= 0
                          ? card.sourceControllerId
                          : (card.youControl && card.controllerId >= 0 ? card.controllerId : -1);
    if (youId < 0) {
        return Match::Unknown;
    }
    int total = 0;
    for (const CardFacts::CountersReceived &entry : card.countersReceivedThisTurn) {
        if (entry.putterId != youId ||
            (kind != QLatin1String("Any") && entry.kind.compare(kind, Qt::CaseInsensitive) != 0)) {
            continue;
        }
        total += entry.amount;
    }
    const bool holds = op == QLatin1String("GE")   ? total >= number
                       : op == QLatin1String("GT") ? total > number
                       : op == QLatin1String("EQ") ? total == number
                       : op == QLatin1String("NE") ? total != number
                       : op == QLatin1String("LE") ? total <= number
                                                   : total < number;
    return holds ? Match::Yes : Match::No;
}

// Defined below with the other set-relative readers; parse() checks it while validating properties.
bool parseMostProminentColorProp(const QString &prop, QString &color);
bool parseMostProminentCreatureTypeProp(const QString &prop, QString &type);

namespace
{
/// Parse, once, every selector a property of @p props holds, under the same text matchProp would parse, including
/// under the generic `!` negation (matchProp strips the `!` and reads the rest). Matching a card then looks these
/// up instead of parsing them; only a selector that is not held on a term is parsed at match time.
QList<QList<PrecompiledNested>>
compileNestedProps(const QStringList &props,
                   QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    QList<QList<PrecompiledNested>> out;
    out.reserve(props.size());
    const auto add = [nestedCache](QList<PrecompiledNested> &list, const QString &text) {
        for (const PrecompiledNested &n : std::as_const(list)) {
            if (n.text == text) {
                return;
            }
        }
        if (nestedCache) {
            if (const auto it = nestedCache->constFind(text); it != nestedCache->constEnd()) {
                list.append({text, *it});
                return;
            }
        }
        const auto parsed = std::make_shared<const ValidSelector>(ValidSelector::parse(text));
        if (nestedCache) {
            nestedCache->insert(text, parsed);
        }
        list.append({text, parsed});
    };
    for (const QString &raw : props) {
        QList<PrecompiledNested> list;
        QString prop = expandPlayerRefProp(raw);
        for (;;) {
            QString nested;
            QString keyword;
            QString who;
            bool negated = false;
            QString damagedSel;
            int count = 0;
            SharesKind sharesKind = SharesKind::None;
            QString sharesRef;
            if (parseIsTargetingProp(prop, nested)) {
                add(list, isTargetingNestedText(nested));
            }
            if (parseDamagedByProp(prop, nested)) {
                add(list, damagedByNested(nested));
            }
            if (parseAttachmentProp(prop, keyword, nested)) {
                add(list, nested);
            }
            if (splitControlledByProp(prop, who, negated) && splitDamagedController(who, damagedSel, count)) {
                add(list, damagedSel);
            }
            if (parseSharesProp(prop, sharesKind, sharesRef, nullptr, nestedCache) &&
                (sharesRef.startsWith(QLatin1String("Valid ")) || sharesRef.startsWith(QLatin1String("ValidExile ")))) {
                add(list, sharesRef.section(QLatin1Char(' '), 1));
            }
            if (QString partner; parseCombatValidProp(prop, partner) && !isDefinedReference(partner)) {
                add(list, partner);
            }
            if (prop.size() <= 1 || !prop.startsWith(QLatin1Char('!'))) {
                break;
            }
            prop = expandPlayerRefProp(prop.mid(1));
        }
        out.append(list);
    }
    return out;
}
} // namespace

QStringList ValidSelector::precompiledNestedTexts() const
{
    QStringList out;
    for (const Term &term : alternatives) {
        for (const QList<PrecompiledNested> &list : term.nested) {
            for (const PrecompiledNested &n : list) {
                out.append(n.text);
            }
        }
    }
    return out;
}

ValidSelector ValidSelector::withoutPrecompiledNested() const
{
    ValidSelector copy = *this;
    for (Term &term : copy.alternatives) {
        term.nested.clear();
    }
    return copy;
}

ValidSelector ValidSelector::parse(const QString &text, const ParseOptions &options)
{
    const auto [allowX, allowY, allowCombatRefs, allowNamedVar, allowStackAbilityBase, allowAttackingRefs,
                allowTargetRefs] = options;
    static const QSet<QString> props = {
        "YouCtrl", "YourTeamCtrl", "OppCtrl", "YouDontCtrl", "OwnerDoesntControl", "greatestPower",
        "greatestPowerControlledByYou", "greatestPowerControlledByTargeted", "greatestPowerControlledByRemembered",
        "greatestPowerControlledByCardController", "greatestPowerControlledByTriggeredPlayer", "leastPower",
        "leastPowerControlledByYou", "leastPowerControlledByTargeted", "leastPowerControlledByRemembered",
        "leastPowerControlledByCardController", "leastPowerControlledByTriggeredPlayer",
        "leastPowerControlledByTriggeredTarget", "leastPowerControlledByTriggeredDefendingPlayer", "greatestToughness",
        "greatestToughnessControlledByYou", "leastToughness", "leastToughnessControlledByYou",
        "leastToughnessControlledByOpponent", "leastToughnessControlledByTargeted",
        "leastToughnessControlledByRemembered", "leastToughnessControlledByCardController",
        "leastToughnessControlledByTriggeredPlayer", "leastToughnessControlledByTriggeredDefendingPlayer", "lowestCMC",
        "greatestCMC_Creature", "yardGreatestPower", "greatestRememberedCMC", "AllColors", "Other", "otherAbility",
        "Self", "EffectSource", "tapped", "untapped", "EquippedBy", "EnchantedBy", "AttachedBy", "FortifiedBy",
        "CanEnchantSource", "CanBeEnchantedBy", "CanEnchantEquippedBy", "EquippedByEnchanted", "EquippedByTargeted",
        "!EquippedBy", "!EnchantedBy", "!AttachedBy", "!FortifiedBy", "YouOwn", "YouDontOwn", "OppOwn", "StrictlySelf",
        "attacking", "attackingBattle", "attackedThisCombat", "blockedThisCombat", "blocking", "unblocked", "blocked",
        "DefenderCtrl", "nonToken", "copiedSpell", "nonCopiedSpell", "blockedOrBeenBlockedSinceYourLastUpkeep",
        "!token", "token", "kicked", "Kicked", "evoked", "extraCostRepeated", "blitzed", "dashed", "impended", "warped",
        "webSlinged", "wasCastFromHand", "wasCastFromYourHand", "wasCastFromYourHandByYou", "!wasCastFromYourHand",
        "wasCastFromExile", "wasCastFromGraveyard", "wasCast", "wasCastByYou", "wasCastFromYourGraveyard",
        "wasCastFromYourGraveyardByYou", "wasCastFromGraveyardByYou", "wasCastFromTheirHand", "wasCastFromYourLibrary",
        "wasCastFromCommand", "hasXCost", "IsCommander", "IsNotCommander", "ChosenType", "IsNotChosenType",
        "ChosenColor", "NamedCard", "Remembered", "IsRemembered", "IsTriggerRemembered", "TriggeredCards",
        "!IsRemembered", "ChosenCard", "ChosenCardStrict", "!ChosenCard", "nonChosenCard", "ChosenCtrl",
        "NotDefinedTriggeredCard", "NotDefinedTriggeredTarget", "NotDefinedTriggeredAttacker", "DrawnThisTurn",
        "ThisTurnEnteredYourHand", "suspended", "AdventureCard", "CrewedThisTurn", "inZoneBattlefield", "inZoneHand",
        "inZoneGraveyard", "inZoneExile", "inZoneLibrary", "IsImprinted", "!IsImprinted", "ExiledWithSource",
        "!ExiledWithSource", "ExiledByYou", "surveilledThisTurn",
        // The LKI and effect-source spellings name the same exile record.
        "ExiledWithSourceLKI", "!ExiledWithSourceLKI", "ExiledWithEffectSource", "!ExiledWithEffectSource",
        // The card is haunted by the selector's source.
        "HauntedBy", "!HauntedBy", "StrictlyOther", "inZoneStack", "hasABasicLandType", "hasANonBasicLandType",
        "Historic", "Outlaw", "nonOutlaw", "Permanent", "nonPermanent", "NotDefinedTargeted", "targetedBy", "modified",
        "!modified", "IsMonstrous", "Paired", "PairedWith", "Above", "DirectlyAbove"};
    // Card-state properties the server reads from the card's facts.
    static const QSet<QString> stateProps = {
        "MostProminentCreatureTypeInLibrary", "madness", "PromisedGift", "IsUnearthed", "ThisTurnCast",
        "SecondSpellCastThisTurn", "prowled", "sneaked", "spectacle", "activated", "wasDealtDamageThisTurn",
        "wasDealtNonCombatDamageThisTurn", "dealtDamageThisTurn", "dealtDamageToYouThisTurn",
        "dealtDamageToOppThisTurn", "dealtDamagetoAny", "dealtCombatDamagetoAny", "Damaged", "Party", "IsSaddled",
        "DoubleFaced", "NoAbilities", "IsRenowned", "Transformed", "milledThisTurn", "firstTurnControlled",
        "cameUnderControlSinceLastUpkeep", "CastSaSource", "CastSaSource$CardManaCost", "isDamaged", "!isDamaged",
        "IsRingbearer", "!IsRingbearer", "attackedThisTurn", "!attackedThisTurn", "attackedBattleThisTurn",
        "attackedLastTurn", "!attackedLastTurn", "turnedFaceUpThisTurn", "!turnedFaceUpThisTurn", "blockedThisTurn",
        "!blockedThisTurn", "attackingYou", "!attackingYou", "faceDown", "!faceDown", "faceUp", "!faceUp", "equipped",
        "Attached", "AttachedHere", "!equipped", "!Attached", "enchanted", "!enchanted", "HasCounters", "!HasCounters",
        "SaddledThisTurn", "IsSuspected", "harnessed", "tributeDeclined", "HasDevoured", "FullyUnlocked", "foretold",
        "prepared", "IsPrepared", "TopLibrary", "TopGraveyard", "TopGraveyardCreature", "BottomLibrary",
        "BottomGraveyard", "DiscardedThisTurn", "inRealZoneBattlefield", "inRealZoneGraveyard", "inRealZoneHand",
        "inRealZoneExile",
        // How the spell was cast, as the cast record keeps it.
        "Teamwork", "bargained", "escaped", "surged", "IsSolved",
        // The exert mark, read by Combat Celebrant's `IsPresent$ Creature.Self+notExertedThisTurn`.
        "exertedThisTurn", "notExertedThisTurn"};
    // Reuse nested selectors parsed while validating this selector so compileNestedProps does not parse them twice.
    QHash<QString, std::shared_ptr<const ValidSelector>> nestedCache;
    QHash<QString, std::shared_ptr<const ValidSelector>> nestedCacheX;
    const auto nestedSupported = [&nestedCache, &nestedCacheX](const QString &nestedText, bool withAllowX) {
        auto &cache = withAllowX ? nestedCacheX : nestedCache;
        if (const auto it = cache.constFind(nestedText); it != cache.constEnd()) {
            return *it && (*it)->isSupported();
        }
        const auto parsed = std::make_shared<const ValidSelector>(
            withAllowX ? ValidSelector::parse(nestedText, {.allowX = true}) : ValidSelector::parse(nestedText));
        cache.insert(nestedText, parsed);
        return parsed->isSupported();
    };
    ValidSelector selector;
    selector.source = text.trimmed();
    // `\,` is a comma inside a card name (`namedToothy\, Imaginary Friend`); it is kept as kEscapedComma until the
    // name is read, so it does not split the alternatives.
    QString unsplit = text.trimmed().replace(QStringLiteral("\\,"), QString(kEscapedComma));
    if (!protectSentenceKeywords(unsplit)) {
        selector.unsupported.append(selector.source);
    }
    for (const QString &alternative : unsplit.split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        Term term;
        // An attachment property with no base reads as `Card.<prop>`: it implies a card, and its nested selector
        // may itself contain dots (`EnchantedBy Aura.YouCtrl`), so it is taken whole before the base split.
        QString who;
        bool negated = false;
        QString attachKeyword;
        QString attachNested;
        const QString bare = part.startsWith(QLatin1Char('!')) ? part.mid(1) : part;
        const bool bareAttachment =
            !attachedToWord(bare).isEmpty() || parseAttachmentProp(bare, attachKeyword, attachNested) ||
            bare == QLatin1String("FortifiedBy") || bare == QLatin1String("CanEnchantSource") ||
            bare == QLatin1String("CanBeEnchantedBy") || bare == QLatin1String("CanEnchantEquippedBy") ||
            bare == QLatin1String("EquippedByEnchanted");
        // A bare player-reference property may itself carry a dot (`ControlledBy Player.TriggeredTarget`): read it
        // as Card.<property> before the base split.
        const bool barePlayerRef =
            !bareAttachment && (parseOwnedByProp(part, who, negated) || parseControlledByProp(part, who, negated) ||
                                parseEnteredUnderProp(part, who, negated));
        // A bare `named<card name>` names a card: its name may hold spaces (and dots), so it is one property of
        // `Card`, never a base of its own (`namedBonder's Ornament`).
        QString bareNamed;
        const bool bareNamedProp = !bareAttachment && !barePlayerRef && parseNamedProp(part, bareNamed);
        // A bare `attacking <player spec>` is one combat property of a card, but the spec has a dot of its own
        // (`attacking Player.EnchantedBy`), so it is taken whole before the base split like the properties above.
        QString attackingWho;
        bool attackingNegated = false;
        const bool bareCombatRefProp = (allowCombatRefs || allowAttackingRefs) && !bareAttachment && !barePlayerRef &&
                                       !bareNamedProp && parseAttackingPlayerProp(part, attackingWho, attackingNegated);
        QString bareKeyword;
        bool bareKeywordNegated = false;
        // A property with no base is a property of the card itself: `Valid$ withoutSuspend` is
        // `Card.withoutSuspend`. Only keyword tests are read this way; a bare type or player word keeps its meaning.
        const bool bareKeywordProp = !bareAttachment && !barePlayerRef && !bareNamedProp && !bareCombatRefProp &&
                                     parseKeywordProp(part, bareKeyword, bareKeywordNegated);
        const bool wholeProp = bareAttachment || barePlayerRef || bareNamedProp || bareCombatRefProp || bareKeywordProp;
        // A nested `Valid <selector>` reference carries dots of its own
        // (`!sharesCreatureTypeWith Valid Creature.YouCtrl`): only the text before it names the base.
        int validAt = part.indexOf(QLatin1String(" Valid "));
        if (validAt < 0) {
            validAt = part.indexOf(QLatin1String(" ValidExile "));
        }
        const QString beforeValid = validAt < 0 ? part : part.left(validAt);
        const int dot = wholeProp ? -1 : beforeValid.indexOf(QLatin1Char('.'));
        // Forge also writes a conjunction without a dot (`Artifact+Creature`, `Creature+YouCtrl`): the first word is
        // the base and the rest are properties of the same card.
        QStringList plusParts;
        if (!wholeProp && dot < 0 && part.contains(QLatin1Char('+'))) {
            plusParts = splitPropsKeepingValidRefs(part);
            if (plusParts.size() < 2) {
                plusParts.clear();
            }
        }
        term.base = wholeProp              ? QStringLiteral("Card")
                    : !plusParts.isEmpty() ? plusParts.first()
                    : dot < 0              ? part
                                           : part.left(dot);
        // An ability token on a stack, for a ValidStack-style caller.
        term.stackAbility = !bareAttachment && !barePlayerRef && allowStackAbilityBase &&
                            (term.base == QLatin1String("Ability") || term.base == QLatin1String("Activated") ||
                             term.base == QLatin1String("Triggered"));
        if (wholeProp) {
            // `OwnedBy <spec>` / `ControlledBy <spec>` / `EnteredUnder <spec>` / `named<name>` / `attacking <spec>`
            // or a bare keyword test with no base reads as `Card.<prop>`.
            term.props = {part};
        } else if (!plusParts.isEmpty()) {
            term.props = plusParts.mid(1);
        } else if (dot >= 0) {
            term.props = splitPropsKeepingValidRefs(part.mid(dot + 1));
        }
        // Forge's `<reference>.<attr>` words compare the candidate with the reference card:
        // `Remembered.sameName` is "shares a name with a remembered card", `Triggered.sameName` is "shares a name with
        // the trigger's card". Rewrite them to the shares-<attr> tests that name the reference; the base named the
        // reference, not the candidate, so it is dropped. Other properties stay on the candidate.
        // Tectonic Instability: `TriggeredCard.sharesControllerWith` is "controlled by the trigger card's controller".
        if (!term.stackAbility && term.base == QLatin1String("TriggeredCard") &&
            term.props.contains(QStringLiteral("sharesControllerWith"))) {
            QStringList props;
            for (const QString &prop : std::as_const(term.props)) {
                props.append(prop == QLatin1String("sharesControllerWith")
                                 ? QStringLiteral("ControlledBy TriggeredCardController")
                                 : prop);
            }
            term.base = QStringLiteral("Card");
            term.props = props;
        }
        if (!term.stackAbility &&
            (term.base == QLatin1String("Remembered") || term.base == QLatin1String("Triggered")) &&
            !term.props.isEmpty()) {
            const QString ref = term.base == QLatin1String("Remembered") ? QStringLiteral("Remembered")
                                                                         : QStringLiteral("TriggeredCard");
            QStringList props;
            bool rewritten = false;
            for (const QString &prop : std::as_const(term.props)) {
                if (prop == QLatin1String("sameName")) {
                    props.append(QStringLiteral("sharesNameWith ") + ref);
                    rewritten = true;
                } else if (prop == QLatin1String("SharesColorWith")) {
                    props.append(QStringLiteral("sharesColorWith ") + ref);
                    rewritten = true;
                } else if (term.base == QLatin1String("Triggered") &&
                           prop == QLatin1String("sharesPermanentTypeWith")) {
                    props.append(QStringLiteral("sharesPermanentTypeWith ") + ref);
                    rewritten = true;
                } else if (term.base == QLatin1String("Triggered") && prop == QLatin1String("Other")) {
                    // Under a Triggered base Forge's `Other` means "not the trigger's card".
                    props.append(QStringLiteral("NotDefinedTriggeredCard"));
                    rewritten = true;
                } else {
                    props.append(prop);
                }
            }
            if (rewritten) {
                term.base = QStringLiteral("Card");
                term.props = props;
            }
        }
        // `TargetedCard.sameName` / `Targeted.sameName` compare the candidate's name with the effect's target.
        if (!term.stackAbility &&
            (term.base == QLatin1String("Targeted") || term.base == QLatin1String("TargetedCard")) &&
            !term.props.isEmpty()) {
            QStringList props;
            bool rewritten = false;
            for (const QString &prop : std::as_const(term.props)) {
                if (prop == QLatin1String("sameName")) {
                    props.append(QStringLiteral("sharesNameWith Targeted"));
                    rewritten = true;
                } else {
                    props.append(prop);
                }
            }
            if (rewritten) {
                term.base = QStringLiteral("Card");
                term.props = props;
            }
        }
        // A `Remembered` base is the remembered cards of this resolve, narrowed by its properties
        // (`ChangeType$ Remembered.Aura+White`, `ValidCards$ Remembered.Equipment+Attached`): matchTerm reads the
        // base from the resolve memory and applies the properties to each remembered card.
        const bool memoryBase = term.base == QLatin1String("Remembered");
        // A player word handed to the card selector (`Player.EnchantedBy`, `You`, `Opponent.IsCorrupted`)
        // is one form, read by PlayerSpec at the call sites that name a player. The selector names the whole form
        // once, so the reason says which property was meant and not only the base.
        if (isPlayerBase(term.base)) {
            selector.unsupported.append(part);
            term.nested = compileNestedProps(term.props, &nestedCache);
            selector.alternatives.append(term);
            continue;
        }
        // `Spell` is read by every caller, not only a stack-aware one. A card on the stack is
        // judged exactly (matchTerm reads onStackZone), and away from the stack Forge writes `Spell` for an
        // instant or sorcery card (DigMultiple's `ChangeValid$ Land,Spell.!Aura`), so no caller loses a form.
        // A property the server can answer on its own; @p xOk lets an `X` numeric test count.
        auto known = [&](const QString &raw, bool xOk) {
            // `EnchantedPlayerCtrl` and kin are read as the `ControlledBy` / `OwnedBy` property.
            const QString p = expandPlayerRefProp(raw);
            QString s, k, o, ck, ef;
            bool f = false;
            bool ix = false;
            int n = 0;
            const bool negType = p.startsWith(QLatin1String("non")) &&
                                 (typeProps().contains(p.mid(3)) || subtypeProps().contains(p.mid(3)));
            QString named;
            SharesKind sk = SharesKind::None;
            QString sref;
            QString mode;
            QString ownedWho;
            bool ownedNegated = false;
            QString controlledWho;
            bool controlledNegated = false;
            QString enteredUnderWho;
            bool enteredUnderNegated = false;
            QString attachKeyword;
            QString attachNested;
            QString bottomZone;
            QString bottomType;
            QString damagedNested;
            bool dealtToCreature = false;
            bool dealtToPlayer = false;
            bool dealtToYou = false;
            QString manaColor;
            QString abilitySpec;
            QString controllerControlsSel;
            QString controllerControlsOp;
            int controllerControlsAmount = 0;
            int manaFromFact = 0;
            int manaFromAtLeast = 0;
            int kickCount = 0;
            QString isTargetingNested;
            int topDepth = 0;
            return props.contains(p) || parseChosenModeProp(p, mode) || parseMostProminentColorProp(p, mode) ||
                   parseMostProminentCreatureTypeProp(p, mode) || stateProps.contains(p) ||
                   parseEdgeTypeProp(p, bottomZone, bottomType) || parseTopGraveyardDepthProp(p, topDepth) ||
                   parseControllerControlsProp(p, controllerControlsSel, controllerControlsOp,
                                               controllerControlsAmount) ||
                   triggerObjectOf(p) != TriggerObject::None || !attachedToWord(p).isEmpty() || negType ||
                   !altCostKindWord(p).isEmpty() || parseKickedCountProp(p, kickCount) ||
                   parseManaFromProp(p, manaFromFact, manaFromAtLeast) ||
                   (parseIsTargetingProp(p, isTargetingNested) &&
                    (isTargetingPlayerForm(isTargetingNested) ||
                     nestedSupported(isTargetingNestedText(isTargetingNested), false))) ||
                   parseDealtCombatDamageProp(p, dealtToCreature, dealtToPlayer, dealtToYou) ||
                   (parseDamagedByProp(p, damagedNested) && nestedSupported(damagedByNested(damagedNested), xOk)) ||
                   (parseAttachmentProp(p, attachKeyword, attachNested) &&
                    attachmentSelectorSupported(attachNested, allowX, allowY, allowCombatRefs, allowNamedVar)) ||
                   parseOwnedByProp(p, ownedWho, ownedNegated) ||
                   parseControlledByProp(p, controlledWho, controlledNegated) ||
                   parseEnteredUnderProp(p, enteredUnderWho, enteredUnderNegated) || isColorProp(p) ||
                   typeProps().contains(p) || subtypeProps().contains(p) || p == QLatin1String("equalPT") ||
                   parseCounterProp(p, o, n, ck, xOk && allowX, allowNamedVar) ||
                   parseCountersReceivedProp(p, o, n, k) ||
                   (allowCombatRefs && parseAttackedThisCombatCount(p, o, n)) || parseManaSpentProp(p, o, n) ||
                   isManaCostShapeProp(p) || parseManaCostProp(p, n) || parsePowerVsToughness(p, o) ||
                   parseNumeric(p, s, o, n, ix, xOk && allowX, allowY, allowNamedVar) || parseKeywordProp(p, k, f) ||
                   parseCanProduceManaColorProp(p, manaColor) || parseHasAbilityProp(p, abilitySpec) ||
                   p == QLatin1String("hasManaAbility") || p == QLatin1String("canProduceSameManaTypeWith") ||
                   parseEnteredProp(p, ef, f) || parseNamedProp(p, named) ||
                   parseSharesProp(p, sk, sref, nullptr, &nestedCache);
        };
        // `CastSa Spell.<prop>`: the card was cast as a spell; its properties are the cast record's, read as Card's.
        if (term.base == QLatin1String("CastSa Spell") && !term.props.isEmpty()) {
            term.base = QStringLiteral("Card");
        }
        // A bare property with no base is a property of the card itself (`harnessed`, `!ChosenCard`): read it as
        // `Card.<prop>` so the generic `!` reader and matchProp handle it. A type word of the type table keeps its
        // base meaning; a shape-only word (`FullyUnlocked`) is a property when the lists above know it.
        if (term.props.isEmpty() && term.base != QLatin1String("Emblem") && !isTargetedBase(term.base) &&
            !isAnyBase(term.base) && !term.stackAbility && !isSpellBase(term.base) && !memoryBase &&
            !typeProps().contains(term.base) && !subtypeProps().contains(term.base) &&
            (known(term.base, true) || (term.base.startsWith(QLatin1Char('!')) && known(term.base.mid(1), true)))) {
            term.props = {term.base};
            term.base = QStringLiteral("Card");
        }
        if (term.base != QLatin1String("Emblem") && !isTargetedBase(term.base) && !isAnyBase(term.base) &&
            !term.stackAbility && !isSpellBase(term.base) && !memoryBase && !isTypeWord(term.base)) {
            selector.unsupported.append(term.base.isEmpty() ? QStringLiteral("(empty)") : term.base);
        }
        // Forge also separates properties with dots (`Aura.Other.YouOwn`): a compound the server does not know as a
        // whole is read as its parts when every part is a property it knows. A card name after `named` may hold a dot
        // itself, so it is never split.
        {
            QStringList expanded;
            for (const QString &raw : std::as_const(term.props)) {
                // `CastSa Spell.<prop>`: a property of the spell the card was cast as (`Card.CastSa Spell.Mayhem`).
                // The cast record keeps the same facts on the card, so the inner property is read as itself.
                QString prop = raw;
                const bool negated = prop.startsWith(QLatin1Char('!'));
                const QString inner = castSaSpellProp(negated ? prop.mid(1) : prop);
                if (!inner.isEmpty()) {
                    prop = (negated ? QStringLiteral("!") : QString()) + inner;
                }
                if (prop.contains(QLatin1Char('.')) && !prop.startsWith(QLatin1String("named")) &&
                    !prop.startsWith(QLatin1String("DamagedBy")) && !prop.contains(QLatin1Char(' '))) {
                    const QStringList pieces = prop.split(QLatin1Char('.'));
                    const bool allKnown = std::all_of(pieces.cbegin(), pieces.cend(),
                                                      [&known](const QString &piece) { return known(piece, true); });
                    if (allKnown) {
                        expanded.append(pieces);
                        continue;
                    }
                }
                expanded.append(prop);
            }
            term.props = expanded;
        }
        for (const QString &prop : term.props) {
            QString stat;
            bool isX = false;
            int number = 0;
            QString numOp;
            // A negated test (`!cmcLEX`) reads the same SVar as the plain form, so it binds X the same way.
            const QString numProp = (prop.size() > 1 && prop.startsWith(QLatin1Char('!'))) ? prop.mid(1) : prop;
            QString var;
            const bool numeric = parseNumeric(numProp, stat, numOp, number, isX, allowX, allowY, allowNamedVar, &var);
            if (numeric && isX) {
                selector.hasX = true;
                if (selector.xVar.isEmpty()) {
                    selector.xVar = var; // `powerLTX` reads SVar X, `powerLTY` SVar Y, `cmcLEFoo` SVar Foo
                } else if (selector.xVar != var) {
                    selector.unsupported.append(prop); // X and Y in one selector: only one value is read
                }
            }
            QString counterOp;
            QString counterKind;
            QString counterVar;
            int counterAmount = 0;
            if (parseCounterProp(numProp, counterOp, counterAmount, counterKind, allowX, allowNamedVar, &counterVar) &&
                !counterVar.isEmpty()) {
                selector.hasX = true;
                if (selector.xVar.isEmpty()) {
                    selector.xVar = counterVar; // `counters_GEX_CHARGE` reads SVar X
                } else if (selector.xVar != counterVar) {
                    selector.unsupported.append(prop);
                }
            }
            static const QSet<QString> combatRefProps = {"blockingSource",
                                                         "blockedBySource",
                                                         "blockedBySourceLKI",
                                                         "blockingTriggeredAttacker",
                                                         "blockingRemembered",
                                                         "blockedRemembered",
                                                         "blockedByRemembered",
                                                         "isBlockedByRemembered",
                                                         "DefenderCtrlForRemembered",
                                                         "blockingSelf",
                                                         "blockingCreatureYouCtrl",
                                                         "blockingEnchanted",
                                                         "blockingEquipped",
                                                         "IsGoaded",
                                                         "enlisted",
                                                         "enlistedThisCombat",
                                                         "attackersBandedWith",
                                                         "attackingAlone",
                                                         "blockingAlone",
                                                         "hadToAttackThisCombat",
                                                         "TriggeredAttackers",
                                                         "NotDefinedTriggeredAttackers",
                                                         "attackingSame",
                                                         "attackingYouOrYourPW",
                                                         "attackingYouOrYourPWLKI",
                                                         "blockedBySourceThisTurn",
                                                         "blockedByThisTurn",
                                                         "gotBlockedThisTurn",
                                                         "attackedYouThisTurn"};
            QString attackingWho;
            bool attackingNegated = false;
            QString combatValid;
            if ((allowCombatRefs || allowAttackingRefs) &&
                parseAttackingPlayerProp(prop, attackingWho, attackingNegated)) {
                // The attacker's defender is read from the combat state; a player form the facts
                // cannot name stays manual rather than answering Unknown forever.
                if (!answersAttacking(PlayerSpec::parse(attackingWho))) {
                    selector.unsupported.append(prop);
                }
                continue;
            }
            if (allowCombatRefs && parseCombatValidProp(prop, combatValid)) {
                // The argument is a card selector the partners are judged by, or a reference to the effect's targets.
                // Any other Defined$ word would match as a selector nobody satisfies, so it is not supported.
                const bool readable = isDefinedReference(combatValid)
                                          ? allowTargetRefs && isTargetReference(combatValid) &&
                                                !prop.startsWith(QLatin1String("blockingV"))
                                          : ValidSelector::parse(combatValid, {.allowCombatRefs = true}).isSupported();
                if (!readable) {
                    selector.unsupported.append(prop);
                }
                continue;
            }
            if (combatRefProps.contains(prop)) {
                // attackingYouOrYourPW reads the attack's player, not the source's entry.
                const bool attackingOnly =
                    allowAttackingRefs && !allowCombatRefs &&
                    (prop == QLatin1String("attackingYouOrYourPW") || prop == QLatin1String("attackingYouOrYourPWLKI"));
                if (!allowCombatRefs && !attackingOnly) {
                    selector.unsupported.append(prop);
                }
                continue;
            }
            // The generic `!` prefix negates any such property (an Unknown stays Unknown), `X` tests included (bound
            // above); combat references are not negated, as their bookkeeping is read from the plain form.
            const bool negatedKnown = prop.size() > 1 && prop.startsWith(QLatin1Char('!')) && known(prop.mid(1), true);
            if (!known(prop, true) && !negatedKnown) {
                selector.unsupported.append(prop);
            }
        }
        term.nested = compileNestedProps(term.props, &nestedCache);
        selector.alternatives.append(term);
    }
    return selector;
}

bool ValidSelector::isPlayerNeutralProp(const QString &prop)
{
    // A player has no card type, subtype or attachment host: `!Dinosaur`, `nonCreature` and `!EnchantedBy` hold for
    // one.
    // (`EnchantedBy` on a player is a Curse; ValidTgts words that read it name the Aura's creature host, as Pain for
    // All does.)
    if (prop == QLatin1String("!IsCommander")) {
        return true; // a player is never a commander, so the negation holds for one
    }
    if (prop == QLatin1String("!hasManaAbility")) {
        return true; // a player has no mana abilities, so the negation holds for one
    }
    static const QSet<QString> attachments = {"!EnchantedBy", "!EquippedBy", "!AttachedBy"};
    if (attachments.contains(prop)) {
        return true;
    }
    const QString word = prop.startsWith(QLatin1Char('!'))       ? prop.mid(1)
                         : prop.startsWith(QLatin1String("non")) ? prop.mid(3)
                                                                 : QString();
    return !word.isEmpty() && (typeProps().contains(word) || subtypeProps().contains(word));
}

QStringList ValidSelector::keywordsRead() const
{
    QStringList names;
    for (const Term &term : alternatives) {
        for (const QString &prop : term.props) {
            QString keyword;
            bool negated = false;
            if (parseKeywordProp(prop, keyword, negated) && !names.contains(keyword)) {
                names.append(keyword);
            }
        }
    }
    return names;
}

static Match matchProp(const QString &prop,
                       const CardFacts &card,
                       const std::optional<int> &boundX,
                       const QList<PrecompiledNested> *pre = nullptr);
// The rest of matchProp's chain, split off so MSVC's block-nesting limit (C1061) stays clear.
static Match matchPropRest(const QString &prop,
                           const CardFacts &card,
                           const std::optional<int> &boundX,
                           const QList<PrecompiledNested> *pre);

/// greatestPower[ControlledBy<Who>] / leastPower[ControlledBy<Who>]: the card's power is the greatest (least) of
/// the compared set. The set is the board's creatures (Forge filters CREATURES); a ControlledBy qualifier keeps
/// those of the named players and, like Forge, requires the card itself to be one of them. Ties all match: only a
/// strictly greater (smaller) power fails.
Match powerExtremeProp(const QString &prop, const CardFacts &card, bool greatest)
{
    const QString prefix = greatest ? QStringLiteral("greatestPower") : QStringLiteral("leastPower");
    static const QString by = QStringLiteral("ControlledBy");
    const QString qualifier = prop.mid(prefix.size());
    if (!qualifier.isEmpty() && !qualifier.startsWith(by)) {
        return Match::Unknown; // not a form this reader knows
    }
    if (!card.powerKnown) {
        return Match::Unknown;
    }
    if (qualifier.isEmpty()) {
        const int extreme = greatest ? card.powerExtremes.allMax : card.powerExtremes.allMin;
        if (greatest ? card.power < extreme : card.power > extreme) {
            return Match::No; // a greater (smaller) creature was read, whatever else is unknown
        }
        if (!card.powerExtremes.allKnown) {
            return boardReadMiss();
        }
        // The sentinel means no creature was read at all (an empty board): nothing is the least of it.
        if (extreme == std::numeric_limits<int>::max()) {
            return Match::Unknown;
        }
        return Match::Yes;
    }
    if ((card.typesKnown && !card.types.contains(QStringLiteral("Creature"))) || card.offBattlefield ||
        card.onStackZone) {
        return Match::No; // the compared set holds creatures on the battlefield
    }
    const QString who = qualifier.mid(by.size());
    int controller = card.controllerId;
    if (who == QLatin1String("You")) {
        const int you =
            card.sourceControllerId >= 0 ? card.sourceControllerId : (card.youControl ? card.controllerId : -1);
        if (you < 0 || controller != you) {
            return Match::No;
        }
        controller = you;
    } else if (who == QLatin1String("CardController")) {
        if (controller < 0 || card.sourceControllerId < 0) {
            return Match::Unknown;
        }
        if (controller != card.sourceControllerId) {
            return Match::No;
        }
    } else if (who == QLatin1String("Targeted")) {
        if (!card.targetPlayerKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTarget) {
            return Match::No;
        }
    } else if (who == QLatin1String("Remembered")) {
        if (!card.rememberedPlayerKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByRememberedPlayer) {
            return Match::No;
        }
    } else if (who == QLatin1String("TriggeredPlayer")) {
        if (!card.triggeredPlayerKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTriggeredPlayer) {
            return Match::No;
        }
    } else if (who == QLatin1String("TriggeredTarget")) {
        if (!card.triggeredTargetKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTriggeredTarget) {
            return Match::No;
        }
    } else if (who == QLatin1String("TriggeredDefendingPlayer")) {
        if (!card.triggeredDefenderKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTriggeredDefender) {
            return Match::No;
        }
    } else {
        return Match::Unknown;
    }
    if (controller < 0) {
        return Match::Unknown;
    }
    const QHash<int, int> &byController =
        greatest ? card.powerExtremes.maxByController : card.powerExtremes.minByController;
    const auto it = byController.constFind(controller);
    if (it != byController.cend() && (greatest ? card.power < it.value() : card.power > it.value())) {
        return Match::No; // a greater (smaller) creature of that controller was read
    }
    if (it == byController.cend() || card.powerExtremes.unknownControllers.contains(controller)) {
        return card.powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
    }
    return Match::Yes;
}

/// `MostProminentColor <colour>`: <colour> is one of the most common colours among all permanents (Forge's
/// property of the same name; ties are all prominent). Read from one board read; Unknown when no board was.
bool parseMostProminentColorProp(const QString &prop, QString &color)
{
    static const QString prefix = QStringLiteral("MostProminentColor ");
    if (!prop.startsWith(prefix)) {
        return false;
    }
    const QString word = prop.mid(prefix.size()).trimmed();
    for (const QString &c : wubrgNames()) {
        if (c.compare(word, Qt::CaseInsensitive) == 0) {
            color = word;
            return true;
        }
    }
    return false;
}

Match mostProminentColorMatch(const QString &color, const CardFacts &card)
{
    if (!card.boardSummary.known) {
        return boardReadMiss();
    }
    for (const QString &prominent : card.boardSummary.mostProminentColors) {
        if (prominent.compare(color, Qt::CaseInsensitive) == 0) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// `MostProminentCreatureType <type>`: <type> is one of the creature subtypes tied for the most creatures on the
/// battlefield (Forge's property of the same name). Read from the same board read as MostProminentColor.
bool parseMostProminentCreatureTypeProp(const QString &prop, QString &type)
{
    static const QString prefix = QStringLiteral("MostProminentCreatureType ");
    if (!prop.startsWith(prefix)) {
        return false;
    }
    const QString word = prop.mid(prefix.size()).trimmed();
    if (!creatureTypeWords().contains(word)) {
        return false;
    }
    type = word;
    return true;
}

Match mostProminentCreatureTypeMatch(const QString &type, const CardFacts &card)
{
    if (!card.boardSummary.creatureTypesKnown) {
        return card.boardSummary.known ? Match::Unknown : boardReadMiss();
    }
    for (const QString &prominent : card.boardSummary.mostProminentCreatureTypes) {
        if (prominent.compare(type, Qt::CaseInsensitive) == 0) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// leastToughness[ControlledBy<Who>] / greatestToughness[ControlledBy<Who>]: the toughness twin of
/// powerExtremeProp over the same board read (a card's P/T is read together).
Match toughnessExtremeProp(const QString &prop, const CardFacts &card, bool greatest)
{
    const QString prefix = greatest ? QStringLiteral("greatestToughness") : QStringLiteral("leastToughness");
    static const QString by = QStringLiteral("ControlledBy");
    const QString qualifier = prop.mid(prefix.size());
    if (!qualifier.isEmpty() && !qualifier.startsWith(by)) {
        return Match::Unknown; // not a form this reader knows
    }
    if (!card.powerKnown) {
        return Match::Unknown;
    }
    if (qualifier.isEmpty()) {
        const int extreme = greatest ? card.powerExtremes.allMaxToughness : card.powerExtremes.allMinToughness;
        if (greatest ? card.toughness < extreme : card.toughness > extreme) {
            return Match::No; // a greater (smaller) creature was read, whatever else is unknown
        }
        if (!card.powerExtremes.allKnown) {
            return boardReadMiss();
        }
        if (extreme == std::numeric_limits<int>::max()) {
            return Match::Unknown; // the sentinel means no creature was read at all
        }
        return Match::Yes;
    }
    if ((card.typesKnown && !card.types.contains(QStringLiteral("Creature"))) || card.offBattlefield ||
        card.onStackZone) {
        return Match::No; // the compared set holds creatures on the battlefield
    }
    const QString who = qualifier.mid(by.size());
    int controller = card.controllerId;
    if (who == QLatin1String("You")) {
        const int you =
            card.sourceControllerId >= 0 ? card.sourceControllerId : (card.youControl ? card.controllerId : -1);
        if (you < 0 || controller != you) {
            return Match::No;
        }
        controller = you;
    } else if (who == QLatin1String("Opponent")) {
        if (!card.youControlKnown) {
            return Match::Unknown;
        }
        if (card.youControl) {
            return Match::No;
        }
    } else if (who == QLatin1String("CardController")) {
        if (controller < 0 || card.sourceControllerId < 0) {
            return Match::Unknown;
        }
        if (controller != card.sourceControllerId) {
            return Match::No;
        }
    } else if (who == QLatin1String("Targeted")) {
        if (!card.targetPlayerKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTarget) {
            return Match::No;
        }
    } else if (who == QLatin1String("Remembered")) {
        if (!card.rememberedPlayerKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByRememberedPlayer) {
            return Match::No;
        }
    } else if (who == QLatin1String("TriggeredPlayer")) {
        if (!card.triggeredPlayerKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTriggeredPlayer) {
            return Match::No;
        }
    } else if (who == QLatin1String("TriggeredDefendingPlayer")) {
        if (!card.triggeredDefenderKnown) {
            return Match::Unknown;
        }
        if (!card.controlledByTriggeredDefender) {
            return Match::No;
        }
    } else {
        return Match::Unknown;
    }
    if (controller < 0) {
        return Match::Unknown;
    }
    const QHash<int, int> &byController =
        greatest ? card.powerExtremes.maxToughnessByController : card.powerExtremes.minToughnessByController;
    const auto it = byController.constFind(controller);
    if (it != byController.cend() && (greatest ? card.toughness < it.value() : card.toughness > it.value())) {
        return Match::No;
    }
    if (it == byController.cend() || card.powerExtremes.unknownControllers.contains(controller)) {
        return card.powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
    }
    return Match::Yes;
}

/// `lowestCMC`: the card has the least mana value among the battlefield's permanents (Forge's property; ties all
/// match). Unknown outside a board read; a card not on the battlefield is never one of the compared permanents.
Match lowestCMCMatch(const CardFacts &card)
{
    if (!card.cmcKnown) {
        return Match::Unknown;
    }
    if (card.offBattlefield || card.onStackZone) {
        return Match::No;
    }
    const int extreme = card.powerExtremes.allMinCMC;
    if (card.cmc > extreme) {
        return Match::No;
    }
    if (!card.powerExtremes.cmcAllKnown) {
        return card.powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
    }
    if (extreme == std::numeric_limits<int>::max()) {
        return Match::Unknown;
    }
    return Match::Yes;
}

/// `greatestCMC_Creature`: the card has the greatest mana value among the battlefield's creatures. A card that is
/// not a creature is never in that set.
Match greatestCreatureCMCMatch(const CardFacts &card)
{
    if (card.offBattlefield || card.onStackZone ||
        (card.typesKnown && !card.types.contains(QStringLiteral("Creature")))) {
        return Match::No;
    }
    if (!card.cmcKnown) {
        return Match::Unknown;
    }
    const int extreme = card.powerExtremes.greatestCreatureCMC;
    if (card.cmc < extreme) {
        return Match::No;
    }
    if (!card.powerExtremes.cmcAllKnown) {
        return card.powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
    }
    return Match::Yes;
}

/// `yardGreatestPower`: the card's power is the greatest among the cards of its graveyard group (yours or the
/// opponents'). A non-creature has no power to compare, so it is never the greatest.
Match yardGreatestPowerMatch(const CardFacts &card)
{
    if (card.typesKnown && !card.types.contains(QStringLiteral("Creature"))) {
        return Match::No;
    }
    if (!card.powerKnown) {
        return Match::Unknown;
    }
    const bool known = card.youOwn ? card.powerExtremes.yourYardKnown : card.powerExtremes.oppYardKnown;
    const int extreme = card.youOwn ? card.powerExtremes.yourYardMaxPower : card.powerExtremes.oppYardMaxPower;
    if (card.power < extreme) {
        return Match::No;
    }
    if (!known) {
        return card.powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
    }
    return Match::Yes;
}

/// `greatestRememberedCMC`: the card is one of the remembered cards and its mana value is the greatest among them
/// (ties included). Forge filters the remembered set first (`cards.contains(card)`), so a card outside it never
/// matches however large its mana value is.
Match greatestRememberedCMCMatch(const CardFacts &card)
{
    if (!card.rememberedKnown) {
        return Match::Unknown; // no memory: never "every card"
    }
    if (!card.isRemembered) {
        return Match::No;
    }
    if (!card.cmcKnown) {
        return Match::Unknown;
    }
    const CardFacts::ManaValueRef &ref = card.rememberedRef.names.manaValues;
    std::optional<int> max;
    for (const int value : ref.values) {
        max = max ? qMax(*max, value) : value;
    }
    if (max && card.cmc < *max) {
        return Match::No;
    }
    return ref.known ? (max ? Match::Yes : Match::No) : Match::Unknown;
}

/// `attacking <player spec>`: the attacker is attacking a player (or a permanent a player controls) the
/// spec names. The defender and the players OwnedBy knows are the ids read; a player the facts don't name is
/// Unknown, never No.
Match attackingPlayerMatch(const QString &who, const CardFacts &card)
{
    if (!card.attacking) {
        return Match::No; // no attack, no defender
    }
    const PlayerSpec spec = PlayerSpec::parse(who);
    auto single = [&card](int id) -> Match {
        if (!card.combat.attackingDefenderKnown || id < 0) {
            return Match::Unknown;
        }
        return card.combat.attackingDefenderId == id ? Match::Yes : Match::No;
    };
    // Without the resolving player (a static's keyword walk) the attack's recorded defender
    // answers You / Opponents against the source's controller. A player the facts don't name stays Unknown.
    auto youOrOpponent = [&card](bool opponent) -> Match {
        if (!card.attackingYouKnown) {
            if (!card.combat.attackingDefenderKnown || card.sourceControllerId < 0) {
                return Match::Unknown;
            }
            return (card.combat.attackingDefenderId == card.sourceControllerId) != opponent ? Match::Yes : Match::No;
        }
        return card.attackingYou != opponent ? Match::Yes : Match::No;
    };
    switch (spec.kind) {
        case PlayerSpec::Kind::You:
            return youOrOpponent(false);
        case PlayerSpec::Kind::Opponents:
            return youOrOpponent(true);
        case PlayerSpec::Kind::Each:
            // `attacking Player`: attacking a player, not a planeswalker or battle (read when the attack is known).
            if (card.combat.attackingPlayerKnown) {
                return card.combat.attackingPlayer ? Match::Yes : Match::No;
            }
            return Match::Yes;
        case PlayerSpec::Kind::ChosenPlayer:
            return single(card.ownedBy.chosen);
        case PlayerSpec::Kind::TargetedPlayer:
            return single(card.ownedBy.targeted);
        case PlayerSpec::Kind::TriggeredPlayer:
            return single(card.ownedBy.triggered);
        case PlayerSpec::Kind::TriggeredTarget:
            return single(card.ownedBy.triggeredTarget);
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            return single(card.ownedBy.triggeredDefender);
        case PlayerSpec::Kind::EnchantedPlayer:
            return single(card.sourceEnchantedPlayerId);
        default:
            // ParentTarget is read as the chain's targeted player.
            return spec.form == QLatin1String("ParentTarget") ? single(card.ownedBy.parentTarget) : Match::Unknown;
    }
}

Match ValidSelector::matchTerm(const Term &term, const CardFacts &card, const std::optional<int> &boundX)
{
    // CR 114.5: an emblem is neither a card nor a permanent, so card/permanent/type bases only match cards,
    // while `Emblem` matches emblems only (even when a token's typesKnown is false).
    Match result = Match::No;
    if (term.base == QLatin1String("Emblem")) {
        result = card.isEmblem ? Match::Yes : Match::No;
    } else if (isTargetedBase(term.base)) {
        result = !card.targetedCardKnown ? Match::Unknown : card.isTargetedCard ? Match::Yes : Match::No;
    } else if (isSpellBase(term.base)) {
        // A card spell on the stack. Away from the stack Forge also writes `Spell` for an instant
        // or sorcery card (Explore the Vastlands reveals "a land card and/or an instant or sorcery card" with
        // `ChangeValid$ Land,Spell.!Aura`), so that is what the base means there. An ability token is never a spell.
        if (card.isEmblem || (card.onStackZone && card.abilityOnStack)) {
            result = Match::No;
        } else if (card.onStackZone) {
            result = Match::Yes;
        } else {
            const Match instant = hasType(card, QStringLiteral("Instant"));
            const Match sorcery = hasType(card, QStringLiteral("Sorcery"));
            result = instant == Match::Yes || sorcery == Match::Yes           ? Match::Yes
                     : instant == Match::Unknown || sorcery == Match::Unknown ? Match::Unknown
                                                                              : Match::No;
        }
    } else if (isAnyBase(term.base)) {
        result = card.isEmblem ? Match::No : Match::Yes;
    } else if (term.stackAbility) {
        // An ability token on a stack; Activated and Triggered narrow which kind.
        result = !card.abilityOnStack                      ? Match::No
                 : term.base == QLatin1String("Activated") ? (card.activatedAbilityOnStack ? Match::Yes : Match::No)
                 : term.base == QLatin1String("Triggered") ? (card.activatedAbilityOnStack ? Match::No : Match::Yes)
                                                           : Match::Yes; // Ability
    } else if (const TriggerObject object = triggerObjectOf(term.base); object != TriggerObject::None) {
        // `TriggeredAttacker.Creature`: the card is the trigger's attacker, then the other props apply.
        result = matchTriggerObject(card, object);
    } else if (term.base == QLatin1String("TriggeredCards")) {
        // `TriggeredCards.Artifact`: the card is one of the ChangesZoneAll trigger's batch cards, then the other
        // props apply (isTypeWord would otherwise read it as a type name).
        result = !card.triggeredCardsKnown ? Match::Unknown : card.isTriggeredCardsMember ? Match::Yes : Match::No;
    } else if (term.base == QLatin1String("AdventureCard")) {
        // The card has an Adventure half; isTypeWord reads it as a type name otherwise.
        result = !card.adventureCardKnown ? Match::Unknown : card.adventureCard ? Match::Yes : Match::No;
    } else if (term.base == QLatin1String("Remembered")) {
        // The remembered cards of this resolve (Forge's bare `Remembered` base, `ChangeType$ Remembered`);
        // unanswerable outside a resolve memory rather than "every card".
        result = !card.rememberedKnown ? Match::Unknown : card.isRemembered ? Match::Yes : Match::No;
    } else if (!card.isEmblem) {
        // On the battlefield every card is a permanent, so Card and Permanent match anything.
        // A spell on the stack is a permanent spell only with a permanent type (an instant or sorcery spell is not).
        result = (term.base == QLatin1String("Card") ||
                  (term.base == QLatin1String("Permanent") && !card.onStackZone && !card.offBattlefield))
                     ? Match::Yes
                 : term.base == QLatin1String("Permanent") ? hasPermanentType(card)
                                                           : hasType(card, term.base);
    }
    for (qsizetype i = 0; i < term.props.size(); ++i) {
        const QList<PrecompiledNested> *pre =
            i < term.nested.size() && !term.nested.at(i).isEmpty() ? &term.nested.at(i) : nullptr;
        result = both(result, matchProp(term.props.at(i), card, boundX, pre));
    }
    return result;
}

/// The letter a colour word stands for in CardFacts::producedMana (WUBRGC order; C is
/// colourless).
QChar manaLetter(const QString &color)
{
    const QChar letter = wubrgLetter(color);
    return letter.isNull() ? QChar(QLatin1Char('C')) : letter;
}

/// `hasAbility Activated[.hasTapCost]` from the card's facts. A found ability is
/// certain; a No needs the whole list.
Match matchHasAbility(const QString &spec, const CardFacts &card)
{
    if (spec == QLatin1String("Activated.otherAbility")) {
        return card.hasOtherActivatedAbility ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
    }
    if (spec == QLatin1String("Activated.Exhaust")) {
        return card.hasExhaustAbility ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
    }
    if (spec == QLatin1String("Activated")) {
        return card.hasActivatedAbility ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
    }
    // hasTapCost / !hasTapCost each ask for one kind of activated ability: a card with both kinds answers Yes to
    // both, and a card with no activated ability answers No to both.
    const bool holds =
        spec == QLatin1String("Activated.!hasTapCost") ? card.hasNonTapActivatedAbility : card.hasTapAbility;
    return holds ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
}

/// `canProduceSameManaTypeWith`: the card can produce one of the mana types the source card can (Forge's
/// Card.canProduceSameManaTypeWith(source), which also needs the card itself to have a mana ability).
Match matchCanProduceSameManaTypeWith(const CardFacts &card)
{
    if (card.manaFactsKnown && !card.hasManaAbility) {
        return Match::No;
    }
    for (const QString &type : card.producedMana) {
        if (card.sourceProducedMana.contains(type)) {
            return Match::Yes;
        }
    }
    return card.producedManaKnown && card.sourceProducedManaKnown ? Match::No : Match::Unknown;
}

/// The mana-ability predicates (hasManaAbility, canProduceManaColor <colour>,
/// hasAbility Activated[.hasTapCost], canProduceSameManaTypeWith), or nothing when @p prop is another property.
/// Kept out of the main chain: MSVC's block-nesting limit is already reached there.
std::optional<Match> matchManaAbilityProp(const QString &prop, const CardFacts &card)
{
    if (prop == QLatin1String("hasManaAbility")) {
        // A printed mana ability is certain; a No needs the whole picture.
        return card.hasManaAbility ? Match::Yes : card.manaFactsKnown ? Match::No : Match::Unknown;
    }
    if (QString manaColor; parseCanProduceManaColorProp(prop, manaColor)) {
        // A listed type is certain even when the list may be short; an absent one needs the full picture.
        return card.producedMana.contains(manaLetter(manaColor)) ? Match::Yes
               : !card.producedManaKnown                         ? Match::Unknown
                                                                 : Match::No;
    }
    if (QString abilitySpec; parseHasAbilityProp(prop, abilitySpec)) {
        return matchHasAbility(abilitySpec, card);
    }
    if (prop == QLatin1String("canProduceSameManaTypeWith")) {
        return matchCanProduceSameManaTypeWith(card);
    }
    return std::nullopt;
}

static Match matchProp(const QString &rawProp,
                       const CardFacts &card,
                       const std::optional<int> &boundX,
                       const QList<PrecompiledNested> *pre)
{
    // Read the `XPlayerCtrl` / `XPlayerOwn` shorthands as the generic property they spell out.
    const QString prop = expandPlayerRefProp(rawProp);
    // An early return keeps the main chain below at its old nesting depth.
    if (const std::optional<Match> mana = matchManaAbilityProp(prop, card)) {
        return *mana;
    }
    {
        Match m = Match::Yes;
        bool enteredNegated = false;
        QString chosenMode;
        QString attackingWho;
        bool attackingNegated = false;
        QString attackedCombatOp;
        int attackedCombatCount = 0;
        QString controlledWho;
        bool controlledNegated = false;
        QString controllerControlsSel;
        QString controllerControlsOp;
        int controllerControlsAmount = 0;
        QString enteredUnderWho;
        bool enteredUnderNegated = false;
        QString damagedNested;
        // Games here have no teams: your team is you (Forge's `YourTeamCtrl`).
        QString isTargetingNested;
        if (parseIsTargetingProp(prop, isTargetingNested)) {
            // IsTargeting <sel>: the stack object's own targets, read from the arrows drawn from it.
            m = matchIsTargeting(isTargetingNested, card, pre);
        } else if (parseDamagedByProp(prop, damagedNested)) {
            // This turn's damage history, filled on the facts by the caller.
            m = matchDamagedBy(damagedNested, card, pre);
        } else if (prop.startsWith(QLatin1String("greatestPower"))) {
            m = powerExtremeProp(prop, card, true);
        } else if (prop.startsWith(QLatin1String("leastPower"))) {
            m = powerExtremeProp(prop, card, false);
        } else if (prop.startsWith(QLatin1String("greatestToughness"))) {
            m = toughnessExtremeProp(prop, card, true);
        } else if (prop.startsWith(QLatin1String("leastToughness"))) {
            m = toughnessExtremeProp(prop, card, false);
        } else if (prop == QLatin1String("lowestCMC")) {
            m = lowestCMCMatch(card);
        } else if (prop == QLatin1String("greatestCMC_Creature")) {
            m = greatestCreatureCMCMatch(card);
        } else if (prop == QLatin1String("yardGreatestPower")) {
            m = yardGreatestPowerMatch(card);
        } else if (QString prominentType; parseMostProminentCreatureTypeProp(prop, prominentType)) {
            m = mostProminentCreatureTypeMatch(prominentType, card);
        } else if (prop == QLatin1String("greatestRememberedCMC")) {
            m = greatestRememberedCMCMatch(card);
        } else if (QString prominentColor; parseMostProminentColorProp(prop, prominentColor)) {
            m = mostProminentColorMatch(prominentColor, card);
        } else if (prop == QLatin1String("AllColors")) {
            // Every one of the five colours: a colourless or partly coloured card is not.
            if (!card.colorsKnown) {
                m = Match::Unknown;
            } else {
                bool every = true;
                for (const QString &color : wubrgNames()) {
                    every = every && card.colors.contains(color);
                }
                m = every ? Match::Yes : Match::No;
            }
        } else if (prop == QLatin1String("YouCtrl") || prop == QLatin1String("YourTeamCtrl")) {
            m = !card.youControlKnown ? Match::Unknown : card.youControl ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("ActivePlayerCtrl")) {
            // Controlled by the player whose turn it is; the server reads the active player for permanents only.
            m = !card.activePlayerKnown ? Match::Unknown : card.controlledByActivePlayer ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("ControlledBy TriggeredDefendingPlayer")) {
            // Controlled by the player (or planeswalker controller) the trigger's attacker is attacking.
            m = !card.triggeredDefenderKnown         ? Match::Unknown
                : card.controlledByTriggeredDefender ? Match::Yes
                                                     : Match::No;
        } else if (prop == QLatin1String("modified") || prop == QLatin1String("!modified")) {
            m = !card.modifiedKnown                                      ? Match::Unknown
                : (card.modified == (prop == QLatin1String("modified"))) ? Match::Yes
                                                                         : Match::No;
        } else if (prop == QLatin1String("OppCtrl") || prop == QLatin1String("YouDontCtrl")) {
            m = !card.youControlKnown ? Match::Unknown : card.youControl ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("YouOwn")) {
            m = !card.ownerKnown ? Match::Unknown : card.youOwn ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("YouDontOwn")) {
            // Owned by someone else; unanswerable where the server doesn't know the owner (a battlefield permanent
            // can have changed hands, and its owner is not tracked there).
            m = !card.ownerKnown ? Match::Unknown : card.youOwn ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("OwnerDoesntControl")) {
            // The permanent is controlled by a player other than its owner (it changed hands). Both ids must be read.
            m = (!card.ownerKnown || card.controllerId < 0) ? Match::Unknown
                : card.ownerId != card.controllerId         ? Match::Yes
                                                            : Match::No;
        } else if (prop == QLatin1String("NotDefinedTargeted")) {
            m = !card.targetedCardKnown ? Match::Unknown : card.isTargetedCard ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("targetedBy")) {
            m = !card.targetedCardKnown ? Match::Unknown : card.isTargetedCard ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("OppOwn")) {
            m = !card.ownerKnown ? Match::Unknown : card.youOwn ? Match::No : Match::Yes;
        } else if (prop.startsWith(QLatin1String("OwnedBy ")) || prop.startsWith(QLatin1String("!OwnedBy "))) {
            // The owner is one of the players the spec names; parse() accepted only the forms facts carry.
            const bool negated = prop.startsWith(QLatin1Char('!'));
            const Match owned = ownedByMatch(ownerSpec(prop.mid(negated ? 9 : 8)), card);
            m = negated ? detail::negateMatch(owned) : owned;
        } else if (parseControlledByProp(prop, controlledWho, controlledNegated, pre)) {
            // The controller is one of the players the spec names.
            QString damagedSel;
            int damagedCount = 0;
            Match controlled = Match::Unknown;
            if (parseDamagedController(controlledWho, damagedSel, damagedCount, pre)) {
                // Enough matching sources dealt combat damage to the controller this turn (the damage record).
                if (card.controllerDamagersKnown) {
                    const std::shared_ptr<const ValidSelector> attackerSel = nestedSelector(pre, damagedSel);
                    int hits = 0;
                    bool unknown = false;
                    for (const CardFacts &attacker : card.controllerDamagers) {
                        const Match am = attackerSel->matches(attacker);
                        unknown = unknown || am == Match::Unknown;
                        hits += am == Match::Yes ? 1 : 0;
                    }
                    controlled = hits >= damagedCount ? Match::Yes : unknown ? Match::Unknown : Match::No;
                }
            } else if (controlledWho == QLatin1String("Player.wasDealtCombatDamageThisTurnBySource")) {
                // The ability's source dealt combat damage to the controller this turn (Steel Hellkite).
                controlled = card.controllerDamagedBySourceKnown
                                 ? (card.controllerDamagedBySource ? Match::Yes : Match::No)
                                 : Match::Unknown;
            } else {
                controlled = controllerMatch(controllerSpec(controlledWho), card);
            }
            m = controlledNegated ? detail::negateMatch(controlled) : controlled;
        } else if (parseControllerControlsProp(prop, controllerControlsSel, controllerControlsOp,
                                               controllerControlsAmount)) {
            // ControllerControls<sel>: how many permanents of that type the card's controller controls, counted by
            // the board pass that built the facts. Without a count for the selector the answer is Unknown.
            if (card.controllerId < 0 || !card.controllerPermanentCountsKnown) {
                m = Match::Unknown;
            } else {
                // A type the controller has none of is simply absent from the counts.
                const int n = card.controllerPermanentCounts.value(controllerControlsSel, 0);
                const bool holds = controllerControlsOp == QLatin1String("GE")   ? n >= controllerControlsAmount
                                   : controllerControlsOp == QLatin1String("LE") ? n <= controllerControlsAmount
                                   : controllerControlsOp == QLatin1String("EQ") ? n == controllerControlsAmount
                                   : controllerControlsOp == QLatin1String("LT") ? n < controllerControlsAmount
                                   : controllerControlsOp == QLatin1String("GT") ? n > controllerControlsAmount
                                   : controllerControlsOp == QLatin1String("NE") ? n != controllerControlsAmount
                                                                                 : n >= 1;
                m = holds ? Match::Yes : Match::No;
            }
        } else if (parseEnteredUnderProp(prop, enteredUnderWho, enteredUnderNegated)) {
            // The player it entered under is one of the players the spec names.
            const Match enteredUnder = enteredUnderMatch(PlayerSpec::parse(enteredUnderWho), card);
            m = enteredUnderNegated ? detail::negateMatch(enteredUnder) : enteredUnder;
        } else if (prop == QLatin1String("Other") || prop == QLatin1String("StrictlyOther")) {
            m = card.isSource ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("Above")) {
            // The card is above the source in the same ordered zone (a graveyard): unknown without a source there.
            m = !card.aboveSourceKnown ? Match::Unknown : card.aboveSource ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("DirectlyAbove")) {
            // The card is the one right above the source in the same ordered zone: unknown without a source there.
            m = !card.aboveSourceKnown ? Match::Unknown : card.directlyAboveSource ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("otherAbility")) {
            // Another ability than the one resolving.
            m = card.isSource ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("inZoneStack")) {
            m = card.onStackZone ? Match::Yes : Match::No;
        } else if (isSourceProp(prop)) {
            // EffectSource is Forge's name for the card whose effect is resolving, the same card Self reads.
            m = card.isSource ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("EquippedBy") || prop == QLatin1String("EnchantedBy") ||
                   prop == QLatin1String("AttachedBy")) {
            m = card.sourceAttachedTo ? Match::Yes : Match::No;
        } else if (QString from; parseEnteredProp(prop, from, enteredNegated)) {
            // It entered its current zone this turn (from @p from when named).
            const bool held = card.enteredThisTurn && (from.isEmpty() || card.enteredFromZone == from);
            m = !card.enteredKnown ? Match::Unknown : (held != enteredNegated) ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("firstTurnControlled") ||
                   prop == QLatin1String("cameUnderControlSinceLastUpkeep")) {
            // Forge's word means the permanent came under its controller's control this turn (Erg Raiders: "unless
            // it came under your control this turn"), i.e. it has not been controlled since that player's most
            // recent turn began (CR 302.6, summoning sickness). Unknown where the server does not read the flag.
            // ECHO: `cameUnderControlSinceLastUpkeep` reads the controller's upkeep marks instead; only a recorded
            // stamp answers, an unknown fact is never "no echo due".
            if (prop != QLatin1String("firstTurnControlled")) {
                m = !card.cameUnderControlKnown        ? Match::Unknown
                    : card.cameUnderControlSinceUpkeep ? Match::Yes
                                                       : Match::No;
            } else {
                m = !card.controlledSinceTurnKnown  ? Match::Unknown
                    : card.controlledSinceTurnStart ? Match::No
                                                    : Match::Yes;
            }
        } else if (prop == QLatin1String("CastSaSource") || prop == QLatin1String("CastSaSource$CardManaCost")) {
            // The card is the resolving source itself, or (the `$CardManaCost` form) costs what it costs. Only
            // a caller that compared the card with the source can answer; elsewhere it is Unknown, never "every".
            const bool byCost = prop.endsWith(QLatin1String("$CardManaCost"));
            const bool known = byCost ? card.castSaSourceManaCostKnown : card.castSaSourceKnown;
            const bool holds = byCost ? card.castSaSourceManaCost : card.castSaSource;
            m = !known ? Match::Unknown : holds ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("attackedThisTurn") || prop == QLatin1String("!attackedThisTurn")) {
            m = !card.attackedKnown                                                      ? Match::Unknown
                : (card.attackedThisTurn == (prop == QLatin1String("attackedThisTurn"))) ? Match::Yes
                                                                                         : Match::No;
        } else if (prop == QLatin1String("attackedLastTurn") || prop == QLatin1String("!attackedLastTurn")) {
            // It attacked during its controller's own last turn, as the turn history kept it.
            m = !card.attackedLastTurnKnown                                              ? Match::Unknown
                : (card.attackedLastTurn == (prop == QLatin1String("attackedLastTurn"))) ? Match::Yes
                                                                                         : Match::No;
        } else if (prop.startsWith(QLatin1String("countersReceivedThisTurn_"))) {
            // The counters put on it this turn by the player the facts speak for.
            QString counterOp;
            QString counterKind;
            int counterNumber = 0;
            m = parseCountersReceivedProp(prop, counterOp, counterNumber, counterKind)
                    ? matchCountersReceived(card, counterOp, counterNumber, counterKind)
                    : Match::Unknown;
        } else if (prop == QLatin1String("faceDown") || prop == QLatin1String("!faceDown")) {
            // The permanent (or last-known card) is face down; unknown where the server didn't read
            // it.
            m = !card.faceDownKnown                                      ? Match::Unknown
                : (card.faceDown == (prop == QLatin1String("faceDown"))) ? Match::Yes
                                                                         : Match::No;
        } else if (prop == QLatin1String("faceUp") || prop == QLatin1String("!faceUp")) {
            // The same fact read the other way round: a card is face up when it is not face down.
            m = !card.faceDownKnown                                     ? Match::Unknown
                : (card.faceDown == (prop == QLatin1String("!faceUp"))) ? Match::Yes
                                                                        : Match::No;
        } else if (prop == QLatin1String("IsRingbearer") || prop == QLatin1String("!IsRingbearer")) {
            m = !card.ringbearerKnown                                            ? Match::Unknown
                : (card.isRingbearer == (prop == QLatin1String("IsRingbearer"))) ? Match::Yes
                                                                                 : Match::No;
        } else if (prop == QLatin1String("isDamaged") || prop == QLatin1String("!isDamaged")) {
            // Damage currently marked on it (the server fills dealtDamage from card->getDamage() > 0, so removed or
            // healed damage no longer counts; the same fact wasDealtDamageThisTurn reads).
            m = !card.dealtDamageKnown                                       ? Match::Unknown
                : (card.dealtDamage == (prop == QLatin1String("isDamaged"))) ? Match::Yes
                                                                             : Match::No;
        } else if (prop == QLatin1String("Damaged")) {
            // Forge's `Damaged`: damage is marked on the card (the same fact as `isDamaged`).
            m = !card.dealtDamageKnown ? Match::Unknown : card.dealtDamage ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("dealtDamagetoAny")) {
            // Damage the card dealt to any target since it became this object (the turn history's per-object record).
            m = card.dealtDamageEarlier || (card.dealtDamageByKnown && card.dealtDamageByThisTurn) ? Match::Yes
                : !card.dealtDamageByKnown || card.dealtDamageEarlierUnknown                       ? Match::Unknown
                                                                                                   : Match::No;
        } else if (prop == QLatin1String("Party")) {
            // A party card is a Cleric, Rogue, Warrior or Wizard (CR 700.5's party classes).
            m = Match::No;
            for (const char *partyClass : {"Cleric", "Rogue", "Warrior", "Wizard"}) {
                const Match t = hasType(card, QLatin1String(partyClass));
                if (t == Match::Yes) {
                    m = Match::Yes;
                    break;
                }
                if (t == Match::Unknown) {
                    m = Match::Unknown;
                }
            }
        } else if (prop == QLatin1String("IsSaddled")) {
            // Saddled is a designation that lasts until end of turn, the same turn-epoch record SaddledThisTurn reads.
            m = !card.saddledThisTurnKnown ? Match::Unknown : card.saddledThisTurn ? Match::Yes : Match::No;
        } else if (QString cmpOp; parsePowerVsToughness(prop, cmpOp)) {
            if (!card.powerKnown) { // powerKnown covers both power and toughness
                m = Match::Unknown;
            } else {
                const bool holds = cmpOp == QLatin1String("GE")   ? card.power >= card.toughness
                                   : cmpOp == QLatin1String("LE") ? card.power <= card.toughness
                                   : cmpOp == QLatin1String("LT") ? card.power < card.toughness
                                   : cmpOp == QLatin1String("GT") ? card.power > card.toughness
                                                                  : card.power == card.toughness;
                m = holds ? Match::Yes : Match::No;
            }
        } else if (prop == QLatin1String("equalPT")) {
            m = !card.powerKnown ? Match::Unknown : card.power == card.toughness ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("wasDealtNonCombatDamageThisTurn")) {
            // Noncombat damage dealt to it this turn, from the turn history's damage events (not marked damage).
            m = !card.wasDealtNonCombatDamageKnown ? Match::Unknown
                : card.wasDealtNonCombatDamage     ? Match::Yes
                                                   : Match::No;
        } else if (prop == QLatin1String("wasDealtDamageThisTurn")) {
            m = !card.dealtDamageKnown ? Match::Unknown : card.dealtDamage ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("dealtDamageThisTurn") || prop == QLatin1String("dealtDamageToYouThisTurn") ||
                   prop == QLatin1String("dealtDamageToOppThisTurn")) {
            // Damage the card dealt (not received), from the turn history's per-object record; the ToYou form narrows
            // it to damage dealt to the resolving player (a separate fact: a nested else-if here overflowed the
            // compiler's block depth).
            const bool toYou = prop == QLatin1String("dealtDamageToYouThisTurn");
            const bool toOpp = prop == QLatin1String("dealtDamageToOppThisTurn");
            const bool known = toYou   ? card.dealtDamageToYouKnown
                               : toOpp ? card.dealtDamageToOppKnown
                                       : card.dealtDamageByKnown;
            const bool dealt = toYou   ? card.dealtDamageToYou
                               : toOpp ? card.dealtDamageToOpp
                                       : card.dealtDamageByThisTurn;
            m = !known ? Match::Unknown : dealt ? Match::Yes : Match::No;
        } else if (bool toCreature = false, toPlayer = false, toYou = false;
                   parseDealtCombatDamageProp(prop, toCreature, toPlayer, toYou)) {
            // The combat part of the same record; the ` Creature` form asks whether it hit a creature,
            // ` Player` whether it hit any player and ` You` whether it hit the resolving player.
            const bool recordKnown = toCreature ? card.dealtCombatDamageToCreatureKnown
                                     : toPlayer ? card.dealtCombatDamageToPlayerKnown
                                     : toYou    ? card.dealtCombatDamageToYouKnown
                                                : card.dealtCombatDamageByKnown;
            const bool dealt = toCreature ? card.dealtCombatDamageToCreatureThisTurn
                               : toPlayer ? card.dealtCombatDamageToPlayerThisTurn
                               : toYou    ? card.dealtCombatDamageToYouThisTurn
                                          : card.dealtCombatDamageByThisTurn;
            m = !recordKnown ? Match::Unknown : dealt ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("dealtCombatDamagetoAny")) {
            m = card.dealtCombatDamageEarlier || (card.dealtCombatDamageByKnown && card.dealtCombatDamageByThisTurn)
                    ? Match::Yes
                : !card.dealtCombatDamageByKnown || card.dealtDamageEarlierUnknown ? Match::Unknown
                                                                                   : Match::No;
        } else if (prop == QLatin1String("equipped") || prop == QLatin1String("!equipped")) {
            m = !card.equippedKnown                                      ? Match::Unknown
                : (card.equipped == (prop == QLatin1String("equipped"))) ? Match::Yes
                                                                         : Match::No;
        } else if (prop == QLatin1String("enchanted") || prop == QLatin1String("!enchanted")) {
            m = !card.enchantedKnown                                       ? Match::Unknown
                : (card.enchanted == (prop == QLatin1String("enchanted"))) ? Match::Yes
                                                                           : Match::No;
        } else if (prop == QLatin1String("HasCounters") || prop == QLatin1String("!HasCounters")) {
            // Any counter of any kind: one counter the server tracks by name is certain; none is certain only when
            // every counter on the card is named.
            const bool any = !card.counters.isEmpty();
            const bool want = prop == QLatin1String("HasCounters");
            m = any                  ? (want ? Match::Yes : Match::No)
                : card.countersKnown ? (want ? Match::No : Match::Yes)
                                     : Match::Unknown;
        } else if (prop == QLatin1String("Paired")) {
            // Soulbond: the card is paired with another creature. Only a recorded pair is certain.
            m = card.paired ? Match::Yes : Match::Unknown;
        } else if (prop == QLatin1String("PairedWith")) {
            // The card is paired with the selector's source (its partner).
            m = card.pairedWithSource ? Match::Yes : Match::Unknown;
        } else if (parseChosenModeProp(prop, chosenMode)) {
            m = !card.sourceChosenModeKnown           ? Match::Unknown
                : card.sourceChosenMode.isEmpty()     ? Match::No
                : card.sourceChosenMode == chosenMode ? Match::Yes
                                                      : Match::No;
        } else if (prop == QLatin1String("IsMonstrous")) {
            m = !card.monstrousKnown ? Match::Unknown : card.monstrous ? Match::Yes : Match::No;
        } else if (!attachedToWord(prop).isEmpty()) {
            // Not attached (or attached to a player) is a firm No; the host is read from its own facts, never
            // recursively.
            const QString word = attachedToWord(prop);
            if (!card.attachedKnown) {
                m = Match::Unknown;
            } else if (!card.attached) {
                m = Match::No;
            } else if (word == QLatin1String("Permanent") || word == QLatin1String("Card")) {
                m = Match::Yes; // a card attached to a permanent: the host is on the battlefield
            } else if (!card.attachedToTypesKnown) {
                m = Match::Unknown;
            } else {
                CardFacts host;
                host.typesKnown = true;
                host.types = card.attachedToTypes;
                host.changeling = card.attachedToChangeling;
                host.typesMutable = card.typesMutable;
                m = hasType(host, word);
            }
        } else if (prop == QLatin1String("Attached") || prop == QLatin1String("!Attached") ||
                   prop == QLatin1String("AttachedHere")) {
            // `AttachedHere` is written only by a per-affected `AffectedX` count (pt_static): attached to the card
            // counted for. One branch for all three: MSVC limits how long this chain may get.
            const bool here = prop == QLatin1String("AttachedHere");
            m = here                  ? (card.attachedToSource ? Match::Yes : Match::No)
                : !card.attachedKnown ? Match::Unknown
                : (card.attached == (prop == QLatin1String("Attached"))) ? Match::Yes
                                                                         : Match::No;
        } else if (prop == QLatin1String("FortifiedBy") || prop == QLatin1String("!FortifiedBy")) {
            m = matchFortifiedBy(card);
            if (prop.startsWith(QLatin1Char('!')) && m != Match::Unknown) {
                m = m == Match::Yes ? Match::No : Match::Yes;
            }
        } else if (prop == QLatin1String("CanEnchantSource")) {
            // An Aura/Equipment that may be attached to the source: its Enchant/Equip restriction against the
            // source's facts.
            m = card.sourceFacts ? canAttach(card, *card.sourceFacts) : Match::Unknown;
        } else if (prop == QLatin1String("CanBeEnchantedBy")) {
            // The source may be attached to this card: the source's Enchant/Equip restriction against these facts.
            m = card.sourceFacts ? canAttach(*card.sourceFacts, card) : Match::Unknown;
        } else if (prop == QLatin1String("CanEnchantEquippedBy")) {
            // The source is attached to this card's host: the restriction against the source's host.
            m = card.sourceFacts && card.sourceFacts->attachedToFacts
                    ? canAttach(card, *card.sourceFacts->attachedToFacts)
                    : Match::Unknown;
        } else if (prop == QLatin1String("EquippedByEnchanted")) {
            m = matchEquippedByEnchanted(card);
        } else if (QString attachKeyword, attachNested; parseAttachmentProp(prop, attachKeyword, attachNested)) {
            m = attachKeyword == QLatin1String("AttachedTo")
                    ? matchAttachedTo(attachNested, card, pre)
                    : matchAttachedCards(attachKeyword, attachNested, card, pre);
        } else if (prop == QLatin1String("!EquippedBy") || prop == QLatin1String("!EnchantedBy") ||
                   prop == QLatin1String("!AttachedBy")) {
            m = card.sourceAttachedTo ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("tapped")) {
            m = card.tapped ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("untapped")) {
            m = card.tapped ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("DefenderCtrl")) {
            m = !card.defenderKnown ? Match::Unknown : card.defenderCtrl ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("attacking")) {
            m = card.attacking ? Match::Yes : Match::No;
        } else if (parseAttackedThisCombatCount(prop, attackedCombatOp, attackedCombatCount)) {
            // A card that is not attacking is not part of the combat; without the history the
            // count is unknown, never zero.
            m = !card.attacking                       ? Match::No
                : card.combat.attackersThisCombat < 0 ? Match::Unknown
                : compareNumbers(attackedCombatOp, card.combat.attackersThisCombat, attackedCombatCount) ? Match::Yes
                                                                                                         : Match::No;
        } else if (prop == QLatin1String("attackedThisCombat")) {
            // The combat state still lists the attacker through the end of combat step (before it is reset).
            m = card.attacking ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedThisCombat")) {
            m = !card.blockingKnown ? Match::Unknown : card.blocking ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("unblocked")) {
            m = !card.unblockedKnown ? Match::Unknown : card.unblocked ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blocked")) {
            m = !card.blockedKnown ? Match::Unknown : card.blocked ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockingSource") || prop == QLatin1String("blockingSelf")) {
            // blockingSelf is the same reference with the source as the blocked card.
            m = !card.blockingSourceKnown ? Match::Unknown : card.blockingSource ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedBySource") || prop == QLatin1String("blockedBySourceLKI")) {
            // The LKI form reads the same combat entry; a source that left the battlefield leaves it unknown.
            m = !card.blockedBySourceKnown ? Match::Unknown : card.blockedBySource ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedThisTurn") || prop == QLatin1String("turnedFaceUpThisTurn")) {
            // turnedFaceUpThisTurn: the turn history's face-up record, the same shape as the block record.
            const bool faceUp = prop == QLatin1String("turnedFaceUpThisTurn");
            const bool known = faceUp ? card.turnedFaceUpKnown : card.blockedThisTurnKnown;
            const bool holds = faceUp ? card.turnedFaceUp : card.blockedThisTurn;
            m = !known ? Match::Unknown : holds ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedOrBeenBlockedSinceYourLastUpkeep")) {
            m = !card.blockedSinceUpkeepKnown          ? Match::Unknown
                : card.blockedOrBeenBlockedSinceUpkeep ? Match::Yes
                                                       : Match::No;
        } else if (prop == QLatin1String("blockingRemembered")) {
            m = !card.blockingRememberedKnown ? Match::Unknown : card.blockingRemembered ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedRemembered")) {
            m = !card.blockedRememberedKnown ? Match::Unknown : card.blockedRemembered ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedByRemembered") || prop == QLatin1String("isBlockedByRemembered") ||
                   prop == QLatin1String("DefenderCtrlForRemembered")) {
            // DefenderCtrlForRemembered is the same shape: a remembered card relation. It is Yes when the
            // remembered attacker attacks the player controlling this card, read from the attack's defender.
            const bool defender = prop == QLatin1String("DefenderCtrlForRemembered");
            const bool known = defender ? card.combat.rememberedDefenderCtrlKnown : card.blockedByRememberedKnown;
            const bool value = defender ? card.combat.rememberedDefenderCtrl : card.blockedByRemembered;
            m = !known ? Match::Unknown : value ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockingTriggeredAttacker")) {
            m = !card.blockingTriggeredAttackerKnown ? Match::Unknown
                : card.blockingTriggeredAttacker     ? Match::Yes
                                                     : Match::No;
        } else if (prop == QLatin1String("attackingYou") || prop == QLatin1String("!attackingYou")) {
            const bool at = card.attackingYou && !(card.attackingYouIsDirect && card.attackingYourPermanent);
            m = !card.attackingYouKnown                    ? Match::Unknown
                : at == !prop.startsWith(QLatin1Char('!')) ? Match::Yes
                                                           : Match::No;
        } else if (prop == QLatin1String("!attacking")) {
            // The negation of the plain property: a card that is not attacking, never "everything" when unread.
            m = card.attacking ? Match::No : Match::Yes;
        } else if (parseAttackingPlayerProp(prop, attackingWho, attackingNegated)) {
            // `attacking <player spec>` (the plain form above); parse() accepted only the forms facts
            // name.
            const Match attack = attackingPlayerMatch(attackingWho, card);
            m = attackingNegated ? detail::negateMatch(attack) : attack;
        } else if (prop == QLatin1String("attackingYouOrYourPW")) {
            // The attack on you or on a planeswalker/battle you control: the live fact.
            m = !card.attackingYouKnown ? Match::Unknown : card.attackingYou ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("attackingYouOrYourPWLKI")) {
            // The LKI spelling: remembers an attack even after the creature left combat.
            m = !card.attackingYouLkiKnown ? Match::Unknown : card.attackingYouLki ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockingCreatureYouCtrl")) {
            m = !card.combat.blockingYouCtrlKnown ? Match::Unknown
                : card.combat.blockingYouCtrl     ? Match::Yes
                                                  : Match::No;
        } else if (prop == QLatin1String("blockingEnchanted") || prop == QLatin1String("blockingEquipped")) {
            m = !card.combat.blockingAttachedSourceKnown ? Match::Unknown
                : card.combat.blockingAttachedSource     ? Match::Yes
                                                         : Match::No;
        } else if (prop == QLatin1String("IsGoaded")) {
            m = !card.combat.goadedKnown ? Match::Unknown : card.combat.goaded ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("enlisted") || prop == QLatin1String("enlistedThisCombat")) {
            m = !card.combat.enlistedKnown ? Match::Unknown : card.combat.enlistedThisCombat ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("attackersBandedWith")) {
            m = !card.combat.bandedWithSourceKnown ? Match::Unknown
                : card.combat.bandedWithSource     ? Match::Yes
                                                   : Match::No;
        } else if (prop == QLatin1String("hadToAttackThisCombat")) {
            m = !card.combat.hadToAttackKnown       ? Match::Unknown
                : card.combat.hadToAttackThisCombat ? Match::Yes
                                                    : Match::No;
        } else if (prop == QLatin1String("TriggeredAttackers")) {
            m = !card.combat.triggeredAttackersKnown ? Match::Unknown
                : card.combat.isTriggeredAttacker    ? Match::Yes
                                                     : Match::No;
        } else if (prop == QLatin1String("NotDefinedTriggeredAttackers")) {
            m = !card.combat.triggeredAttackersKnown ? Match::Unknown
                : card.combat.isTriggeredAttacker    ? Match::No
                                                     : Match::Yes;
        } else if (prop == QLatin1String("attackedYouThisTurn")) {
            m = !card.combat.attackedYouThisTurnKnown ? Match::Unknown
                : card.combat.attackedYouThisTurn     ? Match::Yes
                                                      : Match::No;
        } else if (prop == QLatin1String("blockedBySourceThisTurn")) {
            // The same source-relative block as blockedBySource; the turn-long form keeps no other record.
            m = !card.blockedBySourceKnown ? Match::Unknown : card.blockedBySource ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("blockedByThisTurn")) {
            m = !card.blockedThisTurnKnown ? Match::Unknown : card.blockedThisTurn ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("gotBlockedThisTurn")) {
            // An attacker blockers were declared for (blocked stays set when they leave, CR 509.1h).
            m = !card.blockedKnown ? Match::Unknown : card.blocked ? Match::Yes : Match::No;
        } else if (QString nested; parseCombatValidProp(prop, nested)) {
            m = matchBlockPartners(prop, nested, card, pre);
        } else if (prop == QLatin1String("attackingSame") || prop == QLatin1String("attackedBattleThisTurn") ||
                   prop == QLatin1String("attackingBattle")) {
            m = matchAttackRecord(prop, card);
        } else if (prop == QLatin1String("blocking")) {
            m = !card.blockingKnown ? Match::Unknown : card.blocking ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("IsCommander")) {
            m = !card.commanderKnown ? Match::Unknown : card.isCommander ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("IsNotCommander")) {
            m = !card.commanderKnown ? Match::Unknown : card.isCommander ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("ChosenType")) {
            // The card has the type its source chose; with nothing chosen it matches nothing.
            m = !card.sourceChosenKnown           ? Match::Unknown
                : card.sourceChosenType.isEmpty() ? Match::No
                                                  : hasType(card, card.sourceChosenType);
        } else if (prop == QLatin1String("IsNotChosenType")) {
            // The card lacks the type its source chose. With nothing chosen (or no source to read) it is unknown, not
            // a match: "not the chosen type" must never read as "every creature" when the choice was never made.
            if (!card.sourceChosenKnown || card.sourceChosenType.isEmpty()) {
                m = Match::Unknown;
            } else {
                const Match has = hasType(card, card.sourceChosenType);
                m = has == Match::Unknown ? Match::Unknown : has == Match::Yes ? Match::No : Match::Yes;
            }
        } else if (prop == QLatin1String("ChosenColor")) {
            // The card is of the colour its source chose; with nothing chosen it matches nothing.
            m = !card.sourceChosenKnown                                             ? Match::Unknown
                : card.sourceChosenColor.isEmpty()                                  ? Match::No
                : !card.colorsKnown                                                 ? Match::Unknown
                : card.colors.contains(card.sourceChosenColor, Qt::CaseInsensitive) ? Match::Yes
                                                                                    : Match::No;
        } else if (prop == QLatin1String("NamedCard")) {
            // The card bears the name its source stored; with nothing named it matches nothing, and with no source
            // to read it stays Unknown (never "every card").
            if (!card.sourceChosenKnown) {
                m = Match::Unknown;
            } else if (card.sourceChosenName.isEmpty()) {
                m = Match::No;
            } else {
                // Double agenda: the card bears any one of the stored names.
                m = namedMatch(card, card.sourceChosenName);
                for (const QString &other : card.sourceChosenNames) {
                    if (m == Match::Yes) {
                        break;
                    }
                    const Match more = namedMatch(card, other);
                    if (more != Match::No) {
                        m = more;
                    }
                }
            }
        } else if (prop == QLatin1String("ChosenCard") || prop == QLatin1String("ChosenCardStrict")) {
            // `ChosenCardStrict` is the identity test: the card itself, not another card with its name.
            m = !card.chosenCardKnown ? Match::Unknown : card.isChosenCard ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("!ChosenCard") || prop == QLatin1String("nonChosenCard")) {
            m = !card.chosenCardKnown ? Match::Unknown : card.isChosenCard ? Match::No : Match::Yes;
        } else if (prop == QLatin1String("ChosenCtrl")) {
            // Controlled by the player an earlier ChoosePlayer picked (the same fact as `ControlledBy
            // ChosenPlayer`).
            m = !card.chosenPlayerKnown ? Match::Unknown : card.controlledByChosenPlayer ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("DrawnThisTurn")) {
            m = !card.drawnKnown ? Match::Unknown : card.drawnThisTurn ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("suspended")) {
            // Face up in exile with a time counter (the server's representation of suspend).
            m = !card.suspendedKnown ? Match::Unknown : card.suspended ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("AdventureCard")) {
            m = !card.adventureCardKnown ? Match::Unknown : card.adventureCard ? Match::Yes : Match::No;
        } else if (prop == QLatin1String("ThisTurnEnteredYourHand")) {
            m = !card.enteredYourHandKnown ? Match::Unknown : card.enteredYourHand ? Match::Yes : Match::No;
        } else {
            m = matchPropRest(prop, card, boundX, pre);
        }
        return m;
    }
}

static Match matchPropRest(const QString &prop,
                           const CardFacts &card,
                           const std::optional<int> &boundX,
                           const QList<PrecompiledNested> *pre)
{
    // Combat-alone properties handled here to avoid exceeding MSVC's nesting depth in matchProp.
    if (prop == QLatin1String("MostProminentCreatureTypeInLibrary")) {
        // The card has one of the creature subtypes tied for the most creature cards in the library searched.
        if (!card.libraryCreatureTypesKnown || !card.typesKnown) {
            return Match::Unknown;
        }
        if (card.changeling) {
            // Every creature type (CR 702.73a): it has a prominent type whenever the library has one.
            return card.libraryProminentCreatureTypes.isEmpty() ? Match::No : Match::Yes;
        }
        for (const QString &word : card.types) {
            if (card.libraryProminentCreatureTypes.contains(word, Qt::CaseInsensitive)) {
                return Match::Yes;
            }
        }
        return Match::No;
    }
    if (prop == QLatin1String("attackingAlone")) {
        return !card.combat.attackingAloneKnown ? Match::Unknown : card.combat.attackingAlone ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("blockingAlone")) {
        return !card.combat.blockingAloneKnown ? Match::Unknown : card.combat.blockingAlone ? Match::Yes : Match::No;
    }

    Match m = Match::Unknown;
    int manaFromFact = 0;
    int manaFromAtLeast = 0;
    if (parseManaFromProp(prop, manaFromFact, manaFromAtLeast)) {
        m = manaFromMatch(manaFromFact, manaFromAtLeast, card);
    } else if (const QString kind = altCostKindWord(prop); !kind.isEmpty()) {
        m = altCostKindMatch(kind, card);
    } else if (prop == QLatin1String("prowled") || prop == QLatin1String("sneaked") ||
               prop == QLatin1String("spectacle")) {
        m = altCostKindMatch(prop == QLatin1String("prowled")   ? QStringLiteral("Prowl")
                             : prop == QLatin1String("sneaked") ? QStringLiteral("Sneak")
                                                                : QStringLiteral("Spectacle"),
                             card);
    } else if (prop == QLatin1String("Teamwork")) {
        // Whether the teamwork additional cost was paid. The server never offers it, so a cast it
        // saw was not cast that way; a manual cast leaves no record.
        m = flagMatch(card.teamworkKnown, card.teamwork);
    } else if (prop == QLatin1String("bargained")) {
        m = flagMatch(card.bargainedKnown, card.bargained);
    } else if (prop == QLatin1String("escaped")) {
        // CR 702.138b: cast from a graveyard with an escape ability.
        m = flagMatch(card.escapedKnown, card.escaped);
    } else if (prop == QLatin1String("surged")) {
        m = flagMatch(card.surgedKnown, card.surged);
    } else if (prop == QLatin1String("IsSolved")) {
        m = flagMatch(card.solvedKnown, card.solved);
    } else if (prop == QLatin1String("exertedThisTurn") || prop == QLatin1String("notExertedThisTurn")) {
        // Forge writes the negative form on Combat Celebrant; the mark is spent at the next untap.
        m = flagMatch(card.exertedKnown, prop == QLatin1String("exertedThisTurn") ? card.exerted : !card.exerted);
    } else if (prop == QLatin1String("SecondSpellCastThisTurn")) {
        m = !card.castNumberThisTurnKnown ? Match::Unknown : card.castNumberThisTurn == 2 ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("CrewedThisTurn")) {
        m = !card.crewedThisTurnKnown ? Match::Unknown : card.crewedThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("SaddledThisTurn")) {
        m = !card.saddledThisTurnKnown ? Match::Unknown : card.saddledThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("harnessed")) {
        m = !card.harnessedKnown ? Match::Unknown : card.harnessed ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("tributeDeclined")) {
        m = !card.tributeDeclinedKnown ? Match::Unknown : card.tributeDeclined ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("HasDevoured")) {
        // The permanent devoured at least one creature as it entered (Devour, CR 702.82); a manual devour is unknown.
        m = !card.hasDevouredKnown ? Match::Unknown : card.hasDevoured ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("FullyUnlocked")) {
        m = !card.fullyUnlockedKnown ? Match::Unknown : card.fullyUnlocked ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("IsSuspected")) {
        m = !card.suspectedKnown ? Match::Unknown : card.isSuspected ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("foretold")) {
        m = !card.foretoldKnown ? Match::Unknown : card.foretold ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("prepared") || prop == QLatin1String("IsPrepared")) {
        m = !card.preparedKnown ? Match::Unknown : card.prepared ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("TopLibrary")) {
        // The top card of its library (the first card the server keeps there); elsewhere a firm No.
        m = card.zoneName.isEmpty()                           ? Match::Unknown
            : card.zoneName != QLatin1String(ZoneNames::DECK) ? Match::No
            : !card.topOfZoneKnown                            ? Match::Unknown
            : card.isTopOfZone                                ? Match::Yes
                                                              : Match::No;
    } else if (prop == QLatin1String("TopGraveyard")) {
        // The top card of its graveyard (the last card the server keeps there).
        m = card.zoneName.isEmpty()                            ? Match::Unknown
            : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
            : !card.topOfZoneKnown                             ? Match::Unknown
            : card.isTopOfZone                                 ? Match::Yes
                                                               : Match::No;
    } else if (int depth = 0; parseTopGraveyardDepthProp(prop, depth)) {
        // One of the top N cards of its graveyard; elsewhere a firm No.
        m = card.zoneName.isEmpty()                            ? Match::Unknown
            : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
            : card.graveyardDepth < 0                          ? Match::Unknown
            : card.graveyardDepth < depth                      ? Match::Yes
                                                               : Match::No;
    } else if (prop == QLatin1String("EquippedByTargeted")) {
        m = !card.equippedByTargetedKnown ? Match::Unknown : card.equippedByTargeted ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("TopGraveyardCreature")) {
        // The topmost creature card of its graveyard (the first one the server keeps there; noncreature cards above
        // it do not count).
        m = card.zoneName.isEmpty()                            ? Match::Unknown
            : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
            : !card.topCreatureKnown                           ? Match::Unknown
            : card.isTopCreatureOfZone                         ? hasType(card, QStringLiteral("Creature"))
                                                               : Match::No;
    } else if (prop == QLatin1String("BottomLibrary") || prop == QLatin1String("BottomGraveyard")) {
        // The last card of its library / graveyard (the server keeps a library top first, and inserts into a
        // graveyard at the front, so the bottom is the last card of both); elsewhere a firm No.
        const QString want = prop == QLatin1String("BottomLibrary") ? QString::fromLatin1(ZoneNames::DECK)
                                                                    : QString::fromLatin1(ZoneNames::GRAVE);
        m = card.zoneName.isEmpty()   ? Match::Unknown
            : card.zoneName != want   ? Match::No
            : !card.bottomOfZoneKnown ? Match::Unknown
            : card.isBottomOfZone     ? Match::Yes
                                      : Match::No;
    } else if (QString edgeZone, edgeType; parseEdgeTypeProp(prop, edgeZone, edgeType)) {
        // `TopLibrary_Creature` / `BottomLibrary_Creature`: that card of the zone edge, if it is a creature.
        const QString want = edgeZone.endsWith(QLatin1String("Library")) ? QString::fromLatin1(ZoneNames::DECK)
                                                                         : QString::fromLatin1(ZoneNames::GRAVE);
        const bool atTop = edgeZone.startsWith(QLatin1String("Top"));
        const bool known = atTop ? card.topOfZoneKnown : card.bottomOfZoneKnown;
        const bool atEdge = atTop ? card.isTopOfZone : card.isBottomOfZone;
        const Match onEdge = card.zoneName.isEmpty() ? Match::Unknown
                             : card.zoneName != want ? Match::No
                             : !known                ? Match::Unknown
                             : atEdge                ? Match::Yes
                                                     : Match::No;
        m = both(onEdge, hasType(card, edgeType));
    } else if (prop == QLatin1String("inZoneHand") || prop == QLatin1String("inZoneGraveyard") ||
               prop == QLatin1String("inZoneExile") || prop == QLatin1String("inZoneLibrary") ||
               // `inRealZoneHand` / `inRealZoneExile`: the same zone tests (the "real zone" wording only tells a
               // spell on the stack from the card it becomes, which neither hand nor exile has here).
               prop == QLatin1String("inRealZoneHand") || prop == QLatin1String("inRealZoneExile")) {
        // The zone the caller read for the card (`hand`, `grave`, `rfg`, `deck`); unknown where it was not read.
        const QString want = prop == QLatin1String("inZoneHand") || prop == QLatin1String("inRealZoneHand")
                                 ? QString::fromLatin1(ZoneNames::HAND)
                             : prop == QLatin1String("inZoneGraveyard") ? QString::fromLatin1(ZoneNames::GRAVE)
                             : prop == QLatin1String("inZoneLibrary")   ? QString::fromLatin1(ZoneNames::DECK)
                                                                        : QString::fromLatin1(ZoneNames::EXILE);
        m = card.zoneName.isEmpty() ? Match::Unknown : card.zoneName == want ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("inZoneBattlefield")) {
        // On the battlefield: neither on the stack nor counted from a graveyard / hand (see `Permanent`).
        m = (!card.onStackZone && !card.offBattlefield) ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("IsRemembered") || prop == QLatin1String("Remembered") ||
               prop == QLatin1String("IsTriggerRemembered")) {
        m = !card.rememberedKnown ? Match::Unknown : card.isRemembered ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("!IsRemembered")) {
        m = !card.rememberedKnown ? Match::Unknown : card.isRemembered ? Match::No : Match::Yes;
    } else if (prop == QLatin1String("TriggeredCards")) {
        // One of the ChangesZoneAll batch cards the trigger matched; unanswerable outside such a trigger.
        m = !card.triggeredCardsKnown ? Match::Unknown : card.isTriggeredCardsMember ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("NotDefinedTriggeredCard")) {
        // `NotDefined$ TriggeredCard`: any card but the trigger's card; unanswerable outside a trigger.
        m = detail::negateMatch(matchTriggerObject(card, TriggerObject::Card));
    } else if (prop == QLatin1String("NotDefinedTriggeredTarget")) {
        m = detail::negateMatch(matchTriggerObject(card, TriggerObject::Target));
    } else if (prop == QLatin1String("NotDefinedTriggeredAttacker")) {
        m = detail::negateMatch(matchTriggerObject(card, TriggerObject::Attacker));
    } else if (prop == QLatin1String("IsImprinted")) {
        m = !card.imprintedKnown ? Match::Unknown : card.isImprinted ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("!IsImprinted")) {
        m = !card.imprintedKnown ? Match::Unknown : card.isImprinted ? Match::No : Match::Yes;
    } else if (prop == QLatin1String("ExiledWithSource") || prop == QLatin1String("ExiledWithSourceLKI") ||
               prop == QLatin1String("ExiledWithEffectSource")) {
        // The LKI and effect-source spellings read the same record as the plain form.
        m = !card.exiledWithSourceKnown ? Match::Unknown : card.exiledWithSource ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("!ExiledWithSource") || prop == QLatin1String("!ExiledWithSourceLKI") ||
               prop == QLatin1String("!ExiledWithEffectSource")) {
        m = !card.exiledWithSourceKnown ? Match::Unknown : card.exiledWithSource ? Match::No : Match::Yes;
    } else if (prop == QLatin1String("HauntedBy")) {
        // The card is haunted by the source (the exiled card watching it).
        m = !card.hauntedBySourceKnown ? Match::Unknown : card.hauntedBySource ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("!HauntedBy")) {
        m = !card.hauntedBySourceKnown ? Match::Unknown : card.hauntedBySource ? Match::No : Match::Yes;
    } else if (prop == QLatin1String("ExiledByYou")) {
        m = !card.exiledByYouKnown ? Match::Unknown : card.exiledByYou ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("surveilledThisTurn")) {
        m = !card.surveilledKnown ? Match::Unknown : card.surveilledThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("DoubleFaced")) {
        m = !card.doubleFacedKnown ? Match::Unknown : card.doubleFaced ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("Transformed")) {
        m = !card.transformedKnown ? Match::Unknown : card.transformed ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("NoAbilities")) {
        m = !card.noAbilitiesKnown ? Match::Unknown : card.noAbilities ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("IsRenowned")) {
        m = !card.renownedKnown ? Match::Unknown : card.renowned ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("milledThisTurn")) {
        m = !card.milledThisTurnKnown ? Match::Unknown : card.milledThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("DiscardedThisTurn")) {
        // Read from the turn history's discard record, like DrawnThisTurn.
        m = !card.discardedThisTurnKnown ? Match::Unknown : card.discardedThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("inRealZoneBattlefield")) {
        // The card is really on the battlefield now, not a last-known copy or a card counted from another zone. The
        // zone the card is in settles it; without one, the stack/off-battlefield flags stand in.
        m = !card.zoneName.isEmpty() ? (card.zoneName == QLatin1String(ZoneNames::TABLE) ? Match::Yes : Match::No)
            : (!card.onStackZone && !card.offBattlefield) ? Match::Yes
                                                          : Match::No;
    } else if (prop == QLatin1String("inRealZoneGraveyard")) {
        // The card is really in a graveyard now (not a last-known copy counted from another zone).
        m = card.zoneName.isEmpty()                            ? Match::Unknown
            : card.zoneName == QLatin1String(ZoneNames::GRAVE) ? Match::Yes
                                                               : Match::No;
    } else if (prop == QLatin1String("nonToken") || prop == QLatin1String("!token")) {
        m = !card.tokenKnown ? Match::Unknown : card.isToken ? Match::No : Match::Yes;
    } else if (prop == QLatin1String("copiedSpell")) {
        m = !card.copiedSpellKnown ? Match::Unknown : card.copiedSpell ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("nonCopiedSpell")) {
        m = !card.copiedSpellKnown ? Match::Unknown : card.copiedSpell ? Match::No : Match::Yes;
    } else if (prop == QLatin1String("kicked") || prop == QLatin1String("Kicked")) {
        // Forge spells the same cast flag `Card.kicked` and `Spell.Kicked`.
        m = !card.kickedKnown ? Match::Unknown : card.kicked ? Match::Yes : Match::No;
    } else if (int kickCount = 0; parseKickedCountProp(prop, kickCount)) {
        // Forge's `kicked <n>` asks whether the n-th kicker was paid; the server records only how
        // many were, so it reads the count as "at least n" (what multikicker means) and says No below that.
        m = !card.kickedKnown ? Match::Unknown : card.timesKicked >= kickCount ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("madness")) {
        m = !card.madnessKnown ? Match::Unknown : card.madness ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("PromisedGift")) {
        m = !card.promisedGiftKnown ? Match::Unknown : card.promisedGift ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("IsUnearthed")) {
        m = !card.unearthedKnown ? Match::Unknown : card.unearthed ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("ThisTurnCast")) {
        m = !card.castThisTurnKnown ? Match::Unknown : card.castThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("activated")) {
        m = !card.activatedKnown ? Match::Unknown : card.activatedThisTurn ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("blitzed")) {
        m = !card.blitzedKnown ? Match::Unknown : card.blitzed ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("impended")) {
        m = !card.impendedKnown ? Match::Unknown : card.impended ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("dashed")) {
        m = !card.dashedKnown ? Match::Unknown : card.dashed ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("warped")) {
        m = !card.warpedKnown ? Match::Unknown : card.warped ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("webSlinged")) {
        m = !card.webSlingedKnown ? Match::Unknown : card.webSlinged ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("extraCostRepeated")) {
        m = !card.extraCostRepeatedKnown ? Match::Unknown : card.extraCostRepeated ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("evoked")) {
        m = !card.evokedKnown ? Match::Unknown : card.evoked ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("wasCastFromHand")) {
        m = !card.castFromKnown                                   ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::HAND) ? Match::Yes
                                                                  : Match::No;
    } else if (prop == QLatin1String("wasCastFromYourHand") || prop == QLatin1String("wasCastFromYourHandByYou")) {
        // A spell comes out of the caster's own hand, so "your hand" and "by you" are the one test: you cast it
        // from hand.
        m = !card.castFromKnown                                                      ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::HAND) && card.youControl ? Match::Yes
                                                                                     : Match::No;
    } else if (prop == QLatin1String("!wasCastFromYourHand")) {
        // Not cast from your hand. A card the server never saw cast (castFromKnown false) is Unknown, not "not cast
        // from hand": the same rule as the positive form.
        m = !card.castFromKnown                                                      ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::HAND) && card.youControl ? Match::No
                                                                                     : Match::Yes;
    } else if (prop == QLatin1String("wasCastFromExile")) {
        m = !card.castFromKnown                                    ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::EXILE) ? Match::Yes
                                                                   : Match::No;
    } else if (prop == QLatin1String("wasCastFromGraveyard")) {
        m = !card.castFromKnown                                    ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::GRAVE) ? Match::Yes
                                                                   : Match::No;
    } else if (prop == QLatin1String("wasCast")) {
        // The spell was cast from anywhere. Unknown for a card the server never saw cast: it
        // might be a permanent put onto the battlefield, so "not cast" cannot be said.
        m = card.castFromKnown ? Match::Yes : Match::Unknown;
    } else if (prop == QLatin1String("wasCastByYou")) {
        // The caster is the spell's controller (as for wasCastFromYourHandByYou).
        m = !card.castFromKnown ? Match::Unknown : card.youControl ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("wasCastFromYourGraveyard") ||
               prop == QLatin1String("wasCastFromYourGraveyardByYou")) {
        m = !card.castFromKnown                                                       ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::GRAVE) && card.youControl ? Match::Yes
                                                                                      : Match::No;
    } else if (prop == QLatin1String("wasCastFromGraveyardByYou")) {
        // From any graveyard, cast by the source's controller (the spell's controller is its caster).
        m = !card.castFromKnown                                                       ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::GRAVE) && card.youControl ? Match::Yes
                                                                                      : Match::No;
    } else if (prop == QLatin1String("wasCastFromTheirHand")) {
        // Cast from the caster's own hand. A spell leaves its caster's hand (or another player's, which the
        // cast record does not tell apart), so this is the hand test without the "you" half.
        m = !card.castFromKnown                                   ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::HAND) ? Match::Yes
                                                                  : Match::No;
    } else if (prop == QLatin1String("wasCastFromYourLibrary")) {
        m = !card.castFromKnown                                                      ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::DECK) && card.youControl ? Match::Yes
                                                                                     : Match::No;
    } else if (prop == QLatin1String("wasCastFromCommand")) {
        m = !card.castFromKnown                                      ? Match::Unknown
            : card.castFromZone == QLatin1String(ZoneNames::COMMAND) ? Match::Yes
                                                                     : Match::No;
    } else if (prop == QLatin1String("hasXCost")) {
        // An X shard in the printed mana cost; Unknown when the server can't say what the cost is.
        m = !card.manaCostKnown ? Match::Unknown : ManaCost::parse(card.manaCost).xCount() > 0 ? Match::Yes : Match::No;
    } else if (int generic = 0; parseManaCostProp(prop, generic)) {
        // The printed mana cost is exactly {N}; Unknown when the server can't say what the cost is.
        m = !card.manaCostKnown ? Match::Unknown : manaCostIsExactly(card.manaCost, generic) ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("token")) {
        m = !card.tokenKnown ? Match::Unknown : card.isToken ? Match::Yes : Match::No;
    } else if (prop == QLatin1String("Historic")) {
        // Legendary, an artifact, or a Saga (CR 700.6).
        m = Match::No;
        for (const char *word : {"Legendary", "Artifact", "Saga"}) {
            const Match t = hasType(card, QLatin1String(word));
            if (t == Match::Yes) {
                m = Match::Yes;
                break;
            }
            if (t == Match::Unknown) {
                m = Match::Unknown;
            }
        }
    } else if (prop == QLatin1String("Outlaw")) {
        m = outlawMatch(card);
    } else if (prop == QLatin1String("nonOutlaw")) {
        m = detail::negateMatch(outlawMatch(card));
    } else if (prop == QLatin1String("Permanent")) {
        m = permanentPropMatch(card);
    } else if (prop == QLatin1String("nonPermanent")) {
        m = detail::negateMatch(permanentPropMatch(card));
    } else if (prop == QLatin1String("hasABasicLandType")) {
        // Has at least one basic land type (Plains, Island, Swamp, Mountain or Forest), whatever its card types.
        m = Match::No;
        for (const char *basic : {"Plains", "Island", "Swamp", "Mountain", "Forest"}) {
            const Match t = hasType(card, QLatin1String(basic));
            if (t == Match::Yes) {
                m = Match::Yes;
                break;
            }
            if (t == Match::Unknown) {
                m = Match::Unknown;
            }
        }
    } else if (prop == QLatin1String("hasANonBasicLandType")) {
        // Has at least one land type that is not a basic one (Gate, Desert, Urza's, ...), whatever its card types.
        // A static may have added or removed land types (typesMutable), so the type line can't be trusted then - the
        // same rule hasType follows for hasABasicLandType.
        if (card.typesMutable) {
            m = Match::Unknown;
        } else {
            m = Match::No;
            for (const QString &type : card.types) {
                if (subtypeOwner(type) == QLatin1String("Land") && type != QLatin1String("Plains") &&
                    type != QLatin1String("Island") && type != QLatin1String("Swamp") &&
                    type != QLatin1String("Mountain") && type != QLatin1String("Forest")) {
                    m = Match::Yes;
                    break;
                }
            }
            if (m == Match::No && !card.typesKnown) {
                m = Match::Unknown; // the type line is unreadable: a land type may be hidden
            }
        }
    } else if (QString stat, keyword; true) {
        bool flag = false;
        bool isX = false;
        int number = 0;
        QString numOp;
        QString rhsStat;
        if (QString manaOp; parseManaSpentProp(prop, manaOp, number)) {
            // The mana spent to cast the card, summed over the per-colour counts; unknown where no payment was
            // recorded.
            if (card.manaSpent.isEmpty()) {
                m = Match::Unknown;
            } else {
                int spent = 0;
                for (const int amount : card.manaSpent) {
                    spent += amount;
                }
                m = compareNumbers(manaOp, spent, number) ? Match::Yes : Match::No;
            }
        } else if (isManaCostShapeProp(prop)) {
            m = manaCostShapeMatch(prop, card);
        } else if (isColorProp(prop)) {
            m = colorPropMatch(prop, card);
        } else if (parseNumeric(prop, stat, numOp, number, isX, true, true, true, nullptr, &rhsStat)) {
            const std::optional<int> xValue = card.xValue ? card.xValue : boundX;
            // `basePower` / `baseToughness` are the printed P/T (no counters or pumps); `numColors` counts the
            // card's colours; `totalPT` is power plus toughness and `numTypes` the card types of the type line.
            bool statKnown = card.powerKnown;
            int have = card.toughness;
            if (stat == QLatin1String("cmc")) {
                statKnown = card.cmcKnown;
                have = card.cmc;
            } else if (stat == QLatin1String("power")) {
                have = card.power;
            } else if (stat == QLatin1String("basePower") || stat == QLatin1String("baseToughness")) {
                statKnown = card.basePowerKnown;
                have = stat == QLatin1String("basePower") ? card.basePower : card.baseToughness;
            } else if (stat == QLatin1String("baseLoyalty")) {
                // The printed loyalty (0 on a card without one); unknown until the facts carry it.
                statKnown = card.baseLoyaltyKnown;
                have = card.baseLoyalty;
            } else if (stat == QLatin1String("totalPT")) {
                // `totalPT_EQX`: power plus toughness, as Forge reads it for Wild Pair and kin.
                statKnown = card.powerKnown;
                have = card.power + card.toughness;
            } else if (stat == QLatin1String("numColors")) {
                statKnown = card.colorsKnown;
                have = static_cast<int>(card.colors.size());
            } else if (stat == QLatin1String("totalPT")) {
                have = card.power + card.toughness;
            } else if (stat == QLatin1String("numTypes")) {
                statKnown = card.typesKnown;
                have = countCardTypes(card.types);
            }
            if (!rhsStat.isEmpty()) {
                // The property compares two stats of the card (`powerGTbasePower`).
                bool rhsKnown = card.powerKnown;
                int rhs = 0;
                if (rhsStat == QLatin1String("power")) {
                    rhs = card.power;
                } else if (rhsStat == QLatin1String("toughness")) {
                    rhs = card.toughness;
                } else if (rhsStat == QLatin1String("cmc")) {
                    rhsKnown = card.cmcKnown;
                    rhs = card.cmc;
                } else if (rhsStat == QLatin1String("basePower") || rhsStat == QLatin1String("baseToughness")) {
                    rhsKnown = card.basePowerKnown;
                    rhs = rhsStat == QLatin1String("basePower") ? card.basePower : card.baseToughness;
                } else if (rhsStat == QLatin1String("numColors")) {
                    rhsKnown = card.colorsKnown;
                    rhs = static_cast<int>(card.colors.size());
                } else if (rhsStat == QLatin1String("totalPT")) {
                    rhs = card.power + card.toughness;
                } else if (rhsStat == QLatin1String("numTypes")) {
                    rhsKnown = card.typesKnown;
                    rhs = countCardTypes(card.types);
                }
                statKnown = statKnown && rhsKnown;
                number = rhs;
                isX = false;
            }
            if (numOp == QLatin1String("ChosenEvenOdd")) {
                // `cmcChosenEvenOdd`: even or odd, as the player chose; unknown until a caller records the choice.
                if (!statKnown || !card.chosenEvenOdd) {
                    m = Match::Unknown;
                } else {
                    m = (have % 2 == 0) == *card.chosenEvenOdd ? Match::Yes : Match::No;
                }
            } else {
                const bool known = statKnown && (!isX || xValue.has_value());
                if (!known) {
                    m = Match::Unknown;
                } else {
                    const int rhs = isX ? *xValue : number;
                    m = compareNumbers(numOp, have, rhs) ? Match::Yes : Match::No;
                }
            }
        } else if (parseKeywordProp(prop, keyword, flag)) {
            m = flag ? detail::negateMatch(hasKeywordFact(card, keyword)) : hasKeywordFact(card, keyword);
        } else if (QString op, kind, counterVar; parseCounterProp(prop, op, number, kind, true, true, &counterVar)) {
            const std::optional<int> xValue = card.xValue ? card.xValue : boundX;
            const int have = card.counters.value(kind, 0);
            const bool valueKnown = counterVar.isEmpty() || xValue.has_value();
            const int rhs = counterVar.isEmpty() ? number : xValue.value_or(0);
            const bool holds = !valueKnown                 ? false
                               : op == QLatin1String("GE") ? have >= rhs
                               : op == QLatin1String("LE") ? have <= rhs
                               : op == QLatin1String("LT") ? have < rhs
                               : op == QLatin1String("GT") ? have > rhs
                               : op == QLatin1String("NE") ? have != rhs
                                                           : have == rhs;
            // A counter the server does not track by name may be on the card: without the full picture only a
            // "has at least" that already holds is certain.
            m = !valueKnown                            ? Match::Unknown
                : (holds && op == QLatin1String("GE")) ? Match::Yes
                : card.countersKnown                   ? (holds ? Match::Yes : Match::No)
                                                       : Match::Unknown;
        } else if (prop == QLatin1String("Adventure")) {
            // `Card.Adventure`: the spell is the Adventure half of an adventurer card (never a permanent). Not a
            // subtype test: the word is only ever on the Adventure face's type line.
            m = !card.adventureSpellKnown ? Match::Unknown : card.adventureSpell ? Match::Yes : Match::No;
        } else if (typeProps().contains(prop) || subtypeProps().contains(prop)) {
            m = hasType(card, prop);
        } else if (prop.startsWith(QLatin1String("non")) &&
                   (typeProps().contains(prop.mid(3)) || subtypeProps().contains(prop.mid(3)))) {
            m = detail::negateMatch(hasType(card, prop.mid(3)));
        } else if (QString name; parseNamedProp(prop, name)) {
            m = namedMatch(card, name);
        } else if (const TriggerObject object = triggerObjectOf(prop); object != TriggerObject::None) {
            // The card is that object of the offered trigger; `!` negates it generically below.
            m = matchTriggerObject(card, object);
        } else if (SharesKind sk = SharesKind::None; true) {
            if (QString sref; parseSharesProp(prop, sk, sref, pre)) {
                m = sk == SharesKind::SharesName            ? matchSharesName(card, sref)
                    : sk == SharesKind::DoesNotShareName    ? detail::negateMatch(matchSharesName(card, sref))
                    : sk == SharesKind::SharesCardType      ? matchSharesTypeOf(card, sref, sharedCardTypeWords())
                    : sk == SharesKind::SharesPermanentType ? matchSharesTypeOf(card, sref, permanentTypeWords())
                    : sk == SharesKind::SharesColor         ? matchSharesColor(card, sref)
                    : sk == SharesKind::SharesLandType      ? matchSharesLandType(card, sref)
                    : sk == SharesKind::SharesCMC           ? matchSharesCMC(card, sref)
                    : sk == SharesKind::SharesOwner         ? matchSharesOwner(card)
                                                            : matchSharesCreatureType(card, sref);
            } else if (prop.size() > 1 && prop.startsWith(QLatin1Char('!'))) {
                m = detail::negateMatch(
                    matchProp(prop.mid(1), card, boundX, pre)); // generic negation: Unknown stays Unknown
            } else {
                m = Match::Unknown; // a property the server does not know can't be answered
            }
        }
    }
    return m;
}

Match ValidSelector::matches(const CardFacts &card) const
{
    Match result = Match::No;
    for (const Term &term : alternatives) {
        const Match m = matchTerm(term, card, boundX);
        if (m == Match::Yes) {
            return Match::Yes;
        }
        if (m == Match::Unknown) {
            result = Match::Unknown;
        }
    }
    if (result == Match::Unknown) {
        reportGap(QStringLiteral("valid:unknown"), source);
    }
    return result;
}

QStringList ValidSelector::shareValidRefs() const
{
    QStringList refs;
    for (const Term &term : alternatives) {
        for (const QString &raw : term.props) {
            const QString prop = raw.startsWith(QLatin1Char('!')) ? raw.mid(1) : raw;
            SharesKind kind = SharesKind::None;
            QString ref;
            if (parseSharesProp(prop, kind, ref) && validShareRef(ref) && !refs.contains(ref)) {
                refs.append(ref);
            }
        }
    }
    return refs;
}

bool ValidSelector::namesOnlySource() const
{
    return !alternatives.isEmpty() && std::all_of(alternatives.cbegin(), alternatives.cend(), [](const Term &term) {
        return std::any_of(term.props.cbegin(), term.props.cend(), isSourceProp);
    });
}

bool ValidSelector::ruledOutByChosenMode(const QString &mode) const
{
    return !alternatives.isEmpty() && std::all_of(alternatives.cbegin(), alternatives.cend(), [&](const Term &term) {
        return std::any_of(term.props.cbegin(), term.props.cend(), [&](const QString &prop) {
            QString asked;
            return parseChosenModeProp(prop, asked) && asked != mode;
        });
    });
}

QStringList ValidSelector::requiredWords() const
{
    QStringList required;
    bool first = true;
    for (const Term &term : alternatives) {
        QStringList words;
        const auto add = [&words](const QString &word) {
            // `!Wall` and `nonWall` exclude a type, `Any` requires nothing; neither is a requirement.
            if (word.isEmpty() || word.startsWith(QLatin1Char('!')) || word.startsWith(QLatin1String("non")) ||
                word == QLatin1String("Any")) {
                return;
            }
            if (!words.contains(word)) {
                words.append(word);
            }
        };
        add(term.base);
        for (const QString &prop : term.props) {
            add(prop);
        }
        if (first) {
            required = words;
            first = false;
        } else {
            required.removeIf([&words](const QString &word) { return !words.contains(word); });
        }
    }
    return required;
}

bool ValidSelector::readsChosenNumber(const QMap<QString, QString> &svars) const
{
    if (!usesX()) {
        return false;
    }
    if (xVar == QLatin1String("ChosenNumber")) {
        return true; // `cmcEQChosen`: the Chosen suffix is the built-in ChosenNumber count
    }
    return svars.value(xVar).trimmed() == QLatin1String("Count$ChosenNumber");
}

bool isCreatureTypeWord(const QString &word)
{
    return creatureTypeWords().contains(word);
}

quint64 boardReadMissCount()
{
    return t_boardReadMisses;
}

} // namespace rules
