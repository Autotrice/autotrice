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

namespace detail
{
struct CompiledPropExtra
{
    QString nestedText;
    std::shared_ptr<const ValidSelector> nested;
    PlayerSpec playerSpec;
};
} // namespace detail

namespace
{

enum class HasAbilitySpec : uint8_t
{
    Activated = 0,
    Tap,
    NonTap,
    OtherAbility,
    Exhaust,
};

enum class AttachKind : uint8_t
{
    Any = 0,
    Aura,
    Equipment,
    Fortification,
};

enum class PlayerHostKind : uint8_t
{
    None = 0,
    Player,
    You,
    Opponent,
    EnchantedBy,
};

enum class BlockPartnerKind : uint8_t
{
    BlockingNow = 0,
    BlockedValidThisTurn,
    BlockedByValidThisTurn,
};

enum BlockPartnerRef : int
{
    BlockPartnerRefSelector = 0,
    BlockPartnerRefParentTarget = 1,
    BlockPartnerRefTargeted = 2,
    BlockPartnerRefOtherDefined = 3,
};

enum class ZoneKind : uint8_t
{
    Hand = 0,
    Grave,
    Exile,
    Deck,
    Command,
};

enum class ExtremeQualifier : uint8_t
{
    None = 0,
    You,
    Opponent,
    CardController,
    Targeted,
    Remembered,
    TriggeredPlayer,
    TriggeredTarget,
    TriggeredDefendingPlayer,
};

enum class ColorKind : uint8_t
{
    MultiColor = 0,
    MonoColor,
    Colorless,
    NonColorless,
    HasColor,
    NotColor,
};

enum class SharesRefKind : uint8_t
{
    None = 0,
    Self,
    EnchantedEquipped,
    YourGraveyard,
    Graveyard,
    Battlefield,
    NonToken,
    OtherYourBattlefield,
    RoomYouCtrl,
    ChosenCard,
    Imprinted,
    ThisTurnCast,
    Targeted,
    TriggeredCard,
    TriggeredAttacker,
    TriggeredCards,
    Remembered,
    Sacrificed,
    AttachedBySacrificed,
    Exiled,
    Discarded,
    Commander,
    LastCastThisTurn,
    MostProminentColor,
    TopOfLibrary,
    TriggeredProduced,
    ValidSelector,
};

const char *zoneNameForKind(ZoneKind kind)
{
    switch (kind) {
        case ZoneKind::Hand:
            return ZoneNames::HAND;
        case ZoneKind::Grave:
            return ZoneNames::GRAVE;
        case ZoneKind::Exile:
            return ZoneNames::EXILE;
        case ZoneKind::Deck:
            return ZoneNames::DECK;
        case ZoneKind::Command:
            return ZoneNames::COMMAND;
    }
    return ZoneNames::HAND;
}

bool compareCompiledNumbers(detail::CompiledProp::CmpOp op, int have, int rhs, int remainder = 0)
{
    using CmpOp = detail::CompiledProp::CmpOp;
    switch (op) {
        case CmpOp::GE:
            return have >= rhs;
        case CmpOp::LE:
            return have <= rhs;
        case CmpOp::LT:
            return have < rhs;
        case CmpOp::GT:
            return have > rhs;
        case CmpOp::NE:
            return have != rhs;
        case CmpOp::Even:
            return have % 2 == 0;
        case CmpOp::Odd:
            return have % 2 != 0;
        case CmpOp::Modulo:
            return rhs > 0 && have % rhs == remainder;
        case CmpOp::EQ:
        case CmpOp::ChosenEvenOdd:
            break;
    }
    return have == rhs;
}

detail::CompiledProp::CmpOp cmpOpFromString(const QString &op, int *modulusOut = nullptr, int *remainderOut = nullptr)
{
    using CmpOp = detail::CompiledProp::CmpOp;
    if (op == QLatin1String("GE")) {
        return CmpOp::GE;
    }
    if (op == QLatin1String("LE")) {
        return CmpOp::LE;
    }
    if (op == QLatin1String("LT")) {
        return CmpOp::LT;
    }
    if (op == QLatin1String("GT")) {
        return CmpOp::GT;
    }
    if (op == QLatin1String("NE") || op == QLatin1String("NOT")) {
        return CmpOp::NE;
    }
    if (op == QLatin1String("Even")) {
        return CmpOp::Even;
    }
    if (op == QLatin1String("Odd")) {
        return CmpOp::Odd;
    }
    if (op == QLatin1String("ChosenEvenOdd")) {
        return CmpOp::ChosenEvenOdd;
    }
    if (op.startsWith(QLatin1Char('M'))) {
        const QString digits = op.mid(1);
        if (remainderOut) {
            *remainderOut = digits.back().digitValue();
        }
        if (modulusOut) {
            *modulusOut = digits.size() > 1 ? digits.left(digits.size() - 1).toInt() : 10;
        }
        return CmpOp::Modulo;
    }
    return CmpOp::EQ;
}

detail::CompiledProp::StatKind statKindFromString(const QString &stat)
{
    using StatKind = detail::CompiledProp::StatKind;
    if (stat == QLatin1String("cmc")) {
        return StatKind::Cmc;
    }
    if (stat == QLatin1String("power")) {
        return StatKind::Power;
    }
    if (stat == QLatin1String("toughness")) {
        return StatKind::Toughness;
    }
    if (stat == QLatin1String("basePower")) {
        return StatKind::BasePower;
    }
    if (stat == QLatin1String("baseToughness")) {
        return StatKind::BaseToughness;
    }
    if (stat == QLatin1String("baseLoyalty")) {
        return StatKind::BaseLoyalty;
    }
    if (stat == QLatin1String("totalPT")) {
        return StatKind::TotalPT;
    }
    if (stat == QLatin1String("numColors")) {
        return StatKind::NumColors;
    }
    if (stat == QLatin1String("numTypes")) {
        return StatKind::NumTypes;
    }
    return StatKind::None;
}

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

/// The nested selector compiled on @p prop, or a fresh parse when withoutPrecompiledNested() cleared it.
std::shared_ptr<const ValidSelector> resolveNested(const detail::CompiledProp &prop)
{
    if (prop.extra && prop.extra->nested) {
        return prop.extra->nested;
    }
    return std::make_shared<const ValidSelector>(ValidSelector::parse(prop.extra ? prop.extra->nestedText : QString()));
}

/// Lookup @p text in the per-parse @p nestedCache, parsing once and caching on miss.
std::shared_ptr<const ValidSelector> getOrParseNested(const QString &text,
                                                      QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache)
{
    if (nestedCache) {
        if (const auto it = nestedCache->constFind(text); it != nestedCache->constEnd()) {
            return *it;
        }
    }
    const auto parsed = std::make_shared<const ValidSelector>(ValidSelector::parse(text));
    if (nestedCache) {
        nestedCache->insert(text, parsed);
    }
    return parsed;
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

/// DAMAGED-BY: the damage sources the facts carry, judged by the compiled nested selector; Unknown when the history
/// was not read.
Match matchDamagedBy(const detail::CompiledProp &prop, const CardFacts &card)
{
    if (!card.damagedByKnown) {
        return Match::Unknown;
    }
    return matchAnyRelated(*resolveNested(prop), card.coldData().damagedBySources);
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
Match matchBlockPartners(const detail::CompiledProp &prop, const CardFacts &card)
{
    const auto kind = static_cast<BlockPartnerKind>(prop.subKind);
    const bool now = kind == BlockPartnerKind::BlockingNow;
    if (!card.blockPartnersKnown) {
        const bool blockedBy = kind == BlockPartnerKind::BlockedByValidThisTurn;
        const bool outOfRole = blockedBy ? card.blockedKnown && !card.blocked : card.blockingKnown && !card.blocking;
        return outOfRole ? Match::No : Match::Unknown;
    }
    const bool blockedValid = kind == BlockPartnerKind::BlockedValidThisTurn;
    const QList<CardFacts::ObjectRef> &objects = now            ? card.coldData().blockingNowObjects
                                                 : blockedValid ? card.coldData().blockedThisTurnObjects
                                                                : card.coldData().blockedByThisTurnObjects;
    if (prop.value != BlockPartnerRefSelector) {
        const auto &refs = prop.value == BlockPartnerRefParentTarget ? card.coldData().parentTargetObjects
                                                                     : card.coldData().targetedObjects;
        if (now || prop.value == BlockPartnerRefOtherDefined || !refs) {
            return Match::Unknown;
        }
        const bool any = std::any_of(objects.cbegin(), objects.cend(),
                                     [&refs](const CardFacts::ObjectRef &object) { return refs->contains(object); });
        return any ? Match::Yes : Match::No;
    }
    const QList<std::shared_ptr<const CardFacts>> &partners = now ? card.coldData().blockingNow
                                                              : blockedValid
                                                                  ? card.coldData().blockedThisTurnPartners
                                                                  : card.coldData().blockedByThisTurnPartners;
    if (!partners.isEmpty()) {
        return matchAnyRelated(*resolveNested(prop), partners);
    }
    if (objects.isEmpty()) {
        return Match::No; // nothing to judge, and most permanents block nothing
    }
    if (!card.coldData().blockPartnerSource) {
        return Match::Unknown;
    }
    return matchAnyRelated(*resolveNested(prop), card.coldData().blockPartnerSource->load(objects));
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
PlayerHostKind playerHostKindOf(const QString &text)
{
    if (text == QLatin1String("Player")) {
        return PlayerHostKind::Player;
    }
    if (text == QLatin1String("You") || text == QLatin1String("Player.You")) {
        return PlayerHostKind::You;
    }
    if (text == QLatin1String("Opponent") || text == QLatin1String("Player.Opponent") ||
        text == QLatin1String("Player.Other")) {
        return PlayerHostKind::Opponent;
    }
    if (text == QLatin1String("Player.EnchantedBy")) {
        return PlayerHostKind::EnchantedBy;
    }
    return PlayerHostKind::None;
}

bool isPlayerHostText(const QString &text)
{
    return playerHostKindOf(text) != PlayerHostKind::None;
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
Match matchAttachedTo(const detail::CompiledProp &prop, const CardFacts &card)
{
    const auto hostKind = static_cast<PlayerHostKind>(prop.subKind);
    if (hostKind != PlayerHostKind::None) {
        const bool hostPlayerKnown = card.attachedToPlayerKnown && card.coldData().attachedToPlayerId >= 0;
        switch (hostKind) {
            case PlayerHostKind::Player:
                return !card.attachedToPlayerKnown ? Match::Unknown : hostPlayerKnown ? Match::Yes : Match::No;
            case PlayerHostKind::You:
                // An unresolved "you" id cannot say the host is you or not: never a firm No.
                return (!card.attachedToPlayerKnown || !card.attachedToPlayerIsYouKnown) ? Match::Unknown
                       : card.attachedToPlayerIsYou                                      ? Match::Yes
                                                                                         : Match::No;
            case PlayerHostKind::Opponent:
                return (!card.attachedToPlayerKnown || !card.attachedToPlayerIsYouKnown) ? Match::Unknown
                       : hostPlayerKnown && !card.attachedToPlayerIsYou                  ? Match::Yes
                                                                                         : Match::No;
            case PlayerHostKind::EnchantedBy:
                return !card.attachedToPlayerKnown                                 ? Match::Unknown
                       : hostPlayerKnown && card.attachedToPlayerEnchantedBySource ? Match::Yes
                                                                                   : Match::No;
            case PlayerHostKind::None:
                break;
        }
        return Match::Unknown;
    }
    if (!card.attachedKnown) {
        return Match::Unknown;
    }
    if (!card.attached) {
        return Match::No; // attached to nothing, or to a player (read above)
    }
    if (!card.coldData().attachedToFacts) {
        return Match::Unknown;
    }
    return resolveNested(prop)->matches(*card.coldData().attachedToFacts);
}

/// `EnchantedBy <sel>` / `EquippedBy[Valid] <sel>` / `FortifiedBy <sel>` / `AttachedBy <sel>`: Yes when one card
/// attached to this one matches, with the attachment kind the keyword implies (Aura, Equipment, Fortification, any).
Match matchAttachedCards(const detail::CompiledProp &prop, const CardFacts &card)
{
    const auto kind = static_cast<AttachKind>(prop.subKind);
    const QString wanted = kind == AttachKind::Aura            ? QStringLiteral("Aura")
                           : kind == AttachKind::Equipment     ? QStringLiteral("Equipment")
                           : kind == AttachKind::Fortification ? QStringLiteral("Fortification")
                                                               : QString();
    if (!card.attachedCardsKnown && card.coldData().attachedCardFacts.isEmpty()) {
        // Only a tracked absence is certain without the attachment list.
        if (kind == AttachKind::Aura && card.enchantedKnown && !card.enchanted) {
            return Match::No;
        }
        if (kind == AttachKind::Equipment && card.equippedKnown && !card.equipped) {
            return Match::No;
        }
        return Match::Unknown;
    }
    const std::shared_ptr<const ValidSelector> selector = resolveNested(prop);
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &attached : card.coldData().attachedCardFacts) {
        if (!attached) {
            result = Match::Unknown;
            continue;
        }
        if (!wanted.isEmpty()) {
            // hasType honours a mutable type line: a static may have added or removed the kind, so an attached
            // card whose types are not certain is Unknown, never skipped as a firm No.
            const Match attachKind = hasType(*attached, wanted);
            if (attachKind == Match::No) {
                continue;
            }
            if (attachKind == Match::Unknown) {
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
    if (!card.attachedCardsKnown && card.coldData().attachedCardFacts.isEmpty()) {
        return Match::Unknown;
    }
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &attached : card.coldData().attachedCardFacts) {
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
    if (!card.attachedCardsKnown && card.coldData().attachedCardFacts.isEmpty()) {
        return card.equippedKnown && !card.equipped ? Match::No : Match::Unknown;
    }
    Match result = Match::No;
    for (const std::shared_ptr<const CardFacts> &attached : card.coldData().attachedCardFacts) {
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
Match matchIsTargeting(const detail::CompiledProp &prop, const CardFacts &card)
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
    if (prop.isPlayerForm) {
        const auto specKind = static_cast<PlayerSpec::Kind>(prop.subKind);
        for (const int id : card.coldData().targetPlayerIds) {
            if (specKind == PlayerSpec::Kind::Each || card.coldData().stackCasterId < 0) {
                take(specKind == PlayerSpec::Kind::Each ? Match::Yes : Match::Unknown);
            } else if (specKind == PlayerSpec::Kind::You) {
                take(id == card.coldData().stackCasterId ? Match::Yes : Match::No);
            } else {
                take(id != card.coldData().stackCasterId ? Match::Yes : Match::No);
            }
        }
        return found;
    }
    const std::shared_ptr<const ValidSelector> nestedSel = resolveNested(prop);
    if (!nestedSel->isSupported()) {
        return Match::Unknown;
    }
    for (const std::shared_ptr<const CardFacts> &target : card.coldData().targetCardFacts) {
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
bool validShareRef(const QString &ref, QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    if (!ref.startsWith(QLatin1String("Valid ")) && !ref.startsWith(QLatin1String("ValidExile "))) {
        return false;
    }
    const QString inner = ref.section(QLatin1Char(' '), 1);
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
                  QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    return typeRefs.contains(ref) || validShareRef(ref, nestedCache);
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
        if (!nameRefs.contains(ref) && !validShareRef(ref, nestedCache)) {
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
        if (!nameRefs.contains(ref) && !validShareRef(ref, nestedCache)) {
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
        if (ref != QLatin1String("Commander") && !shareTypeRef(ref, typeRefs, nestedCache)) {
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
        if (!shareTypeRef(ref, typeRefs, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesCardType;
        return true;
    }
    if (prop.startsWith(QLatin1String("sharesPermanentTypeWith "))) {
        ref = prop.mid(24).trimmed();
        if (!shareTypeRef(ref, typeRefs, nestedCache)) {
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
        if (!colorRefs.contains(ref) && !validShareRef(ref, nestedCache)) {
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
        if (!shareTypeRef(ref, typeRefs, nestedCache)) {
            return false;
        }
        kind = SharesKind::SharesLandType;
        return true;
    }
    // Forge writes the mana value form capitalised (`SharesCMCWith`).
    if (prop.startsWith(QLatin1String("SharesCMCWith")) || prop.startsWith(QLatin1String("sharesCMCWith"))) {
        const QString refText = prop.mid(13).trimmed();
        ref = refText.isEmpty() ? QStringLiteral("Self") : refText;
        if (!shareTypeRef(ref, typeRefs, nestedCache)) {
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

SharesRefKind sharesRefKindFromString(const QString &ref)
{
    static const QHash<QString, SharesRefKind> map = {
        {QStringLiteral("Self"), SharesRefKind::Self},
        {QStringLiteral("Enchanted"), SharesRefKind::EnchantedEquipped},
        {QStringLiteral("Equipped"), SharesRefKind::EnchantedEquipped},
        {QStringLiteral("YourGraveyard"), SharesRefKind::YourGraveyard},
        {QStringLiteral("Graveyard"), SharesRefKind::Graveyard},
        {QStringLiteral("Battlefield"), SharesRefKind::Battlefield},
        {QStringLiteral("NonToken"), SharesRefKind::NonToken},
        {QStringLiteral("OtherYourBattlefield"), SharesRefKind::OtherYourBattlefield},
        {QStringLiteral("Room.YouCtrl"), SharesRefKind::RoomYouCtrl},
        {QStringLiteral("ChosenCard"), SharesRefKind::ChosenCard},
        {QStringLiteral("Imprinted"), SharesRefKind::Imprinted},
        {QStringLiteral("ThisTurnCast"), SharesRefKind::ThisTurnCast},
        {QStringLiteral("Targeted"), SharesRefKind::Targeted},
        {QStringLiteral("TriggeredCard"), SharesRefKind::TriggeredCard},
        {QStringLiteral("TriggeredCardLKICopy"), SharesRefKind::TriggeredCard},
        {QStringLiteral("TriggeredAttacker"), SharesRefKind::TriggeredAttacker},
        {QStringLiteral("TriggeredAttackerLKICopy"), SharesRefKind::TriggeredAttacker},
        {QStringLiteral("TriggeredCards"), SharesRefKind::TriggeredCards},
        {QStringLiteral("Remembered"), SharesRefKind::Remembered},
        {QStringLiteral("Sacrificed"), SharesRefKind::Sacrificed},
        {QStringLiteral("AttachedBy Sacrificed"), SharesRefKind::AttachedBySacrificed},
        {QStringLiteral("Exiled"), SharesRefKind::Exiled},
        {QStringLiteral("Discarded"), SharesRefKind::Discarded},
        {QStringLiteral("Commander"), SharesRefKind::Commander},
        {QStringLiteral("LastCastThisTurn"), SharesRefKind::LastCastThisTurn},
        {QStringLiteral("MostProminentColor"), SharesRefKind::MostProminentColor},
        {QStringLiteral("TopOfLibrary"), SharesRefKind::TopOfLibrary},
        {QStringLiteral("TriggeredProduced"), SharesRefKind::TriggeredProduced},
    };
    if (const auto it = map.constFind(ref); it != map.constEnd()) {
        return *it;
    }
    if (ref.startsWith(QLatin1String("Valid ")) || ref.startsWith(QLatin1String("ValidExile "))) {
        return SharesRefKind::ValidSelector;
    }
    return SharesRefKind::None;
}

const CardFacts::NameRef *nameRefFor(const CardFacts &card, SharesRefKind refKind)
{
    switch (refKind) {
        case SharesRefKind::Self:
            return &card.boardContextData().sourceNameRef;
        case SharesRefKind::EnchantedEquipped:
            return &card.coldData().attachedHostNameRef;
        case SharesRefKind::YourGraveyard:
            return &card.boardContextData().yourGraveyardNames;
        case SharesRefKind::Graveyard:
            return &card.boardContextData().graveyardNames;
        case SharesRefKind::Battlefield:
            return &card.boardContextData().battlefieldNames;
        case SharesRefKind::NonToken:
            return &card.boardContextData().nonTokenNames;
        case SharesRefKind::OtherYourBattlefield:
            return &card.boardContextData().otherYourBattlefieldNames;
        case SharesRefKind::RoomYouCtrl:
            return &card.boardContextData().roomYouCtrlNames;
        case SharesRefKind::ChosenCard: {
            static const CardFacts::NameRef kEmptyKnown{true, {}, {true, {}}};
            return (!card.coldData().chosenCardNames.known && card.chosenCardsEmptyKnown)
                       ? &kEmptyKnown
                       : &card.coldData().chosenCardNames;
        }
        case SharesRefKind::Imprinted: {
            static const CardFacts::NameRef kEmptyKnown{true, {}, {true, {}}};
            return (!card.coldData().imprintedNames.known && card.imprintedCardsEmptyKnown)
                       ? &kEmptyKnown
                       : &card.coldData().imprintedNames;
        }
        case SharesRefKind::ThisTurnCast:
            return &card.coldData().thisTurnCastNames;
        case SharesRefKind::Targeted:
            return &card.coldData().targetedNames;
        case SharesRefKind::TriggeredCard:
            return &card.coldData().triggeredCardNames;
        case SharesRefKind::TriggeredAttacker:
            return &card.coldData().triggeredAttackerRef.names;
        case SharesRefKind::TriggeredCards:
            return &card.coldData().triggeredCardsRef.names;
        case SharesRefKind::Remembered:
            return &card.coldData().rememberedRef.names;
        case SharesRefKind::Sacrificed:
            return &card.coldData().sacrificedRef.names;
        case SharesRefKind::Exiled:
            return &card.coldData().exiledRef.names;
        case SharesRefKind::Discarded:
            return &card.coldData().discardedRef.names;
        default:
            return nullptr;
    }
}

/// The cards a nested `Valid <selector>` reference matched, as the server filled them. Null when
/// the reference was not supplied, which makes the shares test Unknown.
const CardFacts::CardSetRef *selectorRefFor(const CardFacts &card, SharesRefKind refKind, const QString &ref)
{
    if (refKind != SharesRefKind::ValidSelector) {
        return nullptr;
    }
    const auto found = card.coldData().selectorRefs.constFind(ref);
    return found == card.coldData().selectorRefs.constEnd() ? nullptr : &*found;
}

/// CR 201.2 / 708.2: a nameless (face-down) card has no name and shares a name with nothing.
Match matchSharesName(const CardFacts &card, SharesRefKind refKind, const QString &ref)
{
    if (card.nameless) {
        return Match::No;
    }
    if (!card.nameKnown) {
        return Match::Unknown;
    }
    CardFacts::NameRef effective;
    if (refKind == SharesRefKind::Self && card.isSource && !card.boardContextData().sourceNameRef.known) {
        effective.known = true;
        effective.names.append(card.name);
        if (card.nameBothHalves && card.name.contains(QLatin1String(" // "))) {
            effective.names.append(splitNameHalves(card.name));
        }
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, refKind, ref)) {
        effective = set->names;
    } else if (const CardFacts::NameRef *slot = nameRefFor(card, refKind)) {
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

const CardFacts::CreatureTypeRef *typeRefFor(const CardFacts &card, SharesRefKind refKind)
{
    switch (refKind) {
        case SharesRefKind::Commander:
            return &card.coldData().commanderTypeRef;
        case SharesRefKind::Targeted:
            return &card.coldData().targetedTypeRef;
        case SharesRefKind::TriggeredCard:
            return &card.coldData().triggeredCardTypeRef;
        case SharesRefKind::TriggeredAttacker:
            return &card.coldData().triggeredAttackerRef.types;
        case SharesRefKind::TriggeredCards:
            return &card.coldData().triggeredCardsRef.types;
        case SharesRefKind::Remembered:
            return &card.coldData().rememberedRef.types;
        case SharesRefKind::Sacrificed:
            return &card.coldData().sacrificedRef.types;
        case SharesRefKind::AttachedBySacrificed:
            // CONNECT: the creature types of the host a sacrificed Aura was on.
            return &card.coldData().attachedBySacrificedTypeRef;
        case SharesRefKind::Exiled:
            return &card.coldData().exiledRef.types;
        case SharesRefKind::Discarded:
            return &card.coldData().discardedRef.types;
        default:
            return nullptr;
    }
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
Match matchSharesTypeOf(const CardFacts &card, SharesRefKind refKind, const QString &ref, const QStringList &words)
{
    CardFacts::CreatureTypeRef effective;
    if (refKind == SharesRefKind::Self) {
        if (card.boardContextData().sourceTypeRef.known || card.boardContextData().sourceTypeRef.typesMutable) {
            effective = card.boardContextData().sourceTypeRef;
        } else if (card.isSource) {
            effective.known = card.typesKnown;
            effective.typesMutable = card.typesMutable;
            effective.types = card.types;
        }
    } else if (refKind == SharesRefKind::EnchantedEquipped) {
        effective = card.coldData().attachedHostTypeRef;
    } else if (refKind == SharesRefKind::ChosenCard) {
        effective = card.coldData().chosenCardTypeRef;
        if (!effective.known && card.chosenCardsEmptyKnown) {
            effective.known = true;
        }
    } else if (refKind == SharesRefKind::Imprinted) {
        effective = card.coldData().imprintedTypeRef;
        if (!effective.known && card.imprintedCardsEmptyKnown) {
            effective.known = true;
        }
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, refKind, ref)) {
        effective = set->types;
    } else if (const CardFacts::CreatureTypeRef *slot = typeRefFor(card, refKind)) {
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
    if (card.ownerId < 0 || card.coldData().triggeredCardOwnerId < 0) {
        return Match::Unknown;
    }
    return card.ownerId == card.coldData().triggeredCardOwnerId ? Match::Yes : Match::No;
}

Match matchSharesCreatureType(const CardFacts &card, SharesRefKind refKind, const QString &ref)
{
    CardFacts::CreatureTypeRef effective;
    if (refKind == SharesRefKind::Self) {
        if (card.boardContextData().sourceTypeRef.known || card.boardContextData().sourceTypeRef.typesMutable) {
            effective = card.boardContextData().sourceTypeRef;
        } else if (card.isSource) {
            effective.known = card.typesKnown;
            effective.typesMutable = card.typesMutable;
            effective.changeling = card.changeling;
            effective.types = card.types;
        }
    } else if (refKind == SharesRefKind::EnchantedEquipped) {
        effective = card.coldData().attachedHostTypeRef;
    } else if (refKind == SharesRefKind::ChosenCard) {
        effective = card.coldData().chosenCardTypeRef;
        if (!effective.known && card.chosenCardsEmptyKnown) {
            effective.known = true;
        }
    } else if (refKind == SharesRefKind::Imprinted) {
        effective = card.coldData().imprintedTypeRef;
        if (!effective.known && card.imprintedCardsEmptyKnown) {
            effective.known = true;
        }
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, refKind, ref)) {
        effective = set->types;
    } else if (const CardFacts::CreatureTypeRef *slot = typeRefFor(card, refKind)) {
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

const CardFacts::ColorRef *colorRefFor(const CardFacts &card, SharesRefKind refKind)
{
    switch (refKind) {
        case SharesRefKind::Self:
            return &card.boardContextData().sourceColorRef;
        case SharesRefKind::EnchantedEquipped:
            return &card.coldData().attachedHostColorRef;
        case SharesRefKind::ChosenCard: {
            static const CardFacts::ColorRef kEmptyKnown{true, {}};
            return (!card.coldData().chosenCardColorRef.known && card.chosenCardsEmptyKnown)
                       ? &kEmptyKnown
                       : &card.coldData().chosenCardColorRef;
        }
        case SharesRefKind::Imprinted: {
            static const CardFacts::ColorRef kEmptyKnown{true, {}};
            return (!card.coldData().imprintedColorRef.known && card.imprintedCardsEmptyKnown)
                       ? &kEmptyKnown
                       : &card.coldData().imprintedColorRef;
        }
        case SharesRefKind::Targeted:
            return &card.coldData().targetedColorRef;
        case SharesRefKind::TriggeredCard:
            return &card.coldData().triggeredCardColorRef;
        case SharesRefKind::Sacrificed:
            return &card.coldData()
                        .sacrificedRef.colors; // the colours of the cards the cost sacrificed (Mind Extraction)
        case SharesRefKind::LastCastThisTurn:
            return nullptr; // handled directly via card.lastCastColors() in matchSharesColor
        case SharesRefKind::TopOfLibrary:
            return &card.boardContextData().topOfLibraryColorRef;
        default:
            return nullptr;
    }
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
Match matchSharesColor(const CardFacts &card, SharesRefKind refKind, const QString &ref)
{
    if (!card.colorsKnown) {
        return Match::Unknown;
    }
    CardFacts::ColorRef effective;
    if (refKind == SharesRefKind::MostProminentColor) {
        // The most common colours among all permanents, ties included.
        if (!card.boardData().boardSummary.known) {
            return boardReadMiss();
        }
        effective.known = true;
        effective.colors = card.boardData().boardSummary.mostProminentColors;
    } else if (refKind == SharesRefKind::LastCastThisTurn) {
        effective = card.lastCastColors();
    } else if (refKind == SharesRefKind::TriggeredProduced) {
        // The mana the triggering tap produced, as the offer recorded its letters.
        effective.known = card.triggeredProducedManaKnown;
        effective.colors = colorsOfManaLetters(card.coldData().triggeredProducedMana);
    } else if (refKind == SharesRefKind::Self && card.isSource && !card.boardContextData().sourceColorRef.known) {
        effective.known = card.colorsKnown;
        effective.colors = card.colors;
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, refKind, ref)) {
        effective = set->colors;
    } else if (const CardFacts::ColorRef *slot = colorRefFor(card, refKind)) {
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
Match matchSharesLandType(const CardFacts &card, SharesRefKind refKind, const QString &ref)
{
    CardFacts::CreatureTypeRef effective;
    if (refKind == SharesRefKind::Self) {
        if (card.boardContextData().sourceTypeRef.known || card.boardContextData().sourceTypeRef.typesMutable) {
            effective = card.boardContextData().sourceTypeRef;
        } else if (card.isSource) {
            effective.known = card.typesKnown;
            effective.typesMutable = card.typesMutable;
            effective.types = card.types;
        }
    } else if (refKind == SharesRefKind::EnchantedEquipped) {
        effective = card.coldData().attachedHostTypeRef;
    } else if (refKind == SharesRefKind::ChosenCard) {
        effective = card.coldData().chosenCardTypeRef;
        if (!effective.known && card.chosenCardsEmptyKnown) {
            effective.known = true;
        }
    } else if (refKind == SharesRefKind::Imprinted) {
        effective = card.coldData().imprintedTypeRef;
        if (!effective.known && card.imprintedCardsEmptyKnown) {
            effective.known = true;
        }
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, refKind, ref)) {
        effective = set->types;
    } else if (const CardFacts::CreatureTypeRef *slot = typeRefFor(card, refKind)) {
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
Match matchSharesCMC(const CardFacts &card, SharesRefKind refKind, const QString &ref)
{
    if (!card.cmcKnown) {
        return Match::Unknown;
    }
    CardFacts::ManaValueRef effective;
    if (refKind == SharesRefKind::Self && card.isSource && !card.boardContextData().sourceNameRef.manaValues.known) {
        effective.known = true;
        effective.values = {card.cmc};
    } else if (const CardFacts::CardSetRef *set = selectorRefFor(card, refKind, ref)) {
        effective = set->names.manaValues;
    } else if (const CardFacts::NameRef *slot = nameRefFor(card, refKind)) {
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

Match colorPropMatch(ColorKind kind, const QString &colorName, const CardFacts &card)
{
    if (!card.colorsKnown) {
        return Match::Unknown;
    }
    const int count = card.colors.size();
    switch (kind) {
        case ColorKind::MultiColor:
            return count >= 2 ? Match::Yes : Match::No;
        case ColorKind::MonoColor:
            return count == 1 ? Match::Yes : Match::No;
        case ColorKind::Colorless:
            return count == 0 ? Match::Yes : Match::No;
        case ColorKind::NonColorless:
            return count > 0 ? Match::Yes : Match::No;
        case ColorKind::NotColor:
            return card.colors.contains(colorName, Qt::CaseInsensitive) ? Match::No : Match::Yes;
        case ColorKind::HasColor:
            return card.colors.contains(colorName, Qt::CaseInsensitive) ? Match::Yes : Match::No;
    }
    return Match::Unknown;
}

bool compileColorProp(const QString &rawProp, ColorKind &kind, QString &colorName)
{
    QString prop = rawProp;
    if (const QString source = colorSourceWord(prop); !source.isEmpty()) {
        prop = source;
    }
    if (prop == QLatin1String("MultiColor")) {
        kind = ColorKind::MultiColor;
        return true;
    }
    if (prop == QLatin1String("MonoColor")) {
        kind = ColorKind::MonoColor;
        return true;
    }
    if (prop == QLatin1String("Colorless")) {
        kind = ColorKind::Colorless;
        return true;
    }
    if (prop == QLatin1String("nonColorless")) {
        kind = ColorKind::NonColorless;
        return true;
    }
    if (prop.startsWith(QLatin1String("non")) && isWubrgName(prop.mid(3))) {
        kind = ColorKind::NotColor;
        colorName = prop.mid(3);
        return true;
    }
    if (isWubrgName(prop)) {
        kind = ColorKind::HasColor;
        colorName = prop;
        return true;
    }
    return false;
}

/// Mana-cost shape properties: `CostsHybridMana` (a hybrid or twobrid symbol), `CostsPhyrexianMana` (a Phyrexian
/// symbol) and `ManaCostPartialBlue` (at least one blue mana symbol, hybrid and Phyrexian ones included).
bool isManaCostShapeProp(const QString &prop)
{
    return prop == QLatin1String("CostsHybridMana") || prop == QLatin1String("CostsPhyrexianMana") ||
           prop == QLatin1String("ManaCostPartialBlue");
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
    return card.coldData().altCostKind == word ? Match::Yes : Match::No;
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
    if (card.coldData().spentFromLow[fact] >= atLeast) {
        return Match::Yes;
    }
    return card.coldData().spentFromHigh[fact] < atLeast ? Match::No : Match::Unknown;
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

/// splitDamagedController plus a check that the selector parses. @p nestedCache reuses any already-parsed nested
/// selector during parse().
bool parseDamagedController(const QString &who,
                            QString &selector,
                            int &count,
                            QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    if (!splitDamagedController(who, selector, count)) {
        return false;
    }
    const auto parsed = getOrParseNested(selector, nestedCache);
    return parsed && parsed->isSupported();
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

/// splitControlledByProp plus a check that the spec is one the matcher reads.
bool parseControlledByProp(const QString &prop,
                           QString &who,
                           bool &negated,
                           QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache = nullptr)
{
    if (!splitControlledByProp(prop, who, negated)) {
        return false;
    }
    QString damagedBy;
    int damagedCount = 0;
    return namesController(controllerSpec(who)) || parseDamagedController(who, damagedBy, damagedCount, nestedCache) ||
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
            return facts.coldData().ownedBy.chosen;
        case PlayerSpec::Kind::TargetedPlayer:
            return facts.coldData().ownedBy.targeted;
        case PlayerSpec::Kind::TriggeredPlayer:
            return facts.coldData().ownedBy.triggered;
        case PlayerSpec::Kind::TriggeredTarget:
            return facts.coldData().ownedBy.triggeredTarget;
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            return facts.coldData().ownedBy.triggeredDefender;
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::RememberedPlayers:
            return facts.coldData().rememberedPlayerIds.size() == 1 ? facts.coldData().rememberedPlayerIds.first() : -1;
        case PlayerSpec::Kind::EnchantedPlayer:
            return facts.coldData().sourceEnchantedPlayerId;
        case PlayerSpec::Kind::EnchantedController:
            return facts.coldData().sourceHostControllerId;
        case PlayerSpec::Kind::TriggeredCardController:
            return facts.coldData().triggeredCardControllerId;
        case PlayerSpec::Kind::TriggeredTargetController:
            return facts.coldData().triggeredTargetControllerId;
        case PlayerSpec::Kind::TriggeredSourceController:
            return facts.coldData().triggeredSourceControllerId;
        default:
            return spec.form == QLatin1String("ParentTarget") ? facts.coldData().ownedBy.parentTarget : -1;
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
            return byId(facts.coldData().nextOpponentLeftId);
        case PlayerSpec::Kind::ChoosingPlayer:
            return byId(facts.coldData().choosingPlayerId);
        case PlayerSpec::Kind::TriggeredCardController:
            return byId(facts.coldData().triggeredCardControllerId);
        case PlayerSpec::Kind::TriggeredTargetController:
            return byId(facts.coldData().triggeredTargetControllerId);
        case PlayerSpec::Kind::TriggeredSourceController:
            return byId(facts.coldData().triggeredSourceControllerId);
        case PlayerSpec::Kind::RememberedPlayers:
        case PlayerSpec::Kind::RememberedPlayer:
            return known(facts.rememberedPlayerKnown, facts.controlledByRememberedPlayer);
        case PlayerSpec::Kind::ActivePlayer:
            return known(facts.activePlayerKnown, facts.controlledByActivePlayer);
        case PlayerSpec::Kind::EnchantedPlayer:
            if (!facts.sourceKnown) {
                return Match::Unknown;
            }
            return facts.coldData().sourceEnchantedPlayerId < 0 ? Match::No
                                                                : byId(facts.coldData().sourceEnchantedPlayerId);
        case PlayerSpec::Kind::EnchantedController:
            if (!facts.sourceKnown) {
                return Match::Unknown;
            }
            return facts.coldData().sourceHostControllerId < 0 ? Match::No
                                                               : byId(facts.coldData().sourceHostControllerId);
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
                return single(facts.coldData().ownedBy.spawnerTarget);
            case PlayerSpec::Kind::TriggeredDefendingPlayer:
                return single(facts.coldData().ownedBy.spawnerDefender);
            case PlayerSpec::Kind::TriggeredPlayer:
                return single(facts.coldData().ownedBy.spawnerPlayer);
            default:
                return Match::Unknown;
        }
    }
    switch (spec.kind) {
        case PlayerSpec::Kind::EnchantedPlayer:
            return single(facts.coldData().sourceEnchantedPlayerId);
        case PlayerSpec::Kind::EnchantedController:
            // The owner of the card is the controller of the permanent the source is attached to.
            return single(facts.coldData().sourceHostControllerId);
        case PlayerSpec::Kind::RememberedPlayer:
        case PlayerSpec::Kind::RememberedPlayers:
            if (!facts.ownerKnown || facts.ownerId < 0 || facts.coldData().rememberedPlayerIds.isEmpty()) {
                return Match::Unknown;
            }
            return facts.coldData().rememberedPlayerIds.contains(facts.ownerId) ? Match::Yes : Match::No;
        case PlayerSpec::Kind::TargetedPlayer:
            // The older callers set only the boolean pair; the generic id is preferred where it was resolved.
            if (facts.coldData().ownedBy.targeted >= 0) {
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
    for (const CardFacts::CountersReceived &entry : card.coldData().countersReceivedThisTurn) {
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

struct ExactPropSpec
{
    detail::CompiledProp::Kind kind = detail::CompiledProp::Kind::Unknown;
    uint8_t subKind = 0;
    detail::CompiledProp::CmpOp cmpOp = detail::CompiledProp::CmpOp::EQ;
    uint8_t negated = 0;
    uint8_t hadLeadingBang = 0;
    uint8_t greatest = 0;
    int value = 0;
};

/// Exact-string property lookup table: maps every parameterless property (plus exact negated spellings and exact
/// extreme/zone/power-vs-toughness forms) in O(1) directly to a CompiledProp specification.
const QHash<QString, ExactPropSpec> &exactPropTable()
{
    using K = detail::CompiledProp::Kind;
    using C = detail::CompiledProp::CmpOp;
    static const QHash<QString, ExactPropSpec> table = [] {
        QHash<QString, ExactPropSpec> t;
        t.reserve(240);
        auto add = [&t](const char *name, ExactPropSpec spec) { t.insert(QString::fromLatin1(name), spec); };
        auto simple = [&add](const char *name, K kind, bool negated = false, bool bang = false) {
            add(name, {kind, 0, C::EQ, static_cast<uint8_t>(negated), static_cast<uint8_t>(bang), 0, 0});
        };
        auto sub = [&add](const char *name, K kind, uint8_t subKind, bool negated = false, bool bang = false,
                          int value = 0) {
            add(name, {kind, subKind, C::EQ, static_cast<uint8_t>(negated), static_cast<uint8_t>(bang), 0, value});
        };
        auto ext = [&add](const char *name, K kind, bool greatest, ExtremeQualifier q) {
            add(name, {kind, static_cast<uint8_t>(q), C::EQ, 0, 0, static_cast<uint8_t>(greatest), 0});
        };
        auto pvt = [&add](const char *name, C op) { add(name, {K::PowerVsToughness, 0, op, 0, 0, 0, 0}); };

        // Mana ability exact forms
        simple("hasManaAbility", K::HasManaAbility);
        simple("canProduceSameManaTypeWith", K::CanProduceSameManaType);

        // Board extremes and summaries
        ext("greatestPower", K::PowerExtreme, true, ExtremeQualifier::None);
        ext("greatestPowerControlledByYou", K::PowerExtreme, true, ExtremeQualifier::You);
        ext("greatestPowerControlledByCardController", K::PowerExtreme, true, ExtremeQualifier::CardController);
        ext("greatestPowerControlledByTargeted", K::PowerExtreme, true, ExtremeQualifier::Targeted);
        ext("greatestPowerControlledByRemembered", K::PowerExtreme, true, ExtremeQualifier::Remembered);
        ext("greatestPowerControlledByTriggeredPlayer", K::PowerExtreme, true, ExtremeQualifier::TriggeredPlayer);
        ext("greatestPowerControlledByTriggeredTarget", K::PowerExtreme, true, ExtremeQualifier::TriggeredTarget);
        ext("greatestPowerControlledByTriggeredDefendingPlayer", K::PowerExtreme, true,
            ExtremeQualifier::TriggeredDefendingPlayer);
        ext("leastPower", K::PowerExtreme, false, ExtremeQualifier::None);
        ext("leastPowerControlledByYou", K::PowerExtreme, false, ExtremeQualifier::You);
        ext("leastPowerControlledByCardController", K::PowerExtreme, false, ExtremeQualifier::CardController);
        ext("leastPowerControlledByTargeted", K::PowerExtreme, false, ExtremeQualifier::Targeted);
        ext("leastPowerControlledByRemembered", K::PowerExtreme, false, ExtremeQualifier::Remembered);
        ext("leastPowerControlledByTriggeredPlayer", K::PowerExtreme, false, ExtremeQualifier::TriggeredPlayer);
        ext("leastPowerControlledByTriggeredTarget", K::PowerExtreme, false, ExtremeQualifier::TriggeredTarget);
        ext("leastPowerControlledByTriggeredDefendingPlayer", K::PowerExtreme, false,
            ExtremeQualifier::TriggeredDefendingPlayer);
        ext("greatestToughness", K::ToughnessExtreme, true, ExtremeQualifier::None);
        ext("greatestToughnessControlledByYou", K::ToughnessExtreme, true, ExtremeQualifier::You);
        ext("greatestToughnessControlledByOpponent", K::ToughnessExtreme, true, ExtremeQualifier::Opponent);
        ext("greatestToughnessControlledByCardController", K::ToughnessExtreme, true, ExtremeQualifier::CardController);
        ext("greatestToughnessControlledByTargeted", K::ToughnessExtreme, true, ExtremeQualifier::Targeted);
        ext("greatestToughnessControlledByRemembered", K::ToughnessExtreme, true, ExtremeQualifier::Remembered);
        ext("greatestToughnessControlledByTriggeredPlayer", K::ToughnessExtreme, true,
            ExtremeQualifier::TriggeredPlayer);
        ext("greatestToughnessControlledByTriggeredDefendingPlayer", K::ToughnessExtreme, true,
            ExtremeQualifier::TriggeredDefendingPlayer);
        ext("leastToughness", K::ToughnessExtreme, false, ExtremeQualifier::None);
        ext("leastToughnessControlledByYou", K::ToughnessExtreme, false, ExtremeQualifier::You);
        ext("leastToughnessControlledByOpponent", K::ToughnessExtreme, false, ExtremeQualifier::Opponent);
        ext("leastToughnessControlledByCardController", K::ToughnessExtreme, false, ExtremeQualifier::CardController);
        ext("leastToughnessControlledByTargeted", K::ToughnessExtreme, false, ExtremeQualifier::Targeted);
        ext("leastToughnessControlledByRemembered", K::ToughnessExtreme, false, ExtremeQualifier::Remembered);
        ext("leastToughnessControlledByTriggeredPlayer", K::ToughnessExtreme, false, ExtremeQualifier::TriggeredPlayer);
        ext("leastToughnessControlledByTriggeredDefendingPlayer", K::ToughnessExtreme, false,
            ExtremeQualifier::TriggeredDefendingPlayer);
        simple("lowestCMC", K::LowestCMC);
        simple("greatestCMC_Creature", K::GreatestCreatureCMC);
        simple("yardGreatestPower", K::YardGreatestPower);
        simple("greatestRememberedCMC", K::GreatestRememberedCMC);
        simple("MostProminentCreatureTypeInLibrary", K::MostProminentCreatureTypeInLibrary);

        // Colors & mana-cost shapes
        simple("AllColors", K::AllColors);
        sub("MultiColor", K::Color, static_cast<uint8_t>(ColorKind::MultiColor));
        sub("MonoColor", K::Color, static_cast<uint8_t>(ColorKind::MonoColor));
        sub("Colorless", K::Color, static_cast<uint8_t>(ColorKind::Colorless));
        sub("nonColorless", K::Color, static_cast<uint8_t>(ColorKind::NonColorless));
        simple("CostsHybridMana", K::CostsHybridMana);
        simple("CostsPhyrexianMana", K::CostsPhyrexianMana);
        simple("ManaCostPartialBlue", K::ManaCostPartialBlue);

        // Ownership, control, identity
        simple("YouCtrl", K::YouCtrl);
        simple("YourTeamCtrl", K::YouCtrl);
        simple("ActivePlayerCtrl", K::ActivePlayerCtrl);
        // Preserves matchProp's exact positive-form behavior (no defenderKnown/defenderCtrl fallback).
        simple("ControlledBy TriggeredDefendingPlayer", K::TriggeredDefenderCtrlOnly);
        simple("OppCtrl", K::OppCtrl);
        simple("YouDontCtrl", K::OppCtrl);
        simple("YouOwn", K::YouOwn);
        simple("YouDontOwn", K::OppOwn);
        simple("OppOwn", K::OppOwn);
        simple("OwnerDoesntControl", K::OwnerDoesntControl);
        simple("NotDefinedTargeted", K::TargetedCard, true);
        simple("targetedBy", K::TargetedCard);
        simple("Other", K::Other);
        simple("StrictlyOther", K::Other);
        simple("otherAbility", K::Other);
        simple("Self", K::IsSource);
        simple("StrictlySelf", K::IsSource);
        simple("EffectSource", K::IsSource);
        simple("Above", K::Above);
        simple("DirectlyAbove", K::DirectlyAbove);
        simple("modified", K::Modified);
        simple("!modified", K::Modified, true, true);
        simple("ChosenCtrl", K::ChosenCtrl);
        simple("ChosenCard", K::ChosenCard);
        simple("ChosenCardStrict", K::ChosenCard);
        simple("!ChosenCard", K::ChosenCard, true, true);
        simple("nonChosenCard", K::ChosenCard, true);
        simple("ChosenType", K::ChosenType);
        simple("IsNotChosenType", K::IsNotChosenType);
        simple("ChosenColor", K::ChosenColor);
        simple("NamedCard", K::NamedCard);
        simple("IsCommander", K::IsCommander);
        simple("IsNotCommander", K::IsCommander, true);
        simple("IsRingbearer", K::IsRingbearer);
        simple("!IsRingbearer", K::IsRingbearer, true, true);

        // Attachments
        simple("EquippedBy", K::SourceAttachedTo);
        simple("EnchantedBy", K::SourceAttachedTo);
        simple("AttachedBy", K::SourceAttachedTo);
        simple("!EquippedBy", K::SourceAttachedTo, true, true);
        simple("!EnchantedBy", K::SourceAttachedTo, true, true);
        simple("!AttachedBy", K::SourceAttachedTo, true, true);
        simple("FortifiedBy", K::FortifiedBy);
        simple("!FortifiedBy", K::FortifiedBy, true, true);
        simple("CanEnchantSource", K::CanEnchantSource);
        simple("CanBeEnchantedBy", K::CanBeEnchantedBy);
        simple("CanEnchantEquippedBy", K::CanEnchantEquippedBy);
        simple("EquippedByEnchanted", K::EquippedByEnchanted);
        simple("EquippedByTargeted", K::EquippedByTargeted);
        simple("equipped", K::Equipped);
        simple("!equipped", K::Equipped, true, true);
        simple("enchanted", K::Enchanted);
        simple("!enchanted", K::Enchanted, true, true);
        simple("Attached", K::Attached);
        simple("!Attached", K::Attached, true, true);
        simple("AttachedHere", K::AttachedHere);
        simple("Paired", K::Paired);
        simple("PairedWith", K::PairedWith);

        // Tap, combat, damage
        simple("tapped", K::Tapped);
        simple("untapped", K::Tapped, true);
        simple("DefenderCtrl", K::DefenderCtrl);
        simple("attacking", K::Attacking);
        simple("!attacking", K::Attacking, true, true);
        simple("attackedThisCombat", K::Attacking);
        simple("blockedThisCombat", K::BlockedThisCombat);
        simple("blocking", K::BlockedThisCombat);
        simple("unblocked", K::Unblocked);
        simple("blocked", K::Blocked);
        simple("gotBlockedThisTurn", K::Blocked);
        simple("blockingSource", K::BlockingSource);
        simple("blockingSelf", K::BlockingSource);
        simple("blockedBySource", K::BlockedBySource);
        simple("blockedBySourceLKI", K::BlockedBySource);
        simple("blockedBySourceThisTurn", K::BlockedBySource);
        simple("blockedThisTurn", K::BlockedThisTurn);
        simple("blockedByThisTurn", K::BlockedThisTurn);
        simple("turnedFaceUpThisTurn", K::TurnedFaceUpThisTurn);
        simple("!turnedFaceUpThisTurn", K::TurnedFaceUpThisTurn, true, true);
        simple("!blockedThisTurn", K::BlockedThisTurn, true, true);
        simple("blockedOrBeenBlockedSinceYourLastUpkeep", K::BlockedSinceUpkeep);
        simple("blockingRemembered", K::BlockingRemembered);
        simple("blockedRemembered", K::BlockedRemembered);
        simple("blockedByRemembered", K::BlockedByRemembered);
        simple("isBlockedByRemembered", K::BlockedByRemembered);
        simple("DefenderCtrlForRemembered", K::DefenderCtrlForRemembered);
        simple("blockingTriggeredAttacker", K::BlockingTriggeredAttacker);
        simple("attackingYou", K::AttackingYou);
        simple("!attackingYou", K::AttackingYou, true, true);
        simple("attackingYouOrYourPW", K::AttackingYouOrYourPW);
        simple("attackingYouOrYourPWLKI", K::AttackingYouOrYourPWLKI);
        simple("blockingCreatureYouCtrl", K::BlockingYouCtrl);
        simple("blockingEnchanted", K::BlockingAttachedSource);
        simple("blockingEquipped", K::BlockingAttachedSource);
        simple("IsGoaded", K::IsGoaded);
        simple("enlisted", K::Enlisted);
        simple("enlistedThisCombat", K::Enlisted);
        simple("attackersBandedWith", K::AttackersBandedWith);
        simple("hadToAttackThisCombat", K::HadToAttackThisCombat);
        simple("TriggeredAttackers", K::TriggeredAttackers);
        simple("NotDefinedTriggeredAttackers", K::TriggeredAttackers, true);
        simple("attackedYouThisTurn", K::AttackedYouThisTurn);
        simple("attackingSame", K::AttackingSame);
        simple("attackedBattleThisTurn", K::AttackedBattleThisTurn);
        simple("attackingBattle", K::AttackingBattle);
        simple("attackingAlone", K::AttackingAlone);
        simple("blockingAlone", K::BlockingAlone);
        simple("attackedThisTurn", K::AttackedThisTurn);
        simple("!attackedThisTurn", K::AttackedThisTurn, true, true);
        simple("attackedLastTurn", K::AttackedLastTurn);
        simple("!attackedLastTurn", K::AttackedLastTurn, true, true);
        simple("isDamaged", K::DealtDamageMarked);
        simple("!isDamaged", K::DealtDamageMarked, true, true);
        simple("Damaged", K::DealtDamageMarked);
        simple("wasDealtDamageThisTurn", K::DealtDamageMarked);
        simple("wasDealtNonCombatDamageThisTurn", K::WasDealtNonCombatDamage);
        simple("dealtDamageThisTurn", K::DealtDamageByThisTurn);
        simple("dealtDamageToYouThisTurn", K::DealtDamageToYouThisTurn);
        simple("dealtDamageToOppThisTurn", K::DealtDamageToOppThisTurn);
        simple("dealtDamagetoAny", K::DealtDamageToAny);
        simple("dealtCombatDamageThisTurn", K::DealtCombatDamageByThisTurn);
        simple("dealtCombatDamageThisTurn Creature", K::DealtCombatDamageToCreature);
        simple("dealtCombatDamageThisTurn Player", K::DealtCombatDamageToPlayer);
        simple("dealtCombatDamageThisTurn You", K::DealtCombatDamageToYou);
        simple("dealtCombatDamagetoAny", K::DealtCombatDamageToAny);

        // Zones & zone edges
        simple("inZoneStack", K::InZoneStack);
        simple("inZoneBattlefield", K::InZoneBattlefield);
        simple("inRealZoneBattlefield", K::InRealZoneBattlefield);
        sub("inZoneHand", K::InZone, static_cast<uint8_t>(ZoneKind::Hand));
        sub("inRealZoneHand", K::InZone, static_cast<uint8_t>(ZoneKind::Hand));
        sub("inZoneGraveyard", K::InZone, static_cast<uint8_t>(ZoneKind::Grave));
        sub("inRealZoneGraveyard", K::InZone, static_cast<uint8_t>(ZoneKind::Grave));
        sub("inZoneExile", K::InZone, static_cast<uint8_t>(ZoneKind::Exile));
        sub("inRealZoneExile", K::InZone, static_cast<uint8_t>(ZoneKind::Exile));
        sub("inZoneLibrary", K::InZone, static_cast<uint8_t>(ZoneKind::Deck));
        simple("TopLibrary", K::TopLibrary);
        simple("TopGraveyard", K::TopGraveyard);
        simple("TopGraveyardCreature", K::TopGraveyardCreature);
        simple("BottomLibrary", K::BottomLibrary);
        simple("BottomGraveyard", K::BottomGraveyard);

        // Memory, imprint, exile, trigger objects
        simple("IsRemembered", K::IsRemembered);
        simple("Remembered", K::IsRemembered);
        simple("IsTriggerRemembered", K::IsRemembered);
        simple("!IsRemembered", K::IsRemembered, true, true);
        simple("TriggeredCards", K::TriggeredCards);
        sub("TriggeredCard", K::TriggerObject, static_cast<uint8_t>(TriggerObject::Card));
        sub("TriggeredAttacker", K::TriggerObject, static_cast<uint8_t>(TriggerObject::Attacker));
        sub("TriggeredNewCard", K::TriggerObject, static_cast<uint8_t>(TriggerObject::NewCard));
        sub("TriggeredTarget", K::TriggerObject, static_cast<uint8_t>(TriggerObject::Target));
        sub("NotDefinedTriggeredCard", K::TriggerObject, static_cast<uint8_t>(TriggerObject::Card), true);
        sub("NotDefinedTriggeredTarget", K::TriggerObject, static_cast<uint8_t>(TriggerObject::Target), true);
        sub("NotDefinedTriggeredAttacker", K::TriggerObject, static_cast<uint8_t>(TriggerObject::Attacker), true);
        simple("IsImprinted", K::IsImprinted);
        simple("!IsImprinted", K::IsImprinted, true, true);
        simple("ExiledWithSource", K::ExiledWithSource);
        simple("ExiledWithSourceLKI", K::ExiledWithSource);
        simple("ExiledWithEffectSource", K::ExiledWithSource);
        simple("!ExiledWithSource", K::ExiledWithSource, true, true);
        simple("!ExiledWithSourceLKI", K::ExiledWithSource, true, true);
        simple("!ExiledWithEffectSource", K::ExiledWithSource, true, true);
        simple("HauntedBy", K::HauntedBy);
        simple("!HauntedBy", K::HauntedBy, true, true);
        simple("ExiledByYou", K::ExiledByYou);

        // Cast / state / card flags
        simple("firstTurnControlled", K::FirstTurnControlled);
        simple("cameUnderControlSinceLastUpkeep", K::CameUnderControlSinceLastUpkeep);
        simple("CastSaSource", K::CastSaSource);
        simple("CastSaSource$CardManaCost", K::CastSaSourceManaCost);
        simple("faceDown", K::FaceDown);
        simple("!faceDown", K::FaceDown, true, true);
        simple("faceUp", K::FaceDown, true);
        simple("!faceUp", K::FaceDown, false, true);
        simple("HasCounters", K::HasCounters);
        simple("!HasCounters", K::HasCounters, true, true);
        simple("IsMonstrous", K::IsMonstrous);
        simple("DrawnThisTurn", K::DrawnThisTurn);
        simple("ThisTurnEnteredYourHand", K::ThisTurnEnteredYourHand);
        simple("suspended", K::Suspended);
        simple("AdventureCard", K::AdventureCard);
        simple("Adventure", K::Adventure);
        simple("surveilledThisTurn", K::SurveilledThisTurn);
        simple("DoubleFaced", K::DoubleFaced);
        simple("Transformed", K::Transformed);
        simple("NoAbilities", K::NoAbilities);
        simple("IsRenowned", K::IsRenowned);
        simple("milledThisTurn", K::MilledThisTurn);
        simple("DiscardedThisTurn", K::DiscardedThisTurn);
        simple("Teamwork", K::Teamwork);
        simple("bargained", K::Bargained);
        simple("escaped", K::Escaped);
        simple("surged", K::Surged);
        simple("IsSolved", K::IsSolved);
        simple("exertedThisTurn", K::ExertedThisTurn);
        simple("notExertedThisTurn", K::ExertedThisTurn, true);
        simple("SecondSpellCastThisTurn", K::SecondSpellCastThisTurn);
        simple("CrewedThisTurn", K::CrewedThisTurn);
        simple("SaddledThisTurn", K::SaddledThisTurn);
        simple("IsSaddled", K::SaddledThisTurn);
        simple("harnessed", K::Harnessed);
        simple("tributeDeclined", K::TributeDeclined);
        simple("HasDevoured", K::HasDevoured);
        simple("FullyUnlocked", K::FullyUnlocked);
        simple("IsSuspected", K::IsSuspected);
        simple("foretold", K::Foretold);
        simple("prepared", K::Prepared);
        simple("IsPrepared", K::Prepared);
        simple("token", K::Token);
        simple("nonToken", K::Token, true);
        simple("!token", K::Token, true, true);
        simple("copiedSpell", K::CopiedSpell);
        simple("nonCopiedSpell", K::CopiedSpell, true);
        simple("kicked", K::Kicked);
        simple("Kicked", K::Kicked);
        simple("madness", K::Madness);
        simple("PromisedGift", K::PromisedGift);
        simple("IsUnearthed", K::IsUnearthed);
        simple("ThisTurnCast", K::ThisTurnCast);
        simple("activated", K::Activated);
        simple("blitzed", K::Blitzed);
        simple("impended", K::Impended);
        simple("dashed", K::Dashed);
        simple("warped", K::Warped);
        simple("webSlinged", K::WebSlinged);
        simple("extraCostRepeated", K::ExtraCostRepeated);
        simple("evoked", K::Evoked);
        sub("wasCastFromHand", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Hand), false, false, 0);
        sub("wasCastFromTheirHand", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Hand), false, false, 0);
        sub("wasCastFromYourHand", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Hand), false, false, 1);
        sub("wasCastFromYourHandByYou", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Hand), false, false, 1);
        sub("!wasCastFromYourHand", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Hand), true, true, 1);
        sub("wasCastFromExile", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Exile), false, false, 0);
        sub("wasCastFromGraveyard", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Grave), false, false, 0);
        sub("wasCastFromYourGraveyard", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Grave), false, false, 1);
        sub("wasCastFromYourGraveyardByYou", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Grave), false, false,
            1);
        sub("wasCastFromGraveyardByYou", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Grave), false, false, 1);
        sub("wasCastFromYourLibrary", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Deck), false, false, 1);
        sub("wasCastFromCommand", K::WasCastFromZone, static_cast<uint8_t>(ZoneKind::Command), false, false, 0);
        simple("wasCast", K::WasCast);
        simple("wasCastByYou", K::WasCastByYou);
        simple("hasXCost", K::HasXCost);

        // Type/group predicates
        simple("Historic", K::Historic);
        simple("Outlaw", K::Outlaw);
        simple("nonOutlaw", K::Outlaw, true);
        simple("Permanent", K::Permanent);
        simple("nonPermanent", K::Permanent, true);
        simple("Party", K::Party);
        simple("hasABasicLandType", K::HasABasicLandType);
        simple("hasANonBasicLandType", K::HasANonBasicLandType);

        // Power vs toughness exact forms
        pvt("equalPT", C::EQ);
        pvt("powerGEtoughness", C::GE);
        pvt("powerLEtoughness", C::LE);
        pvt("powerEQtoughness", C::EQ);
        pvt("powerLTtoughness", C::LT);
        pvt("powerGTtoughness", C::GT);

        // Alt cost shorthand flags
        add("prowled", {K::AltCostKind, 0, C::EQ, 0, 0, 0, 0});
        add("sneaked", {K::AltCostKind, 0, C::EQ, 0, 0, 0, 0});
        add("spectacle", {K::AltCostKind, 0, C::EQ, 0, 0, 0, 0});
        return t;
    }();
    return table;
}

detail::CompiledProp compileProp(const QString &rawProp,
                                 QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache)
{
    using K = detail::CompiledProp::Kind;
    using CmpOp = detail::CompiledProp::CmpOp;
    detail::CompiledProp out;
    bool outerNegated = false;
    bool hadBang = false;
    int bangCount = 0;
    QString current = rawProp;

    auto finish = [&](detail::CompiledProp cp) {
        cp.negated = static_cast<uint8_t>((cp.negated != 0) != outerNegated);
        cp.hadLeadingBang = static_cast<uint8_t>((cp.hadLeadingBang != 0) || hadBang);
        return cp;
    };

    for (int depth = 0; depth < 16; ++depth) {
        const QString prop = expandPlayerRefProp(current);
        if (const auto it = exactPropTable().constFind(prop); it != exactPropTable().constEnd()) {
            const ExactPropSpec &spec = it.value();
            out.kind = spec.kind;
            out.subKind = spec.subKind;
            out.cmpOp = spec.cmpOp;
            out.negated = spec.negated;
            out.hadLeadingBang = spec.hadLeadingBang;
            out.greatest = spec.greatest;
            out.value = spec.value;
            if (spec.kind == K::AltCostKind) {
                out.text = prop == QLatin1String("prowled")   ? QStringLiteral("Prowl")
                           : prop == QLatin1String("sneaked") ? QStringLiteral("Sneak")
                                                              : QStringLiteral("Spectacle");
            }
            return finish(out);
        }

        QString manaColor;
        if (parseCanProduceManaColorProp(prop, manaColor)) {
            out.kind = K::CanProduceManaColor;
            const QChar letter = wubrgLetter(manaColor);
            out.subKind = static_cast<uint8_t>((letter.isNull() ? QChar(QLatin1Char('C')) : letter).toLatin1());
            return finish(out);
        }
        if (QString abilitySpec; parseHasAbilityProp(prop, abilitySpec)) {
            out.kind = K::HasAbility;
            const HasAbilitySpec spec = abilitySpec == QLatin1String("Activated.otherAbility")
                                            ? HasAbilitySpec::OtherAbility
                                        : abilitySpec == QLatin1String("Activated.Exhaust") ? HasAbilitySpec::Exhaust
                                        : abilitySpec == QLatin1String("Activated")         ? HasAbilitySpec::Activated
                                        : abilitySpec == QLatin1String("Activated.!hasTapCost") ? HasAbilitySpec::NonTap
                                                                                                : HasAbilitySpec::Tap;
            out.subKind = static_cast<uint8_t>(spec);
            return finish(out);
        }
        if (QString nested; parseIsTargetingProp(prop, nested)) {
            out.kind = K::IsTargeting;
            if (isTargetingPlayerForm(nested)) {
                out.isPlayerForm = 1;
                out.subKind = static_cast<uint8_t>(PlayerSpec::parse(nested).kind);
            } else {
                auto extra = std::make_shared<detail::CompiledPropExtra>();
                extra->nestedText = isTargetingNestedText(nested);
                extra->nested = getOrParseNested(extra->nestedText, nestedCache);
                out.extra = std::move(extra);
            }
            return finish(out);
        }
        if (QString damagedNested; parseDamagedByProp(prop, damagedNested)) {
            out.kind = K::DamagedBy;
            auto extra = std::make_shared<detail::CompiledPropExtra>();
            extra->nestedText = damagedByNested(damagedNested);
            extra->nested = getOrParseNested(extra->nestedText, nestedCache);
            out.extra = std::move(extra);
            return finish(out);
        }
        if (QString prominentType; parseMostProminentCreatureTypeProp(prop, prominentType)) {
            out.kind = K::MostProminentCreatureType;
            out.text = prominentType;
            return finish(out);
        }
        if (QString prominentColor; parseMostProminentColorProp(prop, prominentColor)) {
            out.kind = K::MostProminentColor;
            out.text = prominentColor;
            return finish(out);
        }
        if (prop.startsWith(QLatin1String("OwnedBy ")) || prop.startsWith(QLatin1String("!OwnedBy "))) {
            const bool neg = prop.startsWith(QLatin1Char('!'));
            out.kind = K::OwnedByPlayerSpec;
            out.negated = static_cast<uint8_t>(neg);
            auto extra = std::make_shared<detail::CompiledPropExtra>();
            extra->playerSpec = ownerSpec(prop.mid(neg ? 9 : 8));
            out.extra = std::move(extra);
            return finish(out);
        }
        {
            QString controlledWho;
            bool controlledNegated = false;
            if (parseControlledByProp(prop, controlledWho, controlledNegated, nestedCache)) {
                out.negated = static_cast<uint8_t>(controlledNegated);
                QString damagedSel;
                int damagedCount = 0;
                if (parseDamagedController(controlledWho, damagedSel, damagedCount, nestedCache)) {
                    out.kind = K::ControlledByDamagers;
                    out.value = damagedCount;
                    auto extra = std::make_shared<detail::CompiledPropExtra>();
                    extra->nestedText = damagedSel;
                    extra->nested = getOrParseNested(damagedSel, nestedCache);
                    out.extra = std::move(extra);
                } else if (controlledWho == QLatin1String("Player.wasDealtCombatDamageThisTurnBySource")) {
                    out.kind = K::ControlledByDamagedBySource;
                } else {
                    out.kind = K::ControlledByPlayerSpec;
                    auto extra = std::make_shared<detail::CompiledPropExtra>();
                    extra->playerSpec = controllerSpec(controlledWho);
                    out.extra = std::move(extra);
                }
                return finish(out);
            }
        }
        if (QString ccSel, ccOp; parseControllerControlsProp(prop, ccSel, ccOp, out.value)) {
            out.kind = K::ControllerControls;
            out.text = ccSel;
            out.cmpOp = ccOp.isEmpty() ? CmpOp::GE : cmpOpFromString(ccOp);
            return finish(out);
        }
        {
            QString enteredUnderWho;
            bool enteredUnderNegated = false;
            if (parseEnteredUnderProp(prop, enteredUnderWho, enteredUnderNegated)) {
                out.kind = K::EnteredUnderPlayerSpec;
                out.negated = static_cast<uint8_t>(enteredUnderNegated);
                auto extra = std::make_shared<detail::CompiledPropExtra>();
                extra->playerSpec = PlayerSpec::parse(enteredUnderWho);
                out.extra = std::move(extra);
                return finish(out);
            }
        }
        {
            QString from;
            bool enteredNegated = false;
            if (parseEnteredProp(prop, from, enteredNegated)) {
                out.kind = K::EnteredThisTurn;
                out.text = from;
                out.negated = static_cast<uint8_t>(enteredNegated);
                return finish(out);
            }
        }
        if (prop.startsWith(QLatin1String("countersReceivedThisTurn_"))) {
            QString op;
            QString kind;
            int number = 0;
            if (parseCountersReceivedProp(prop, op, number, kind)) {
                out.kind = K::CountersReceived;
                out.cmpOp = cmpOpFromString(op);
                out.value = number;
                out.text = kind;
            } else {
                out.kind = K::Unknown;
            }
            return finish(out);
        }
        if (QString chosenMode; parseChosenModeProp(prop, chosenMode)) {
            out.kind = K::ChosenMode;
            out.text = chosenMode;
            return finish(out);
        }
        if (const QString hostWord = attachedToWord(prop); !hostWord.isEmpty()) {
            out.kind = K::AttachedToType;
            if (hostWord == QLatin1String("Permanent") || hostWord == QLatin1String("Card")) {
                out.value = 1;
            } else {
                out.text = hostWord;
            }
            return finish(out);
        }
        if (QString attachKeyword, attachNested; parseAttachmentProp(prop, attachKeyword, attachNested)) {
            if (attachKeyword == QLatin1String("AttachedTo")) {
                out.kind = K::AttachedToSelector;
                const PlayerHostKind hostKind = playerHostKindOf(attachNested);
                if (hostKind != PlayerHostKind::None) {
                    out.subKind = static_cast<uint8_t>(hostKind);
                } else {
                    auto extra = std::make_shared<detail::CompiledPropExtra>();
                    extra->nestedText = attachNested;
                    extra->nested = getOrParseNested(attachNested, nestedCache);
                    out.extra = std::move(extra);
                }
            } else {
                out.kind = K::AttachedCards;
                const AttachKind kind = attachKeyword == QLatin1String("EnchantedBy")           ? AttachKind::Aura
                                        : attachKeyword.startsWith(QLatin1String("EquippedBy")) ? AttachKind::Equipment
                                        : attachKeyword == QLatin1String("FortifiedBy") ? AttachKind::Fortification
                                                                                        : AttachKind::Any;
                out.subKind = static_cast<uint8_t>(kind);
                auto extra = std::make_shared<detail::CompiledPropExtra>();
                extra->nestedText = attachNested;
                extra->nested = getOrParseNested(attachNested, nestedCache);
                out.extra = std::move(extra);
            }
            return finish(out);
        }
        if (QString op; parseAttackedThisCombatCount(prop, op, out.value)) {
            out.kind = K::AttackedThisCombatCount;
            out.cmpOp = cmpOpFromString(op);
            return finish(out);
        }
        {
            QString attackingWho;
            bool attackingNegated = false;
            if (parseAttackingPlayerProp(prop, attackingWho, attackingNegated)) {
                out.kind = K::AttackingPlayer;
                out.negated = static_cast<uint8_t>(attackingNegated);
                auto extra = std::make_shared<detail::CompiledPropExtra>();
                extra->playerSpec = PlayerSpec::parse(attackingWho);
                out.extra = std::move(extra);
                return finish(out);
            }
        }
        if (QString partner; parseCombatValidProp(prop, partner)) {
            out.kind = K::BlockPartners;
            const BlockPartnerKind kind =
                prop.startsWith(QLatin1String("blockingValid"))          ? BlockPartnerKind::BlockingNow
                : prop.startsWith(QLatin1String("blockedValidThisTurn")) ? BlockPartnerKind::BlockedValidThisTurn
                                                                         : BlockPartnerKind::BlockedByValidThisTurn;
            out.subKind = static_cast<uint8_t>(kind);
            if (isDefinedReference(partner)) {
                out.value = partner == QLatin1String("ParentTarget") ? BlockPartnerRefParentTarget
                            : partner == QLatin1String("Targeted")   ? BlockPartnerRefTargeted
                                                                     : BlockPartnerRefOtherDefined;
            } else {
                out.value = BlockPartnerRefSelector;
                auto extra = std::make_shared<detail::CompiledPropExtra>();
                extra->nestedText = partner;
                extra->nested = getOrParseNested(partner, nestedCache);
                out.extra = std::move(extra);
            }
            return finish(out);
        }
        {
            int fact = 0;
            int atLeast = 0;
            if (parseManaFromProp(prop, fact, atLeast)) {
                out.kind = K::ManaFrom;
                out.subKind = static_cast<uint8_t>(fact);
                out.value = atLeast;
                return finish(out);
            }
        }
        if (const QString altKind = altCostKindWord(prop); !altKind.isEmpty()) {
            out.kind = K::AltCostKind;
            out.text = altKind;
            return finish(out);
        }
        if (parseTopGraveyardDepthProp(prop, out.value)) {
            out.kind = K::TopGraveyardDepth;
            return finish(out);
        }
        if (QString edgeZone, edgeType; parseEdgeTypeProp(prop, edgeZone, edgeType)) {
            out.kind = K::ZoneEdgeType;
            out.isLibrary = static_cast<uint8_t>(edgeZone.endsWith(QLatin1String("Library")));
            out.isTop = static_cast<uint8_t>(edgeZone.startsWith(QLatin1String("Top")));
            out.text = edgeType;
            return finish(out);
        }
        if (parseKickedCountProp(prop, out.value)) {
            out.kind = K::KickedCount;
            return finish(out);
        }
        if (parseManaCostProp(prop, out.value)) {
            out.kind = K::ManaCostExactGeneric;
            return finish(out);
        }
        if (QString manaOp; parseManaSpentProp(prop, manaOp, out.value)) {
            out.kind = K::ManaSpent;
            out.cmpOp = cmpOpFromString(manaOp);
            return finish(out);
        }
        {
            ColorKind colorKind = ColorKind::HasColor;
            QString colorName;
            if (compileColorProp(prop, colorKind, colorName)) {
                out.kind = K::Color;
                out.subKind = static_cast<uint8_t>(colorKind);
                out.text = colorName;
                return finish(out);
            }
        }
        {
            QString stat;
            QString numOp;
            QString rhsStat;
            bool isX = false;
            int number = 0;
            if (parseNumeric(prop, stat, numOp, number, isX, true, true, true, nullptr, &rhsStat)) {
                out.kind = K::Numeric;
                out.stat = statKindFromString(stat);
                out.rhsStat = rhsStat.isEmpty() ? detail::CompiledProp::StatKind::None : statKindFromString(rhsStat);
                int modulus = 0;
                int remainder = 0;
                out.cmpOp = cmpOpFromString(numOp, &modulus, &remainder);
                out.isX = static_cast<uint8_t>(isX);
                out.value = out.cmpOp == CmpOp::Modulo ? modulus : number;
                out.value2 = remainder;
                return finish(out);
            }
        }
        {
            QString keyword;
            bool flag = false;
            if (parseKeywordProp(prop, keyword, flag)) {
                out.kind = K::Keyword;
                out.text = keyword;
                out.negated = static_cast<uint8_t>(flag);
                return finish(out);
            }
        }
        {
            QString op;
            QString kind;
            QString counterVar;
            int number = 0;
            if (parseCounterProp(prop, op, number, kind, true, true, &counterVar)) {
                out.kind = K::Counter;
                out.cmpOp = cmpOpFromString(op);
                out.value = number;
                out.text = kind;
                out.isX = static_cast<uint8_t>(!counterVar.isEmpty());
                return finish(out);
            }
        }
        if (typeProps().contains(prop) || subtypeProps().contains(prop)) {
            out.kind = K::TypeWord;
            out.text = prop;
            return finish(out);
        }
        if (prop.startsWith(QLatin1String("non")) &&
            (typeProps().contains(prop.mid(3)) || subtypeProps().contains(prop.mid(3)))) {
            out.kind = K::TypeWord;
            out.text = prop.mid(3);
            out.negated = 1;
            return finish(out);
        }
        if (QString name; parseNamedProp(prop, name)) {
            out.kind = K::Named;
            out.text = name;
            return finish(out);
        }
        if (const TriggerObject object = triggerObjectOf(prop); object != TriggerObject::None) {
            out.kind = K::TriggerObject;
            out.subKind = static_cast<uint8_t>(object);
            return finish(out);
        }
        {
            SharesKind sk = SharesKind::None;
            QString sref;
            if (parseSharesProp(prop, sk, sref, nestedCache)) {
                out.kind = K::Shares;
                out.subKind = static_cast<uint8_t>(sk);
                const SharesRefKind refKind = sharesRefKindFromString(sref);
                out.value = static_cast<int>(refKind);
                out.text = sref;
                if (refKind == SharesRefKind::ValidSelector) {
                    out.isValidShareRef = static_cast<uint8_t>(bangCount <= 1);
                    auto extra = std::make_shared<detail::CompiledPropExtra>();
                    extra->nestedText = sref.section(QLatin1Char(' '), 1);
                    extra->nested = getOrParseNested(extra->nestedText, nestedCache);
                    out.extra = std::move(extra);
                }
                return finish(out);
            }
        }
        if (prop.size() > 1 && prop.startsWith(QLatin1Char('!'))) {
            outerNegated = !outerNegated;
            hadBang = true;
            ++bangCount;
            current = prop.mid(1);
            continue;
        }
        out.kind = K::Unknown;
        return finish(out);
    }
    out.kind = K::Unknown;
    return finish(out);
}

QList<detail::CompiledProp> compileTermProps(const QStringList &props,
                                             QHash<QString, std::shared_ptr<const ValidSelector>> *nestedCache)
{
    QList<detail::CompiledProp> out;
    out.reserve(props.size());
    for (const QString &raw : props) {
        out.append(compileProp(raw, nestedCache));
    }
    return out;
}

} // namespace

QStringList ValidSelector::precompiledNestedTexts() const
{
    QStringList out;
    for (const Term &term : alternatives) {
        for (const detail::CompiledProp &prop : term.compiledProps) {
            if (prop.extra && prop.extra->nested) {
                out.append(prop.extra->nestedText);
            }
        }
    }
    return out;
}

ValidSelector ValidSelector::withoutPrecompiledNested() const
{
    ValidSelector copy = *this;
    for (Term &term : copy.alternatives) {
        for (detail::CompiledProp &prop : term.compiledProps) {
            if (prop.extra && prop.extra->nested) {
                auto stripped = std::make_shared<detail::CompiledPropExtra>(*prop.extra);
                stripped->nested.reset();
                prop.extra = std::move(stripped);
            }
        }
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
    bool firstRequired = true;
    auto updateRequired = [&](const QString &base, const QStringList &termProps) {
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
        add(base);
        for (const QString &word : termProps) {
            add(word);
        }
        if (firstRequired) {
            selector.required = words;
            firstRequired = false;
        } else {
            selector.required.removeIf([&words](const QString &word) { return !words.contains(word); });
        }
    };
    // `\,` is a comma inside a card name (`namedToothy\, Imaginary Friend`); it is kept as kEscapedComma until the
    // name is read, so it does not split the alternatives.
    QString unsplit = text.trimmed().replace(QStringLiteral("\\,"), QString(kEscapedComma));
    if (!protectSentenceKeywords(unsplit)) {
        selector.unsupported.append(selector.source);
    }
    for (const QString &alternative : unsplit.split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        Term term;
        QStringList termProps;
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
            termProps = {part};
        } else if (!plusParts.isEmpty()) {
            termProps = plusParts.mid(1);
        } else if (dot >= 0) {
            termProps = splitPropsKeepingValidRefs(part.mid(dot + 1));
        }
        // Forge's `<reference>.<attr>` words compare the candidate with the reference card:
        // `Remembered.sameName` is "shares a name with a remembered card", `Triggered.sameName` is "shares a name with
        // the trigger's card". Rewrite them to the shares-<attr> tests that name the reference; the base named the
        // reference, not the candidate, so it is dropped. Other properties stay on the candidate.
        // Tectonic Instability: `TriggeredCard.sharesControllerWith` is "controlled by the trigger card's controller".
        if (!term.stackAbility && term.base == QLatin1String("TriggeredCard") &&
            termProps.contains(QStringLiteral("sharesControllerWith"))) {
            QStringList props;
            for (const QString &prop : std::as_const(termProps)) {
                props.append(prop == QLatin1String("sharesControllerWith")
                                 ? QStringLiteral("ControlledBy TriggeredCardController")
                                 : prop);
            }
            term.base = QStringLiteral("Card");
            termProps = props;
        }
        if (!term.stackAbility &&
            (term.base == QLatin1String("Remembered") || term.base == QLatin1String("Triggered")) &&
            !termProps.isEmpty()) {
            const QString ref = term.base == QLatin1String("Remembered") ? QStringLiteral("Remembered")
                                                                         : QStringLiteral("TriggeredCard");
            QStringList props;
            bool rewritten = false;
            for (const QString &prop : std::as_const(termProps)) {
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
                termProps = props;
            }
        }
        // `TargetedCard.sameName` / `Targeted.sameName` compare the candidate's name with the effect's target.
        if (!term.stackAbility &&
            (term.base == QLatin1String("Targeted") || term.base == QLatin1String("TargetedCard")) &&
            !termProps.isEmpty()) {
            QStringList props;
            bool rewritten = false;
            for (const QString &prop : std::as_const(termProps)) {
                if (prop == QLatin1String("sameName")) {
                    props.append(QStringLiteral("sharesNameWith Targeted"));
                    rewritten = true;
                } else {
                    props.append(prop);
                }
            }
            if (rewritten) {
                term.base = QStringLiteral("Card");
                termProps = props;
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
            term.compiledProps = compileTermProps(termProps, &nestedCache);
            updateRequired(term.base, termProps);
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
                   parseEnteredProp(p, ef, f) || parseNamedProp(p, named) || parseSharesProp(p, sk, sref, &nestedCache);
        };
        // `CastSa Spell.<prop>`: the card was cast as a spell; its properties are the cast record's, read as Card's.
        if (term.base == QLatin1String("CastSa Spell") && !termProps.isEmpty()) {
            term.base = QStringLiteral("Card");
        }
        // A bare property with no base is a property of the card itself (`harnessed`, `!ChosenCard`): read it as
        // `Card.<prop>` so the generic `!` reader and matchCompiledProp handle it. A type word of the type table
        // keeps its base meaning; a shape-only word (`FullyUnlocked`) is a property when the lists above know it.
        if (termProps.isEmpty() && term.base != QLatin1String("Emblem") && !isTargetedBase(term.base) &&
            !isAnyBase(term.base) && !term.stackAbility && !isSpellBase(term.base) && !memoryBase &&
            !typeProps().contains(term.base) && !subtypeProps().contains(term.base) &&
            (known(term.base, true) || (term.base.startsWith(QLatin1Char('!')) && known(term.base.mid(1), true)))) {
            termProps = {term.base};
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
            for (const QString &raw : std::as_const(termProps)) {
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
            termProps = expanded;
        }
        for (const QString &prop : std::as_const(termProps)) {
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
        term.compiledProps = compileTermProps(termProps, &nestedCache);
        updateRequired(term.base, termProps);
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
        for (const detail::CompiledProp &prop : term.compiledProps) {
            if (prop.kind == detail::CompiledProp::Kind::Keyword && !prop.hadLeadingBang &&
                !names.contains(prop.text)) {
                names.append(prop.text);
            }
        }
    }
    return names;
}

static Match
matchCompiledProp(const detail::CompiledProp &prop, const CardFacts &card, const std::optional<int> &boundX);

/// greatestPower[ControlledBy<Who>] / leastPower[ControlledBy<Who>]: the card's power is the greatest (least) of
/// the compared set. The set is the board's creatures (Forge filters CREATURES); a ControlledBy qualifier keeps
/// those of the named players and, like Forge, requires the card itself to be one of them. Ties all match: only a
/// strictly greater (smaller) power fails.
Match powerExtremeProp(ExtremeQualifier qualifier, const CardFacts &card, bool greatest)
{
    if (!card.powerKnown) {
        return Match::Unknown;
    }
    if (qualifier == ExtremeQualifier::None) {
        const int extreme = greatest ? card.boardData().powerExtremes.allMax : card.boardData().powerExtremes.allMin;
        if (greatest ? card.power < extreme : card.power > extreme) {
            return Match::No; // a greater (smaller) creature was read, whatever else is unknown
        }
        if (!card.boardData().powerExtremes.allKnown) {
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
    int controller = card.controllerId;
    switch (qualifier) {
        case ExtremeQualifier::You: {
            const int you =
                card.sourceControllerId >= 0 ? card.sourceControllerId : (card.youControl ? card.controllerId : -1);
            if (you < 0 || controller != you) {
                return Match::No;
            }
            controller = you;
            break;
        }
        case ExtremeQualifier::CardController:
            if (controller < 0 || card.sourceControllerId < 0) {
                return Match::Unknown;
            }
            if (controller != card.sourceControllerId) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::Targeted:
            if (!card.targetPlayerKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTarget) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::Remembered:
            if (!card.rememberedPlayerKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByRememberedPlayer) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::TriggeredPlayer:
            if (!card.triggeredPlayerKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTriggeredPlayer) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::TriggeredTarget:
            if (!card.triggeredTargetKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTriggeredTarget) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::TriggeredDefendingPlayer:
            if (!card.triggeredDefenderKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTriggeredDefender) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::None:
        case ExtremeQualifier::Opponent:
            return Match::Unknown;
    }
    if (controller < 0) {
        return Match::Unknown;
    }
    const QHash<int, int> &byController =
        greatest ? card.boardData().powerExtremes.maxByController : card.boardData().powerExtremes.minByController;
    const auto it = byController.constFind(controller);
    if (it != byController.cend() && (greatest ? card.power < it.value() : card.power > it.value())) {
        return Match::No; // a greater (smaller) creature of that controller was read
    }
    if (it == byController.cend() || card.boardData().powerExtremes.unknownControllers.contains(controller)) {
        return card.boardData().powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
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
    if (!card.boardData().boardSummary.known) {
        return boardReadMiss();
    }
    for (const QString &prominent : card.boardData().boardSummary.mostProminentColors) {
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
    if (!card.boardData().boardSummary.creatureTypesKnown) {
        return card.boardData().boardSummary.known ? Match::Unknown : boardReadMiss();
    }
    for (const QString &prominent : card.boardData().boardSummary.mostProminentCreatureTypes) {
        if (prominent.compare(type, Qt::CaseInsensitive) == 0) {
            return Match::Yes;
        }
    }
    return Match::No;
}

/// leastToughness[ControlledBy<Who>] / greatestToughness[ControlledBy<Who>]: the toughness twin of
/// powerExtremeProp over the same board read (a card's P/T is read together).
Match toughnessExtremeProp(ExtremeQualifier qualifier, const CardFacts &card, bool greatest)
{
    if (!card.powerKnown) {
        return Match::Unknown;
    }
    if (qualifier == ExtremeQualifier::None) {
        const int extreme =
            greatest ? card.boardData().powerExtremes.allMaxToughness : card.boardData().powerExtremes.allMinToughness;
        if (greatest ? card.toughness < extreme : card.toughness > extreme) {
            return Match::No; // a greater (smaller) creature was read, whatever else is unknown
        }
        if (!card.boardData().powerExtremes.allKnown) {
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
    int controller = card.controllerId;
    switch (qualifier) {
        case ExtremeQualifier::You: {
            const int you =
                card.sourceControllerId >= 0 ? card.sourceControllerId : (card.youControl ? card.controllerId : -1);
            if (you < 0 || controller != you) {
                return Match::No;
            }
            controller = you;
            break;
        }
        case ExtremeQualifier::Opponent:
            if (!card.youControlKnown) {
                return Match::Unknown;
            }
            if (card.youControl) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::CardController:
            if (controller < 0 || card.sourceControllerId < 0) {
                return Match::Unknown;
            }
            if (controller != card.sourceControllerId) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::Targeted:
            if (!card.targetPlayerKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTarget) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::Remembered:
            if (!card.rememberedPlayerKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByRememberedPlayer) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::TriggeredPlayer:
            if (!card.triggeredPlayerKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTriggeredPlayer) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::TriggeredDefendingPlayer:
            if (!card.triggeredDefenderKnown) {
                return Match::Unknown;
            }
            if (!card.controlledByTriggeredDefender) {
                return Match::No;
            }
            break;
        case ExtremeQualifier::None:
        case ExtremeQualifier::TriggeredTarget:
            return Match::Unknown;
    }
    if (controller < 0) {
        return Match::Unknown;
    }
    const QHash<int, int> &byController = greatest ? card.boardData().powerExtremes.maxToughnessByController
                                                   : card.boardData().powerExtremes.minToughnessByController;
    const auto it = byController.constFind(controller);
    if (it != byController.cend() && (greatest ? card.toughness < it.value() : card.toughness > it.value())) {
        return Match::No;
    }
    if (it == byController.cend() || card.boardData().powerExtremes.unknownControllers.contains(controller)) {
        return card.boardData().powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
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
    const int extreme = card.boardData().powerExtremes.allMinCMC;
    if (card.cmc > extreme) {
        return Match::No;
    }
    if (!card.boardData().powerExtremes.cmcAllKnown) {
        return card.boardData().powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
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
    const int extreme = card.boardData().powerExtremes.greatestCreatureCMC;
    if (card.cmc < extreme) {
        return Match::No;
    }
    if (!card.boardData().powerExtremes.cmcAllKnown) {
        return card.boardData().powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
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
    const bool known =
        card.youOwn ? card.boardData().powerExtremes.yourYardKnown : card.boardData().powerExtremes.oppYardKnown;
    const int extreme =
        card.youOwn ? card.boardData().powerExtremes.yourYardMaxPower : card.boardData().powerExtremes.oppYardMaxPower;
    if (card.power < extreme) {
        return Match::No;
    }
    if (!known) {
        return card.boardData().powerExtremes.allKnown ? Match::Unknown : boardReadMiss();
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
    const CardFacts::ManaValueRef &ref = card.coldData().rememberedRef.names.manaValues;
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
Match attackingPlayerMatch(const PlayerSpec &spec, const CardFacts &card)
{
    if (!card.attacking) {
        return Match::No; // no attack, no defender
    }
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
            return single(card.coldData().ownedBy.chosen);
        case PlayerSpec::Kind::TargetedPlayer:
            return single(card.coldData().ownedBy.targeted);
        case PlayerSpec::Kind::TriggeredPlayer:
            return single(card.coldData().ownedBy.triggered);
        case PlayerSpec::Kind::TriggeredTarget:
            return single(card.coldData().ownedBy.triggeredTarget);
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
            return single(card.coldData().ownedBy.triggeredDefender);
        case PlayerSpec::Kind::EnchantedPlayer:
            return single(card.coldData().sourceEnchantedPlayerId);
        default:
            // ParentTarget is read as the chain's targeted player.
            return spec.form == QLatin1String("ParentTarget") ? single(card.coldData().ownedBy.parentTarget)
                                                              : Match::Unknown;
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
    for (const detail::CompiledProp &prop : term.compiledProps) {
        // Keep evaluating every property so boardReadMissCount() stays accurate for KeepableRead.
        result = both(result, matchCompiledProp(prop, card, boundX));
    }
    return result;
}

/// `hasAbility Activated[.hasTapCost]` from the card's facts. A found ability is
/// certain; a No needs the whole list.
Match matchHasAbility(HasAbilitySpec spec, const CardFacts &card)
{
    switch (spec) {
        case HasAbilitySpec::OtherAbility:
            return card.hasOtherActivatedAbility  ? Match::Yes
                   : card.activatedAbilitiesKnown ? Match::No
                                                  : Match::Unknown;
        case HasAbilitySpec::Exhaust:
            return card.hasExhaustAbility ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
        case HasAbilitySpec::Activated:
            return card.hasActivatedAbility ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
        case HasAbilitySpec::NonTap:
            return card.hasNonTapActivatedAbility ? Match::Yes
                   : card.activatedAbilitiesKnown ? Match::No
                                                  : Match::Unknown;
        case HasAbilitySpec::Tap:
            return card.hasTapAbility ? Match::Yes : card.activatedAbilitiesKnown ? Match::No : Match::Unknown;
    }
    return Match::Unknown;
}

/// `canProduceSameManaTypeWith`: the card can produce one of the mana types the source card can (Forge's
/// Card.canProduceSameManaTypeWith(source), which also needs the card itself to have a mana ability).
Match matchCanProduceSameManaTypeWith(const CardFacts &card)
{
    if (card.manaFactsKnown && !card.hasManaAbility) {
        return Match::No;
    }
    for (const QString &type : card.producedMana) {
        if (card.coldData().sourceProducedMana.contains(type)) {
            return Match::Yes;
        }
    }
    return card.producedManaKnown && card.sourceProducedManaKnown ? Match::No : Match::Unknown;
}

bool readNumericStat(detail::CompiledProp::StatKind kind, const CardFacts &card, int &out)
{
    using StatKind = detail::CompiledProp::StatKind;
    switch (kind) {
        case StatKind::Cmc:
            out = card.cmc;
            return card.cmcKnown;
        case StatKind::Power:
            out = card.power;
            return card.powerKnown;
        case StatKind::Toughness:
            out = card.toughness;
            return card.powerKnown;
        case StatKind::BasePower:
            out = card.basePower;
            return card.basePowerKnown;
        case StatKind::BaseToughness:
            out = card.baseToughness;
            return card.basePowerKnown;
        case StatKind::BaseLoyalty:
            out = card.baseLoyalty;
            return card.baseLoyaltyKnown;
        case StatKind::TotalPT:
            out = card.power + card.toughness;
            return card.powerKnown;
        case StatKind::NumColors:
            out = static_cast<int>(card.colors.size());
            return card.colorsKnown;
        case StatKind::NumTypes:
            out = countCardTypes(card.types);
            return card.typesKnown;
        case StatKind::None:
            break;
    }
    out = 0;
    return false;
}

static Match
matchCompiledProp(const detail::CompiledProp &prop, const CardFacts &card, const std::optional<int> &boundX)
{
    using K = detail::CompiledProp::Kind;
    using CmpOp = detail::CompiledProp::CmpOp;
    Match m = Match::Unknown;
    switch (prop.kind) {
        case K::Unknown:
            m = Match::Unknown;
            break;
        case K::HasManaAbility:
            m = card.hasManaAbility ? Match::Yes : card.manaFactsKnown ? Match::No : Match::Unknown;
            break;
        case K::CanProduceManaColor:
            m = card.producedMana.contains(QChar(static_cast<char>(prop.subKind))) ? Match::Yes
                : !card.producedManaKnown                                          ? Match::Unknown
                                                                                   : Match::No;
            break;
        case K::HasAbility:
            m = matchHasAbility(static_cast<HasAbilitySpec>(prop.subKind), card);
            break;
        case K::CanProduceSameManaType:
            m = matchCanProduceSameManaTypeWith(card);
            break;
        case K::IsTargeting:
            m = matchIsTargeting(prop, card);
            break;
        case K::DamagedBy:
            m = matchDamagedBy(prop, card);
            break;
        case K::AttachedToSelector:
            m = matchAttachedTo(prop, card);
            break;
        case K::AttachedCards:
            m = matchAttachedCards(prop, card);
            break;
        case K::ControlledByDamagers:
            if (card.controllerDamagersKnown) {
                const std::shared_ptr<const ValidSelector> attackerSel = resolveNested(prop);
                int hits = 0;
                bool unknown = false;
                for (const CardFacts &attacker : card.coldData().controllerDamagers) {
                    const Match am = attackerSel->matches(attacker);
                    unknown = unknown || am == Match::Unknown;
                    hits += am == Match::Yes ? 1 : 0;
                }
                m = hits >= prop.value ? Match::Yes : unknown ? Match::Unknown : Match::No;
            }
            break;
        case K::ControlledByDamagedBySource:
            m = flagMatch(card.controllerDamagedBySourceKnown, card.controllerDamagedBySource);
            break;
        case K::ControlledByPlayerSpec:
            m = prop.extra ? controllerMatch(prop.extra->playerSpec, card) : Match::Unknown;
            break;
        case K::OwnedByPlayerSpec:
            m = prop.extra ? ownedByMatch(prop.extra->playerSpec, card) : Match::Unknown;
            break;
        case K::EnteredUnderPlayerSpec:
            m = prop.extra ? enteredUnderMatch(prop.extra->playerSpec, card) : Match::Unknown;
            break;
        case K::AttackingPlayer:
            m = prop.extra ? attackingPlayerMatch(prop.extra->playerSpec, card) : Match::Unknown;
            break;
        case K::BlockPartners:
            m = matchBlockPartners(prop, card);
            break;
        case K::Shares: {
            const auto sk = static_cast<SharesKind>(prop.subKind);
            const auto refKind = static_cast<SharesRefKind>(prop.value);
            if (refKind == SharesRefKind::ValidSelector && !(prop.extra && prop.extra->nested)) {
                if (!ValidSelector::parse(prop.extra ? prop.extra->nestedText : QString()).isSupported()) {
                    m = Match::Unknown;
                    break;
                }
            }
            switch (sk) {
                case SharesKind::SharesName:
                    m = matchSharesName(card, refKind, prop.text);
                    break;
                case SharesKind::DoesNotShareName:
                    m = detail::negateMatch(matchSharesName(card, refKind, prop.text));
                    break;
                case SharesKind::SharesCardType:
                    m = matchSharesTypeOf(card, refKind, prop.text, sharedCardTypeWords());
                    break;
                case SharesKind::SharesPermanentType:
                    m = matchSharesTypeOf(card, refKind, prop.text, permanentTypeWords());
                    break;
                case SharesKind::SharesColor:
                    m = matchSharesColor(card, refKind, prop.text);
                    break;
                case SharesKind::SharesLandType:
                    m = matchSharesLandType(card, refKind, prop.text);
                    break;
                case SharesKind::SharesCMC:
                    m = matchSharesCMC(card, refKind, prop.text);
                    break;
                case SharesKind::SharesOwner:
                    m = matchSharesOwner(card);
                    break;
                case SharesKind::SharesCreatureType:
                    m = matchSharesCreatureType(card, refKind, prop.text);
                    break;
                case SharesKind::None:
                    m = Match::Unknown;
                    break;
            }
            break;
        }
        case K::PowerExtreme:
            m = powerExtremeProp(static_cast<ExtremeQualifier>(prop.subKind), card, prop.greatest != 0);
            break;
        case K::ToughnessExtreme:
            m = toughnessExtremeProp(static_cast<ExtremeQualifier>(prop.subKind), card, prop.greatest != 0);
            break;
        case K::LowestCMC:
            m = lowestCMCMatch(card);
            break;
        case K::GreatestCreatureCMC:
            m = greatestCreatureCMCMatch(card);
            break;
        case K::YardGreatestPower:
            m = yardGreatestPowerMatch(card);
            break;
        case K::GreatestRememberedCMC:
            m = greatestRememberedCMCMatch(card);
            break;
        case K::MostProminentCreatureType:
            m = mostProminentCreatureTypeMatch(prop.text, card);
            break;
        case K::MostProminentColor:
            m = mostProminentColorMatch(prop.text, card);
            break;
        case K::MostProminentCreatureTypeInLibrary:
            if (!card.libraryCreatureTypesKnown || !card.typesKnown) {
                m = Match::Unknown;
            } else if (card.changeling) {
                m = card.coldData().libraryProminentCreatureTypes.isEmpty() ? Match::No : Match::Yes;
            } else {
                m = Match::No;
                for (const QString &word : card.types) {
                    if (card.coldData().libraryProminentCreatureTypes.contains(word, Qt::CaseInsensitive)) {
                        m = Match::Yes;
                        break;
                    }
                }
            }
            break;
        case K::AllColors:
            if (!card.colorsKnown) {
                m = Match::Unknown;
            } else {
                bool every = true;
                for (const QString &color : wubrgNames()) {
                    every = every && card.colors.contains(color);
                }
                m = every ? Match::Yes : Match::No;
            }
            break;
        case K::YouCtrl:
            m = flagMatch(card.youControlKnown, card.youControl);
            break;
        case K::OppCtrl:
            m = flagMatch(card.youControlKnown, !card.youControl);
            break;
        case K::ActivePlayerCtrl:
            m = flagMatch(card.activePlayerKnown, card.controlledByActivePlayer);
            break;
        case K::TriggeredDefenderCtrlOnly:
            m = flagMatch(card.triggeredDefenderKnown, card.controlledByTriggeredDefender);
            break;
        case K::Modified:
            m = flagMatch(card.modifiedKnown, card.modified);
            break;
        case K::YouOwn:
            m = flagMatch(card.ownerKnown, card.youOwn);
            break;
        case K::OppOwn:
            m = flagMatch(card.ownerKnown, !card.youOwn);
            break;
        case K::OwnerDoesntControl:
            m = (!card.ownerKnown || card.controllerId < 0) ? Match::Unknown
                : card.ownerId != card.controllerId         ? Match::Yes
                                                            : Match::No;
            break;
        case K::TargetedCard:
            m = flagMatch(card.targetedCardKnown, card.isTargetedCard);
            break;
        case K::IsSource:
            m = card.isSource ? Match::Yes : Match::No;
            break;
        case K::Other:
            m = card.isSource ? Match::No : Match::Yes;
            break;
        case K::Above:
            m = flagMatch(card.aboveSourceKnown, card.aboveSource);
            break;
        case K::DirectlyAbove:
            m = flagMatch(card.aboveSourceKnown, card.directlyAboveSource);
            break;
        case K::InZoneStack:
            m = card.onStackZone ? Match::Yes : Match::No;
            break;
        case K::SourceAttachedTo:
            m = card.sourceAttachedTo ? Match::Yes : Match::No;
            break;
        case K::AttachedHere:
            m = card.attachedToSource ? Match::Yes : Match::No;
            break;
        case K::Attached:
            m = flagMatch(card.attachedKnown, card.attached);
            break;
        case K::FortifiedBy:
            m = matchFortifiedBy(card);
            break;
        case K::CanEnchantSource:
            m = card.coldData().sourceFacts ? canAttach(card, *card.coldData().sourceFacts) : Match::Unknown;
            break;
        case K::CanBeEnchantedBy:
            m = card.coldData().sourceFacts ? canAttach(*card.coldData().sourceFacts, card) : Match::Unknown;
            break;
        case K::CanEnchantEquippedBy:
            m = card.coldData().sourceFacts && card.coldData().sourceFacts->coldData().attachedToFacts
                    ? canAttach(card, *card.coldData().sourceFacts->coldData().attachedToFacts)
                    : Match::Unknown;
            break;
        case K::EquippedByEnchanted:
            m = matchEquippedByEnchanted(card);
            break;
        case K::Tapped:
            m = card.tapped ? Match::Yes : Match::No;
            break;
        case K::DefenderCtrl:
            m = flagMatch(card.defenderKnown, card.defenderCtrl);
            break;
        case K::Attacking:
            m = card.attacking ? Match::Yes : Match::No;
            break;
        case K::BlockedThisCombat:
            m = flagMatch(card.blockingKnown, card.blocking);
            break;
        case K::Unblocked:
            m = flagMatch(card.unblockedKnown, card.unblocked);
            break;
        case K::Blocked:
            m = flagMatch(card.blockedKnown, card.blocked);
            break;
        case K::BlockingSource:
            m = flagMatch(card.blockingSourceKnown, card.blockingSource);
            break;
        case K::BlockedBySource:
            m = flagMatch(card.blockedBySourceKnown, card.blockedBySource);
            break;
        case K::BlockedThisTurn:
            m = flagMatch(card.blockedThisTurnKnown, card.blockedThisTurn);
            break;
        case K::TurnedFaceUpThisTurn:
            m = flagMatch(card.turnedFaceUpKnown, card.turnedFaceUp);
            break;
        case K::BlockedSinceUpkeep:
            m = flagMatch(card.blockedSinceUpkeepKnown, card.blockedOrBeenBlockedSinceUpkeep);
            break;
        case K::BlockingRemembered:
            m = flagMatch(card.blockingRememberedKnown, card.blockingRemembered);
            break;
        case K::BlockedRemembered:
            m = flagMatch(card.blockedRememberedKnown, card.blockedRemembered);
            break;
        case K::BlockedByRemembered:
            m = flagMatch(card.blockedByRememberedKnown, card.blockedByRemembered);
            break;
        case K::DefenderCtrlForRemembered:
            m = flagMatch(card.combat.rememberedDefenderCtrlKnown, card.combat.rememberedDefenderCtrl);
            break;
        case K::BlockingTriggeredAttacker:
            m = flagMatch(card.blockingTriggeredAttackerKnown, card.blockingTriggeredAttacker);
            break;
        case K::AttackingYou: {
            const bool at = card.attackingYou && !(card.attackingYouIsDirect && card.attackingYourPermanent);
            m = flagMatch(card.attackingYouKnown, at);
            break;
        }
        case K::AttackingYouOrYourPW:
            m = flagMatch(card.attackingYouKnown, card.attackingYou);
            break;
        case K::AttackingYouOrYourPWLKI:
            m = flagMatch(card.attackingYouLkiKnown, card.attackingYouLki);
            break;
        case K::BlockingYouCtrl:
            m = flagMatch(card.combat.blockingYouCtrlKnown, card.combat.blockingYouCtrl);
            break;
        case K::BlockingAttachedSource:
            m = flagMatch(card.combat.blockingAttachedSourceKnown, card.combat.blockingAttachedSource);
            break;
        case K::IsGoaded:
            m = flagMatch(card.combat.goadedKnown, card.combat.goaded);
            break;
        case K::Enlisted:
            m = flagMatch(card.combat.enlistedKnown, card.combat.enlistedThisCombat);
            break;
        case K::AttackersBandedWith:
            m = flagMatch(card.combat.bandedWithSourceKnown, card.combat.bandedWithSource);
            break;
        case K::HadToAttackThisCombat:
            m = flagMatch(card.combat.hadToAttackKnown, card.combat.hadToAttackThisCombat);
            break;
        case K::TriggeredAttackers:
            m = flagMatch(card.combat.triggeredAttackersKnown, card.combat.isTriggeredAttacker);
            break;
        case K::AttackedYouThisTurn:
            m = flagMatch(card.combat.attackedYouThisTurnKnown, card.combat.attackedYouThisTurn);
            break;
        case K::AttackingSame:
            m = flagMatch(card.combat.attackingSameKnown, card.combat.attackingSame);
            break;
        case K::AttackedBattleThisTurn:
            m = flagMatch(card.attackedBattleKnown, card.attackedBattleThisTurn);
            break;
        case K::AttackingBattle:
            m = !card.attacking                     ? Match::No
                : !card.combat.attackingBattleKnown ? Match::Unknown
                : card.combat.attackingBattle       ? Match::Yes
                                                    : Match::No;
            break;
        case K::Blocking:
            m = flagMatch(card.blockingKnown, card.blocking);
            break;
        case K::AttackingAlone:
            m = flagMatch(card.combat.attackingAloneKnown, card.combat.attackingAlone);
            break;
        case K::BlockingAlone:
            m = flagMatch(card.combat.blockingAloneKnown, card.combat.blockingAlone);
            break;
        case K::IsCommander:
            m = flagMatch(card.commanderKnown, card.isCommander);
            break;
        case K::ChosenType:
            m = !card.sourceChosenKnown                      ? Match::Unknown
                : card.coldData().sourceChosenType.isEmpty() ? Match::No
                                                             : hasType(card, card.coldData().sourceChosenType);
            break;
        case K::IsNotChosenType:
            if (!card.sourceChosenKnown || card.coldData().sourceChosenType.isEmpty()) {
                m = Match::Unknown;
            } else {
                const Match has = hasType(card, card.coldData().sourceChosenType);
                m = detail::negateMatch(has);
            }
            break;
        case K::ChosenColor:
            m = !card.sourceChosenKnown                                                        ? Match::Unknown
                : card.coldData().sourceChosenColor.isEmpty()                                  ? Match::No
                : !card.colorsKnown                                                            ? Match::Unknown
                : card.colors.contains(card.coldData().sourceChosenColor, Qt::CaseInsensitive) ? Match::Yes
                                                                                               : Match::No;
            break;
        case K::NamedCard:
            if (!card.sourceChosenKnown) {
                m = Match::Unknown;
            } else if (card.coldData().sourceChosenName.isEmpty()) {
                m = Match::No;
            } else {
                m = namedMatch(card, card.coldData().sourceChosenName);
                for (const QString &other : card.coldData().sourceChosenNames) {
                    if (m == Match::Yes) {
                        break;
                    }
                    const Match more = namedMatch(card, other);
                    if (more != Match::No) {
                        m = more;
                    }
                }
            }
            break;
        case K::ChosenCard:
            m = flagMatch(card.chosenCardKnown, card.isChosenCard);
            break;
        case K::ChosenCtrl:
            m = flagMatch(card.chosenPlayerKnown, card.controlledByChosenPlayer);
            break;
        case K::DrawnThisTurn:
            m = flagMatch(card.drawnKnown, card.drawnThisTurn);
            break;
        case K::Suspended:
            m = flagMatch(card.suspendedKnown, card.suspended);
            break;
        case K::AdventureCard:
            m = flagMatch(card.adventureCardKnown, card.adventureCard);
            break;
        case K::ThisTurnEnteredYourHand:
            m = flagMatch(card.enteredYourHandKnown, card.enteredYourHand);
            break;
        case K::FirstTurnControlled:
            m = flagMatch(card.controlledSinceTurnKnown, !card.controlledSinceTurnStart);
            break;
        case K::CameUnderControlSinceLastUpkeep:
            m = flagMatch(card.cameUnderControlKnown, card.cameUnderControlSinceUpkeep);
            break;
        case K::CastSaSource:
            m = flagMatch(card.castSaSourceKnown, card.castSaSource);
            break;
        case K::CastSaSourceManaCost:
            m = flagMatch(card.castSaSourceManaCostKnown, card.castSaSourceManaCost);
            break;
        case K::AttackedThisTurn:
            m = flagMatch(card.attackedKnown, card.attackedThisTurn);
            break;
        case K::AttackedLastTurn:
            m = flagMatch(card.attackedLastTurnKnown, card.attackedLastTurn);
            break;
        case K::FaceDown:
            m = flagMatch(card.faceDownKnown, card.faceDown);
            break;
        case K::IsRingbearer:
            m = flagMatch(card.ringbearerKnown, card.isRingbearer);
            break;
        case K::DealtDamageMarked:
            m = flagMatch(card.dealtDamageKnown, card.dealtDamage);
            break;
        case K::DealtDamageToAny:
            m = card.dealtDamageEarlier || (card.dealtDamageByKnown && card.dealtDamageByThisTurn) ? Match::Yes
                : !card.dealtDamageByKnown || card.dealtDamageEarlierUnknown                       ? Match::Unknown
                                                                                                   : Match::No;
            break;
        case K::WasDealtNonCombatDamage:
            m = flagMatch(card.wasDealtNonCombatDamageKnown, card.wasDealtNonCombatDamage);
            break;
        case K::DealtDamageByThisTurn:
            m = flagMatch(card.dealtDamageByKnown, card.dealtDamageByThisTurn);
            break;
        case K::DealtDamageToYouThisTurn:
            m = flagMatch(card.dealtDamageToYouKnown, card.dealtDamageToYou);
            break;
        case K::DealtDamageToOppThisTurn:
            m = flagMatch(card.dealtDamageToOppKnown, card.dealtDamageToOpp);
            break;
        case K::DealtCombatDamageByThisTurn:
            m = flagMatch(card.dealtCombatDamageByKnown, card.dealtCombatDamageByThisTurn);
            break;
        case K::DealtCombatDamageToCreature:
            m = flagMatch(card.dealtCombatDamageToCreatureKnown, card.dealtCombatDamageToCreatureThisTurn);
            break;
        case K::DealtCombatDamageToPlayer:
            m = flagMatch(card.dealtCombatDamageToPlayerKnown, card.dealtCombatDamageToPlayerThisTurn);
            break;
        case K::DealtCombatDamageToYou:
            m = flagMatch(card.dealtCombatDamageToYouKnown, card.dealtCombatDamageToYouThisTurn);
            break;
        case K::DealtCombatDamageToAny:
            m = card.dealtCombatDamageEarlier || (card.dealtCombatDamageByKnown && card.dealtCombatDamageByThisTurn)
                    ? Match::Yes
                : !card.dealtCombatDamageByKnown || card.dealtDamageEarlierUnknown ? Match::Unknown
                                                                                   : Match::No;
            break;
        case K::Equipped:
            m = flagMatch(card.equippedKnown, card.equipped);
            break;
        case K::Enchanted:
            m = flagMatch(card.enchantedKnown, card.enchanted);
            break;
        case K::HasCounters: {
            const bool any = !card.counters.isEmpty();
            m = any ? Match::Yes : card.countersKnown ? Match::No : Match::Unknown;
            break;
        }
        case K::Paired:
            m = card.paired ? Match::Yes : Match::Unknown;
            break;
        case K::PairedWith:
            m = card.pairedWithSource ? Match::Yes : Match::Unknown;
            break;
        case K::IsMonstrous:
            m = flagMatch(card.monstrousKnown, card.monstrous);
            break;
        case K::Teamwork:
            m = flagMatch(card.teamworkKnown, card.teamwork);
            break;
        case K::Bargained:
            m = flagMatch(card.bargainedKnown, card.bargained);
            break;
        case K::Escaped:
            m = flagMatch(card.escapedKnown, card.escaped);
            break;
        case K::Surged:
            m = flagMatch(card.surgedKnown, card.surged);
            break;
        case K::IsSolved:
            m = flagMatch(card.solvedKnown, card.solved);
            break;
        case K::ExertedThisTurn:
            m = flagMatch(card.exertedKnown, card.exerted);
            break;
        case K::SecondSpellCastThisTurn:
            m = !card.castNumberThisTurnKnown             ? Match::Unknown
                : card.coldData().castNumberThisTurn == 2 ? Match::Yes
                                                          : Match::No;
            break;
        case K::CrewedThisTurn:
            m = flagMatch(card.crewedThisTurnKnown, card.crewedThisTurn);
            break;
        case K::SaddledThisTurn:
            m = flagMatch(card.saddledThisTurnKnown, card.saddledThisTurn);
            break;
        case K::Harnessed:
            m = flagMatch(card.harnessedKnown, card.harnessed);
            break;
        case K::TributeDeclined:
            m = flagMatch(card.tributeDeclinedKnown, card.tributeDeclined);
            break;
        case K::HasDevoured:
            m = flagMatch(card.hasDevouredKnown, card.hasDevoured);
            break;
        case K::FullyUnlocked:
            m = flagMatch(card.fullyUnlockedKnown, card.fullyUnlocked);
            break;
        case K::IsSuspected:
            m = flagMatch(card.suspectedKnown, card.isSuspected);
            break;
        case K::Foretold:
            m = flagMatch(card.foretoldKnown, card.foretold);
            break;
        case K::Prepared:
            m = flagMatch(card.preparedKnown, card.prepared);
            break;
        case K::TopLibrary:
            m = card.zoneName.isEmpty()                           ? Match::Unknown
                : card.zoneName != QLatin1String(ZoneNames::DECK) ? Match::No
                : !card.topOfZoneKnown                            ? Match::Unknown
                : card.isTopOfZone                                ? Match::Yes
                                                                  : Match::No;
            break;
        case K::TopGraveyard:
            m = card.zoneName.isEmpty()                            ? Match::Unknown
                : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
                : !card.topOfZoneKnown                             ? Match::Unknown
                : card.isTopOfZone                                 ? Match::Yes
                                                                   : Match::No;
            break;
        case K::TopGraveyardCreature:
            m = card.zoneName.isEmpty()                            ? Match::Unknown
                : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
                : !card.topCreatureKnown                           ? Match::Unknown
                : card.isTopCreatureOfZone                         ? hasType(card, QStringLiteral("Creature"))
                                                                   : Match::No;
            break;
        case K::BottomLibrary:
            m = card.zoneName.isEmpty()                           ? Match::Unknown
                : card.zoneName != QLatin1String(ZoneNames::DECK) ? Match::No
                : !card.bottomOfZoneKnown                         ? Match::Unknown
                : card.isBottomOfZone                             ? Match::Yes
                                                                  : Match::No;
            break;
        case K::BottomGraveyard:
            m = card.zoneName.isEmpty()                            ? Match::Unknown
                : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
                : !card.bottomOfZoneKnown                          ? Match::Unknown
                : card.isBottomOfZone                              ? Match::Yes
                                                                   : Match::No;
            break;
        case K::EquippedByTargeted:
            m = flagMatch(card.equippedByTargetedKnown, card.equippedByTargeted);
            break;
        case K::InZone: {
            const char *want = zoneNameForKind(static_cast<ZoneKind>(prop.subKind));
            m = card.zoneName.isEmpty()                ? Match::Unknown
                : card.zoneName == QLatin1String(want) ? Match::Yes
                                                       : Match::No;
            break;
        }
        case K::InZoneBattlefield:
            m = (!card.onStackZone && !card.offBattlefield) ? Match::Yes : Match::No;
            break;
        case K::InRealZoneBattlefield:
            m = !card.zoneName.isEmpty() ? (card.zoneName == QLatin1String(ZoneNames::TABLE) ? Match::Yes : Match::No)
                : (!card.onStackZone && !card.offBattlefield) ? Match::Yes
                                                              : Match::No;
            break;
        case K::IsRemembered:
            m = flagMatch(card.rememberedKnown, card.isRemembered);
            break;
        case K::TriggeredCards:
            m = flagMatch(card.triggeredCardsKnown, card.isTriggeredCardsMember);
            break;
        case K::TriggerObject:
            m = matchTriggerObject(card, static_cast<TriggerObject>(prop.subKind));
            break;
        case K::IsImprinted:
            m = flagMatch(card.imprintedKnown, card.isImprinted);
            break;
        case K::ExiledWithSource:
            m = flagMatch(card.exiledWithSourceKnown, card.exiledWithSource);
            break;
        case K::HauntedBy:
            m = flagMatch(card.hauntedBySourceKnown, card.hauntedBySource);
            break;
        case K::ExiledByYou:
            m = flagMatch(card.exiledByYouKnown, card.exiledByYou);
            break;
        case K::SurveilledThisTurn:
            m = flagMatch(card.surveilledKnown, card.surveilledThisTurn);
            break;
        case K::DoubleFaced:
            m = flagMatch(card.doubleFacedKnown, card.doubleFaced);
            break;
        case K::Transformed:
            m = flagMatch(card.transformedKnown, card.transformed);
            break;
        case K::NoAbilities:
            m = flagMatch(card.noAbilitiesKnown, card.noAbilities);
            break;
        case K::IsRenowned:
            m = flagMatch(card.renownedKnown, card.renowned);
            break;
        case K::MilledThisTurn:
            m = flagMatch(card.milledThisTurnKnown, card.milledThisTurn);
            break;
        case K::DiscardedThisTurn:
            m = flagMatch(card.discardedThisTurnKnown, card.discardedThisTurn);
            break;
        case K::Token:
            m = flagMatch(card.tokenKnown, card.isToken);
            break;
        case K::CopiedSpell:
            m = flagMatch(card.copiedSpellKnown, card.copiedSpell);
            break;
        case K::Kicked:
            m = flagMatch(card.kickedKnown, card.kicked);
            break;
        case K::KickedCount:
            m = !card.kickedKnown ? Match::Unknown : card.coldData().timesKicked >= prop.value ? Match::Yes : Match::No;
            break;
        case K::Madness:
            m = flagMatch(card.madnessKnown, card.madness);
            break;
        case K::PromisedGift:
            m = flagMatch(card.promisedGiftKnown, card.promisedGift);
            break;
        case K::IsUnearthed:
            m = flagMatch(card.unearthedKnown, card.unearthed);
            break;
        case K::ThisTurnCast:
            m = flagMatch(card.castThisTurnKnown, card.castThisTurn);
            break;
        case K::Activated:
            m = flagMatch(card.activatedKnown, card.activatedThisTurn);
            break;
        case K::Blitzed:
            m = flagMatch(card.blitzedKnown, card.blitzed);
            break;
        case K::Impended:
            m = flagMatch(card.impendedKnown, card.impended);
            break;
        case K::Dashed:
            m = flagMatch(card.dashedKnown, card.dashed);
            break;
        case K::Warped:
            m = flagMatch(card.warpedKnown, card.warped);
            break;
        case K::WebSlinged:
            m = flagMatch(card.webSlingedKnown, card.webSlinged);
            break;
        case K::ExtraCostRepeated:
            m = flagMatch(card.extraCostRepeatedKnown, card.extraCostRepeated);
            break;
        case K::Evoked:
            m = flagMatch(card.evokedKnown, card.evoked);
            break;
        case K::WasCastFromZone: {
            const char *want = zoneNameForKind(static_cast<ZoneKind>(prop.subKind));
            const bool holds =
                card.coldData().castFromZone == QLatin1String(want) && (prop.value == 0 || card.youControl);
            m = flagMatch(card.castFromKnown, holds);
            break;
        }
        case K::WasCast:
            m = card.castFromKnown ? Match::Yes : Match::Unknown;
            break;
        case K::WasCastByYou:
            m = flagMatch(card.castFromKnown, card.youControl);
            break;
        case K::HasXCost:
            m = !card.manaCostKnown                           ? Match::Unknown
                : ManaCost::parse(card.manaCost).xCount() > 0 ? Match::Yes
                                                              : Match::No;
            break;
        case K::ManaCostExactGeneric:
            m = !card.manaCostKnown                            ? Match::Unknown
                : manaCostIsExactly(card.manaCost, prop.value) ? Match::Yes
                                                               : Match::No;
            break;
        case K::Historic:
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
            break;
        case K::Outlaw:
            m = outlawMatch(card);
            break;
        case K::Permanent:
            m = permanentPropMatch(card);
            break;
        case K::Party:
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
            break;
        case K::HasABasicLandType:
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
            break;
        case K::HasANonBasicLandType:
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
                    m = Match::Unknown;
                }
            }
            break;
        case K::CostsHybridMana:
            if (!card.manaCostKnown) {
                m = Match::Unknown;
            } else {
                const ManaCost cost = ManaCost::parse(card.manaCost);
                m = !cost.valid                                                          ? Match::Unknown
                    : cost.count(ManaShard::Hybrid) + cost.count(ManaShard::TwoBrid) > 0 ? Match::Yes
                                                                                         : Match::No;
            }
            break;
        case K::CostsPhyrexianMana:
            if (!card.manaCostKnown) {
                m = Match::Unknown;
            } else {
                const ManaCost cost = ManaCost::parse(card.manaCost);
                m = !cost.valid ? Match::Unknown : cost.count(ManaShard::Phyrexian) > 0 ? Match::Yes : Match::No;
            }
            break;
        case K::ManaCostPartialBlue:
            if (!card.manaCostKnown) {
                m = Match::Unknown;
            } else {
                const ManaCost cost = ManaCost::parse(card.manaCost);
                if (!cost.valid) {
                    m = Match::Unknown;
                } else {
                    m = Match::No;
                    for (const ManaShard &shard : cost.shards) {
                        if (shard.colors.contains(QLatin1Char('U'))) {
                            m = Match::Yes;
                            break;
                        }
                    }
                }
            }
            break;
        case K::Adventure:
            m = flagMatch(card.adventureSpellKnown, card.adventureSpell);
            break;
        case K::ControllerControls:
            if (card.controllerId < 0 || !card.controllerPermanentCountsKnown) {
                m = Match::Unknown;
            } else {
                const int n = card.boardContextData().controllerPermanentCounts.value(prop.text, 0);
                m = compareCompiledNumbers(prop.cmpOp, n, prop.value) ? Match::Yes : Match::No;
            }
            break;
        case K::EnteredThisTurn: {
            const bool held =
                card.enteredThisTurn && (prop.text.isEmpty() || card.coldData().enteredFromZone == prop.text);
            m = flagMatch(card.enteredKnown, held);
            break;
        }
        case K::CountersReceived: {
            const QString op = prop.cmpOp == CmpOp::GE   ? QStringLiteral("GE")
                               : prop.cmpOp == CmpOp::GT ? QStringLiteral("GT")
                               : prop.cmpOp == CmpOp::EQ ? QStringLiteral("EQ")
                               : prop.cmpOp == CmpOp::NE ? QStringLiteral("NE")
                               : prop.cmpOp == CmpOp::LE ? QStringLiteral("LE")
                                                         : QStringLiteral("LT");
            m = matchCountersReceived(card, op, prop.value, prop.text);
            break;
        }
        case K::PowerVsToughness:
            m = !card.powerKnown                                                 ? Match::Unknown
                : compareCompiledNumbers(prop.cmpOp, card.power, card.toughness) ? Match::Yes
                                                                                 : Match::No;
            break;
        case K::ChosenMode:
            m = !card.sourceChosenModeKnown                     ? Match::Unknown
                : card.coldData().sourceChosenMode.isEmpty()    ? Match::No
                : card.coldData().sourceChosenMode == prop.text ? Match::Yes
                                                                : Match::No;
            break;
        case K::AttachedToType:
            if (!card.attachedKnown) {
                m = Match::Unknown;
            } else if (!card.attached) {
                m = Match::No;
            } else if (prop.value != 0) {
                m = Match::Yes;
            } else if (!card.attachedToTypesKnown) {
                m = Match::Unknown;
            } else {
                CardFacts host;
                host.typesKnown = true;
                host.types = card.coldData().attachedToTypes;
                host.changeling = card.attachedToChangeling;
                host.typesMutable = card.typesMutable;
                m = hasType(host, prop.text);
            }
            break;
        case K::AttackedThisCombatCount:
            m = !card.attacking                                                                   ? Match::No
                : card.combat.attackersThisCombat < 0                                             ? Match::Unknown
                : compareCompiledNumbers(prop.cmpOp, card.combat.attackersThisCombat, prop.value) ? Match::Yes
                                                                                                  : Match::No;
            break;
        case K::ManaFrom:
            m = manaFromMatch(prop.subKind, prop.value, card);
            break;
        case K::AltCostKind:
            m = altCostKindMatch(prop.text, card);
            break;
        case K::TopGraveyardDepth:
            m = card.zoneName.isEmpty()                            ? Match::Unknown
                : card.zoneName != QLatin1String(ZoneNames::GRAVE) ? Match::No
                : card.graveyardDepth < 0                          ? Match::Unknown
                : card.graveyardDepth < prop.value                 ? Match::Yes
                                                                   : Match::No;
            break;
        case K::ZoneEdgeType: {
            const char *want = prop.isLibrary ? ZoneNames::DECK : ZoneNames::GRAVE;
            const bool known = prop.isTop ? card.topOfZoneKnown : card.bottomOfZoneKnown;
            const bool atEdge = prop.isTop ? card.isTopOfZone : card.isBottomOfZone;
            const Match onEdge = card.zoneName.isEmpty()                ? Match::Unknown
                                 : card.zoneName != QLatin1String(want) ? Match::No
                                 : !known                               ? Match::Unknown
                                 : atEdge                               ? Match::Yes
                                                                        : Match::No;
            m = both(onEdge, hasType(card, prop.text));
            break;
        }
        case K::ManaSpent:
            if (card.coldData().manaSpent.isEmpty()) {
                m = Match::Unknown;
            } else {
                int spent = 0;
                for (const int amount : card.coldData().manaSpent) {
                    spent += amount;
                }
                m = compareCompiledNumbers(prop.cmpOp, spent, prop.value) ? Match::Yes : Match::No;
            }
            break;
        case K::Color:
            m = colorPropMatch(static_cast<ColorKind>(prop.subKind), prop.text, card);
            break;
        case K::Numeric: {
            int have = 0;
            bool statKnown = readNumericStat(prop.stat, card, have);
            int rhs = prop.value;
            bool isX = prop.isX != 0;
            if (prop.rhsStat != detail::CompiledProp::StatKind::None) {
                const bool rhsKnown = readNumericStat(prop.rhsStat, card, rhs);
                statKnown = statKnown && rhsKnown;
                isX = false;
            }
            if (prop.cmpOp == CmpOp::ChosenEvenOdd) {
                m = (!statKnown || !card.chosenEvenOdd)      ? Match::Unknown
                    : (have % 2 == 0) == *card.chosenEvenOdd ? Match::Yes
                                                             : Match::No;
            } else {
                const std::optional<int> xValue = isX ? (card.xValue ? card.xValue : boundX) : std::nullopt;
                if (!statKnown || (isX && !xValue.has_value())) {
                    m = Match::Unknown;
                } else {
                    const int cmpRhs = isX ? *xValue : rhs;
                    m = compareCompiledNumbers(prop.cmpOp, have, cmpRhs, prop.value2) ? Match::Yes : Match::No;
                }
            }
            break;
        }
        case K::Keyword:
            m = hasKeywordFact(card, prop.text);
            break;
        case K::Counter: {
            const std::optional<int> xValue = prop.isX ? (card.xValue ? card.xValue : boundX) : std::nullopt;
            const int have = card.counters.value(prop.text, 0);
            const bool valueKnown = !prop.isX || xValue.has_value();
            const int rhs = prop.isX ? xValue.value_or(0) : prop.value;
            const bool holds = valueKnown && compareCompiledNumbers(prop.cmpOp, have, rhs);
            m = !valueKnown                          ? Match::Unknown
                : (holds && prop.cmpOp == CmpOp::GE) ? Match::Yes
                : card.countersKnown                 ? (holds ? Match::Yes : Match::No)
                                                     : Match::Unknown;
            break;
        }
        case K::TypeWord:
            m = hasType(card, prop.text);
            break;
        case K::Named:
            m = namedMatch(card, prop.text);
            break;
    }
    return prop.negated ? detail::negateMatch(m) : m;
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
        for (const detail::CompiledProp &prop : term.compiledProps) {
            if (prop.kind == detail::CompiledProp::Kind::Shares && prop.isValidShareRef && !refs.contains(prop.text)) {
                refs.append(prop.text);
            }
        }
    }
    return refs;
}

bool ValidSelector::namesOnlySource() const
{
    return !alternatives.isEmpty() && std::all_of(alternatives.cbegin(), alternatives.cend(), [](const Term &term) {
        return std::any_of(term.compiledProps.cbegin(), term.compiledProps.cend(), [](const detail::CompiledProp &p) {
            return p.kind == detail::CompiledProp::Kind::IsSource && !p.negated && !p.hadLeadingBang;
        });
    });
}

bool ValidSelector::ruledOutByChosenMode(const QString &mode) const
{
    return !alternatives.isEmpty() && std::all_of(alternatives.cbegin(), alternatives.cend(), [&](const Term &term) {
        return std::any_of(term.compiledProps.cbegin(), term.compiledProps.cend(), [&](const detail::CompiledProp &p) {
            return p.kind == detail::CompiledProp::Kind::ChosenMode && !p.negated && !p.hadLeadingBang &&
                   p.text != mode;
        });
    });
}

QStringList ValidSelector::requiredWords() const
{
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
