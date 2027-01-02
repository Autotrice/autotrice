// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "card_script.h"

#include "alt_cast_spec.h"
#include "begin_phase_skip.h"
#include "class_spec.h"
#include "combat_restriction.h"
#include "copy_spec.h"
#include "cost.h"
#include "count_expr.h"
#include "dice_spec.h"
#include "effect_limits.h"
#include "effects/effect_static.h"
#include "keyword_grant.h"
#include "keyword_registry.h"
#include "roll_adjust_static.h"
#include "rules_primitives.h"
#include "target_spec.h"
#include "unless_spec.h"

#include <QReadLocker>
#include <QReadWriteLock>
#include <QRegularExpression>
#include <QSet>
#include <QWriteLocker>
#include <algorithm>

namespace rules
{

/// Card-level keys that never change what a card does: deckbuilding and AI hints, display text.
static const QStringList &ignoredKeys()
{
    static const QStringList keys = {"AI",    "DeckHas", "DeckHints", "DeckNeeds", "DeckRule",
                                     "Draft", "Text",    "Variant",   "SetInfo",   "HandLifeModifier"};
    return keys;
}

bool ScriptAbility::has(const QString &key) const
{
    for (const auto &p : params) {
        if (p.first == key) {
            return true;
        }
    }
    return false;
}

QString ScriptAbility::param(const QString &key, const QString &fallback) const
{
    for (const auto &p : params) {
        if (p.first == key) {
            return p.second;
        }
    }
    return fallback;
}

bool ScriptAbility::flag(const QString &key, Qt::CaseSensitivity cs) const
{
    return param(key).trimmed().compare(QLatin1String("True"), cs) == 0;
}

ScriptAbility::FlagState ScriptAbility::flagState(const QString &key, Qt::CaseSensitivity cs) const
{
    if (!has(key)) {
        return FlagState::Absent;
    }
    return flag(key, cs) ? FlagState::True : FlagState::Other;
}

namespace
{
/// SUPPORT-N (CR 701.41): "support N" puts a +1/+1 counter on each of up to N other target creatures ("other" is the
/// source itself, so only a permanent's ability says it; an instant or sorcery may target any creature). Written out
/// as the targeted form it is, so targeting, the count of targets and the counter placement are the built-in
/// PutCounter's.
bool expandSupport(ScriptAbility &ability, const QString &countText)
{
    if (ability.api != QLatin1String("PutCounter") || !ability.has(QStringLiteral("Support")) ||
        ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
        ability.has(QStringLiteral("CounterType")) || ability.has(QStringLiteral("CounterNum")) ||
        ability.has(QStringLiteral("TargetMax"))) {
        return false;
    }
    ability.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Support"); });
    const bool spell = ability.kind == QLatin1String("SP");
    ability.params.append(
        {QStringLiteral("ValidTgts"), spell ? QStringLiteral("Creature") : QStringLiteral("Creature.Other")});
    ability.params.append({QStringLiteral("TargetMin"), QStringLiteral("0")});
    ability.params.append({QStringLiteral("TargetMax"), countText});
    ability.params.append({QStringLiteral("CounterType"), QStringLiteral("P1P1")});
    ability.params.append({QStringLiteral("CounterNum"), QStringLiteral("1")});
    return true;
}

/// The `Key$ Value | ...` line of @p ability, as ScriptAbility::parse reads it back.
QString abilityText(const ScriptAbility &ability)
{
    QString text = ability.kind + QStringLiteral("$ ") + ability.api;
    for (const auto &pair : ability.params) {
        text += QStringLiteral(" | ") + pair.first + QStringLiteral("$ ") + pair.second;
    }
    return text;
}

/// REPEAT-TARGETED: `RepeatEach | ValidTgts$ ... | RepeatTargeted$ True` (or `DefinedCards$ Targeted`) picks its
/// targets on the link itself and then runs the body once per target. Written out as the pair the engine already runs:
/// a TargetOnly link (the targets, the cost and the description) followed by the RepeatEach over `DefinedCards$
/// Targeted`. Returns the RepeatEach half's text and rewrites @p ability into the TargetOnly head; empty (and
/// @p ability untouched) when the link is not that form. `RepeatTargeted$ TargetedPlayer` iterates players and is
/// left as written (the plan refuses it).
QString splitRepeatTargets(ScriptAbility &ability, const QString &eachName)
{
    if (ability.api != QLatin1String("RepeatEach") || !ability.has(QStringLiteral("ValidTgts"))) {
        return {};
    }
    const QString flag = ability.param(QStringLiteral("RepeatTargeted")).trimmed();
    const QString defined = ability.param(QStringLiteral("DefinedCards")).trimmed();
    const bool cards = (flag == QLatin1String("True") || flag == QLatin1String("Targeted")) &&
                       (defined.isEmpty() || defined == QLatin1String("Targeted"));
    if (!cards && !(flag.isEmpty() && defined == QLatin1String("Targeted"))) {
        return {};
    }
    // The targets iterated are cards, players, or a mix of both (`ValidTgts$ Any`): one pass per chosen target.
    const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    if (!spec.isSupported() || (spec.players == TargetSpec::None && !spec.hasCards)) {
        return {};
    }
    static const QStringList loopKeys = {"RepeatSubAbility", "SubAbility", "ChangeZoneTable", "Zone"};
    ScriptAbility each;
    each.kind = QStringLiteral("DB");
    each.api = QStringLiteral("RepeatEach");
    each.params.append({QStringLiteral("DefinedCards"), QStringLiteral("Targeted")});
    ScriptAbility head;
    head.kind = ability.kind;
    head.api = QStringLiteral("TargetOnly");
    for (const auto &pair : ability.params) {
        if (pair.first == QLatin1String("RepeatTargeted") || pair.first == QLatin1String("DefinedCards")) {
            continue;
        }
        if (loopKeys.contains(pair.first)) {
            each.params.append(pair);
        } else {
            head.params.append(pair);
        }
    }
    head.params.append({QStringLiteral("SubAbility"), eachName});
    ability = head;
    return abilityText(each);
}

/// Forge reads a missing Defined$ (with no ValidTgts$) as Self for the effects that act on a card. Make that explicit
/// so the support check and the resolver see one form. Effects that choose their subject another way (Choices$,
/// Bolster$, Adapt$ and similar) keep their own refusal reasons.
void addImplicitSelfZone(ScriptAbility &ability)
{
    // ZONE-SELF: "return this card to its owner's hand", "put this card onto the battlefield" from the battlefield, a
    // graveyard or exile. Searches and picks (ChangeType$, Hidden$, chooser/player params) name their cards another
    // way, and the self exile that is followed by a return of the remembered card keeps its own reading.
    static const QStringList other = {"ValidTgts", "Defined", "ChangeType", "Hidden",    "Choices",  "DefinedPlayer",
                                      "Chooser",   "Tgt",     "AllDefined", "ChangeNum", "Mandatory"};
    QString origin;
    QString destination;
    bool remember = false;
    for (const auto &pair : ability.params) {
        if (other.contains(pair.first)) {
            return;
        }
        if (pair.first == QLatin1String("Origin")) {
            origin = pair.second.trimmed();
        } else if (pair.first == QLatin1String("Destination")) {
            destination = pair.second.trimmed();
        } else if (pair.first == QLatin1String("RememberChanged")) {
            remember = pair.second.trimmed() == QLatin1String("True");
        }
    }
    if (origin != QLatin1String("Battlefield") && origin != QLatin1String("Graveyard") &&
        origin != QLatin1String("Exile")) {
        return;
    }
    if (origin == QLatin1String("Battlefield") && destination == QLatin1String("Exile") && remember) {
        return;
    }
    ability.params.append({QStringLiteral("Defined"), QStringLiteral("Self")});
}

void addImplicitSelf(ScriptAbility &ability)
{
    if (ability.kind != QLatin1String("SP") && ability.kind != QLatin1String("AB") &&
        ability.kind != QLatin1String("DB")) {
        return;
    }
    const QString &api = ability.api;
    if (api == QLatin1String("Mill")) {
        // Forge mills one card when NumCards$ is missing. Written out so the support check and the resolver read it.
        // A Mill paid as a cost lives in Cost$, never in an ability line, so it is not touched here.
        if (!ability.has(QStringLiteral("NumCards"))) {
            ability.params.append({QStringLiteral("NumCards"), QStringLiteral("1")});
        }
        return;
    }
    const bool selfDefault =
        api == QLatin1String("Pump") || api == QLatin1String("PutCounter") || api == QLatin1String("RemoveCounter");
    if (api == QLatin1String("ChangeZone")) {
        addImplicitSelfZone(ability);
        return;
    }
    if (!selfDefault) {
        return;
    }
    if (api == QLatin1String("PutCounter") && ability.has(QStringLiteral("Support"))) {
        bool numeric = false;
        const int count = ability.param(QStringLiteral("Support")).trimmed().toInt(&numeric);
        if (numeric && count > 0) {
            expandSupport(ability, QString::number(count));
        }
        return;
    }
    static const QStringList other = {"ValidTgts",   "Defined", "Choices", "Bolster",    "Adapt",  "Monstrosity",
                                      "Proliferate", "Tgt",     "Placer",  "AllDefined", "Chooser"};
    for (const auto &pair : ability.params) {
        if (other.contains(pair.first)) {
            return;
        }
    }
    ability.params.append({QStringLiteral("Defined"), QStringLiteral("Self")});
}

/// W23-8: `Radiation` puts radiation counters on players (`Num$` is the amount, `Defined$` defaults to You), which
/// is a player-counter PutCounter. Rewritten here so support checks and resolution read the one form.
/// T5B-API-VILLAINOUS-CHOICE: `VillainousChoice` asks each `Defined$` player (or the player `ValidTgts$` targeted) to
/// pick one `Choices$` SVar; the picked chain runs for the spell's controller, and `Remembered` names the chooser.
/// That is a GenericChoice whose chooser is remembered, so it is rewritten to that one form (Forge's VillainousChoice
/// remembers the chooser itself; GenericChoice needs `TempRemember$ Chooser` to do the same).
void canonicalizeAlias(ScriptAbility &ability)
{
    if (ability.api == QLatin1String("Radiation")) {
        ability.api = QStringLiteral("PutCounter");
        for (auto &pair : ability.params) {
            if (pair.first == QLatin1String("Num")) {
                pair.first = QStringLiteral("CounterNum");
            }
        }
        if (!ability.has(QStringLiteral("CounterNum"))) {
            ability.params.append({QStringLiteral("CounterNum"), QStringLiteral("1")});
        }
        if (!ability.has(QStringLiteral("Defined")) && !ability.has(QStringLiteral("ValidTgts"))) {
            ability.params.append({QStringLiteral("Defined"), QStringLiteral("You")});
        }
        ability.params.append({QStringLiteral("CounterType"), QStringLiteral("Radiation")});
    } else if (ability.api == QLatin1String("Pump") &&
               (ability.has(QStringLiteral("NoteCards")) || ability.has(QStringLiteral("NoteCardsFor")) ||
                ability.has(QStringLiteral("ClearNotedCardsFor")))) {
        // A Pump that only notes or clears the Defined$ players (`NoteCards$ Self | NoteCardsFor$ Discard`,
        // `ClearNotedCardsFor$ Discard`) pumps nothing: it is the Bookkeeping note link, read by that one family.
        ability.api = QStringLiteral("Bookkeeping");
    } else if (ability.api == QLatin1String("VillainousChoice")) {
        ability.api = QStringLiteral("GenericChoice");
        if (!ability.has(QStringLiteral("TempRemember"))) {
            ability.params.append({QStringLiteral("TempRemember"), QStringLiteral("Chooser")});
        }
    }
}
} // namespace

/// KW-ATTACH-TOKEN: the "when this Equipment enters, create a <token>, then attach this to it" shape shared by Living
/// weapon (CR 702.92a), Job select and For Mirrodin. Written as the enters trigger, the token remembered and the Attach
/// that puts the source onto it: one resolve chain, so the token is never on the battlefield unattached (a state-based
/// action would bin a 0/0 Germ). @p prefix keeps each keyword's SVars its own, so two of them on one card do not share
/// Remembered or a cleanup, and @p tokenScript is the token's Forge script.
static void expandAttachTokenKeyword(CardFace &face,
                                     const QString &keyword,
                                     const QString &prefix,
                                     const QString &tokenScript,
                                     const QString &description)
{
    if (!face.keywords.contains(keyword) || face.svars.contains(prefix + QStringLiteral("Token"))) {
        return;
    }
    face.triggers.append(ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "Execute$ %1Token | TriggerDescription$ %2")
            .arg(prefix, description)));
    face.svars.insert(prefix + QStringLiteral("Token"),
                      QStringLiteral("DB$ Token | TokenScript$ %1 | TokenOwner$ You | RememberTokens$ True | "
                                     "SubAbility$ %2Attach")
                          .arg(tokenScript, prefix));
    face.svars.insert(prefix + QStringLiteral("Attach"),
                      QStringLiteral("DB$ Attach | Defined$ Remembered | SubAbility$ %1Cleanup").arg(prefix));
    face.svars.insert(prefix + QStringLiteral("Cleanup"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True"));
}

bool ScriptAbility::isSpellSelfExile() const
{
    if ((kind != QLatin1String("SP") && kind != QLatin1String("DB")) || api != QLatin1String("ChangeZone") ||
        param(QStringLiteral("Origin")).trimmed() != QLatin1String("Stack") ||
        param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
        return false;
    }
    for (const QString &key : {QStringLiteral("ValidTgts"), QStringLiteral("ChangeType")}) {
        if (has(key)) {
            return false;
        }
    }
    // An explicit `Defined$ Self` names the same spell as the bare form.
    return !has(QStringLiteral("Defined")) || param(QStringLiteral("Defined")).trimmed() == QLatin1String("Self");
}

/// FORECAST (CR 702.56): `Forecast$ True` marks an activated ability of a card in hand, usable during its controller's
/// upkeep and once each turn. Written as the timing keys the activation command already enforces (zone, phase, turn,
/// limit), so the flag itself changes nothing else. An explicit key is kept as written.
static void applyForecastTiming(ScriptAbility &ability)
{
    if (ability.kind != QLatin1String("AB") ||
        ability.param(QStringLiteral("Forecast")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) != 0) {
        return;
    }
    const auto add = [&ability](const QString &key, const QString &value) {
        if (!ability.has(key)) {
            ability.params.append({key, value});
        }
    };
    add(QStringLiteral("ActivationZone"), QStringLiteral("Hand"));
    add(QStringLiteral("ActivationPhases"), QStringLiteral("Upkeep"));
    add(QStringLiteral("ActivationLimit"), QStringLiteral("1"));
    add(QStringLiteral("PlayerTurn"), QStringLiteral("True"));
}

ScriptAbility ScriptAbility::parse(const QString &text)
{
    ScriptAbility result;
    const QStringList pairs = text.split(QLatin1Char('|'));
    for (int i = 0; i < pairs.size(); ++i) {
        const QString pair = pairs[i].trimmed();
        const int dollar = pair.indexOf(QLatin1Char('$'));
        // A first pair without `$` is not an ability line. Plain SVars such as
        // `Count$Valid Creature.YouCtrl` have one but fail the kind check below.
        if (dollar <= 0) {
            if (i == 0) {
                return {};
            }
            continue;
        }
        const QString key = pair.left(dollar).trimmed();
        const QString value = pair.mid(dollar + 1).trimmed();
        if (i == 0) {
            static const QStringList kinds = {"SP", "AB", "DB", "Mode", "Event"};
            if (!kinds.contains(key)) {
                return {};
            }
            result.kind = key;
            result.api = value;
        } else {
            result.params.append({key, value});
        }
    }
    canonicalizeAlias(result);
    addImplicitSelf(result);
    applyForecastTiming(result);
    return result;
}

bool parsePT(const QString &pt, int &power, int &toughness)
{
    const int slash = pt.indexOf(QLatin1Char('/'));
    if (slash < 0) {
        return false;
    }
    bool okP = false;
    bool okT = false;
    const int p = pt.left(slash).trimmed().toInt(&okP);
    const int t = pt.mid(slash + 1).trimmed().toInt(&okT);
    if (!okP || !okT) {
        return false;
    }
    power = p;
    toughness = t;
    return true;
}

bool splitPT(const QString &pt, QString &power, QString &toughness)
{
    const QStringList sides = pt.split(QLatin1Char('/'));
    if (sides.size() != 2) {
        return false;
    }
    power = sides[0].trimmed();
    toughness = sides[1].trimmed();
    return true;
}

bool parsePTSide(const QString &side, int &value)
{
    bool ok = false;
    const int parsed = side.trimmed().toInt(&ok);
    if (ok) {
        value = parsed;
    }
    return ok;
}

QReadWriteLock &specCacheLock()
{
    static QReadWriteLock lock;
    return lock;
}

SpecCache::SpecCache(const SpecCache &other) noexcept
{
    const QReadLocker locker(&specCacheLock());
    parsed = other.parsed;
    support = other.support;
    memory = other.memory;
}

SpecCache &SpecCache::operator=(const SpecCache &other) noexcept
{
    if (this != &other) {
        const QWriteLocker locker(&specCacheLock());
        parsed = other.parsed;
        support = other.support;
        memory = other.memory;
    }
    return *this;
}

namespace
{
/// Text equality that does not read the characters when both sides still share one buffer, as an unedited face and the
/// copy a cache keeps of it do: QString::operator== compares them all, and `Oracle:` can be hundreds of them.
bool sameText(const QString &a, const QString &b)
{
    return (a.size() == b.size() && a.constData() == b.constData()) || a == b;
}
} // namespace

bool sameFaceContent(const CardFace &a, const CardFace &b)
{
    // These bindings name every member of CardFace, so adding one stops the build here. Compare it below (or an edit
    // to it leaves every per-face cache stale) and give it an edit in SameFaceContentTest.EveryFieldCounts.
    // specCache holds the caches and is not contents. The lists and the map already skip shared data.
    const auto &[name, manaCost, types, pt, loyalty, colors, oracle, copyFaceFrom, keywords, abilities, triggers,
                 statics, replacements, svars, unknownKeys, prepareSpell, specializeColor, specCache] = a;
    const auto &[name2, manaCost2, types2, pt2, loyalty2, colors2, oracle2, copyFaceFrom2, keywords2, abilities2,
                 triggers2, statics2, replacements2, svars2, unknownKeys2, prepareSpell2, specializeColor2,
                 specCache2] = b;
    return sameText(name, name2) && sameText(manaCost, manaCost2) && sameText(types, types2) && sameText(pt, pt2) &&
           sameText(loyalty, loyalty2) && sameText(colors, colors2) && sameText(oracle, oracle2) &&
           sameText(copyFaceFrom, copyFaceFrom2) && prepareSpell == prepareSpell2 &&
           sameText(specializeColor, specializeColor2) && keywords == keywords2 && abilities == abilities2 &&
           triggers == triggers2 && statics == statics2 && replacements == replacements2 && svars == svars2 &&
           unknownKeys == unknownKeys2;
}

CardFace copyFaceContent(const CardFace &face)
{
    // Structured bindings keep this in sync with CardFace without copying specCache (which takes specCacheLock).
    const auto &[name, manaCost, types, pt, loyalty, colors, oracle, copyFaceFrom, keywords, abilities, triggers,
                 statics, replacements, svars, unknownKeys, prepareSpell, specializeColor, specCache] = face;
    Q_UNUSED(specCache);
    CardFace copy;
    copy.name = name;
    copy.manaCost = manaCost;
    copy.types = types;
    copy.pt = pt;
    copy.loyalty = loyalty;
    copy.colors = colors;
    copy.oracle = oracle;
    copy.copyFaceFrom = copyFaceFrom;
    copy.keywords = keywords;
    copy.abilities = abilities;
    copy.triggers = triggers;
    copy.statics = statics;
    copy.replacements = replacements;
    copy.svars = svars;
    copy.unknownKeys = unknownKeys;
    copy.prepareSpell = prepareSpell;
    copy.specializeColor = specializeColor;
    return copy;
}

bool CardFace::basePowerToughness(int &power, int &toughness) const
{
    return parsePT(pt, power, toughness);
}

QString CardScript::cockatriceName() const
{
    if (faces.isEmpty()) {
        return {};
    }
    if (isSplit()) {
        return faces[0].name + QStringLiteral(" // ") + faces[1].name;
    }
    return faces[0].name;
}

int CardScript::faceIndex(const QString &name) const
{
    for (int i = 0; i < faces.size(); ++i) {
        if (faces[i].name.compare(name, Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

namespace
{

/// KW-EARTHBEND: `Earthbend$ N` is "target land you control becomes a 0/0 creature with haste that's still a land; put
/// N +1/+1 counters on it; when it dies or is exiled, return it to the battlefield tapped". Written as the links it
/// stands for: a permanent Animate (which carries the line's cost and timing), PutCounter, a DelayedTrigger, then the
/// line's own SubAbility. @p key keeps the SVars of several Earthbend lines on one face apart.
QString expandEarthbend(CardFace &face, const ScriptAbility &line, const QString &key)
{
    QString head = QStringLiteral("%1$ Animate").arg(line.kind);
    for (const auto &pair : line.params) {
        // `Defined$` is the implicit self parse() adds to a line without targets; the expansion targets a land.
        if (pair.first != QLatin1String("Num") && pair.first != QLatin1String("SubAbility") &&
            pair.first != QLatin1String("Defined")) {
            head += QStringLiteral(" | %1$ %2").arg(pair.first, pair.second);
        }
    }
    const QString counters = keywordSVar(u"EarthbendCounters") + key;
    const QString watch = keywordSVar(u"EarthbendWatch") + key;
    const QString back = keywordSVar(u"EarthbendReturn");
    head += QStringLiteral(" | ValidTgts$ Land.YouCtrl | Power$ 0 | Toughness$ 0 | Types$ Creature | Keywords$ Haste | "
                           "Duration$ Permanent | SubAbility$ ") +
            counters;
    face.svars.insert(counters,
                      QStringLiteral("DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ %1 | "
                                     "SubAbility$ %2")
                          .arg(line.param(QStringLiteral("Num"), QStringLiteral("1")), watch));
    QString delayed = QStringLiteral("DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | "
                                     "ValidCard$ Card.IsTriggerRemembered | Origin$ Battlefield | "
                                     "Destination$ Graveyard,Exile | Execute$ %1 | TriggerDescription$ Return the "
                                     "earthbent land to the battlefield tapped.")
                          .arg(back);
    if (line.has(QStringLiteral("SubAbility"))) {
        delayed += QStringLiteral(" | SubAbility$ ") + line.param(QStringLiteral("SubAbility"));
    }
    face.svars.insert(watch, delayed);
    // One return per zone it may be in; the link whose zone doesn't hold the card moves nothing.
    const QString exiled = back + QStringLiteral("Exiled");
    const QString move =
        QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ %1 | Destination$ Battlefield | "
                       "Tapped$ True | GainControl$ True");
    face.svars.insert(back, move.arg(QStringLiteral("Graveyard")) + QStringLiteral(" | SubAbility$ ") + exiled);
    face.svars.insert(exiled, move.arg(QStringLiteral("Exile")));
    return head;
}

} // namespace

/// t8-721: `Announce$ NumTimes` makes the payer announce a count when the cost is paid, and the script then reads it
/// as `NumTimes` without ever defining the SVar. It is the announced number the server records on the card as the paid
/// X, so it reads as `Count$xPaid` (the same way `SVar:X:Count$xPaid` does).
void declareAnnouncedCounts(CardFace &face)
{
    const QStringList lines = face.svars.values();
    for (const QString &line : std::as_const(lines)) {
        const ScriptAbility parsed = ScriptAbility::parse(line);
        const QString name = parsed.param(QStringLiteral("Announce")).trimmed();
        // Only a reflexive trigger whose own cost repeats a mana part that many times (`Cost$ Mana<1\NumTimes>`).
        if (parsed.api == QLatin1String("ImmediateTrigger") && !name.isEmpty() && !face.svars.contains(name) &&
            parsed.param(QStringLiteral("Cost")).contains(QStringLiteral("\\") + name + QLatin1Char('>'))) {
            face.svars.insert(name, QStringLiteral("Count$xPaid"));
        }
    }
}

/// T8-297: `Cost$ SubCounter<X/LOYALTY>` makes the payer announce X, and the script may read it as a bare `X` without
/// defining the SVar (Dyfed, the Guiding Hand: `TargetMin$ X | TargetMax$ X`). The announced X is what the server
/// records as the paid X, so the face reads it as `Count$xPaid`, as `SVar:X:Count$xPaid` does. A face that defines X
/// itself keeps its own definition.
static void declareLoyaltyX(CardFace &face)
{
    if (face.svars.contains(QStringLiteral("X"))) {
        return;
    }
    for (const ScriptAbility &ability : std::as_const(face.abilities)) {
        const Cost cost = Cost::parse(ability.param(QStringLiteral("Cost")));
        if (!cost.hasLoyaltyX() || cost.mana.xCount() != 0) {
            continue;
        }
        for (const auto &pair : ability.params) {
            if (pair.second.trimmed() == QLatin1String("X") &&
                (pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax"))) {
                face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$xPaid"));
                return;
            }
        }
    }
}

ScriptAbility overloadedSpell(const ScriptAbility &spell, const QMap<QString, QString> &svars, QString &reason)
{
    // API -> its "each" form and the key that names the cards it acts on.
    static const QMap<QString, QPair<QString, QString>> kAllForms = {
        {QStringLiteral("Destroy"), {QStringLiteral("DestroyAll"), QStringLiteral("ValidCards")}},
        {QStringLiteral("DealDamage"), {QStringLiteral("DamageAll"), QStringLiteral("ValidCards")}},
        {QStringLiteral("Tap"), {QStringLiteral("TapAll"), QStringLiteral("ValidCards")}},
        {QStringLiteral("Untap"), {QStringLiteral("UntapAll"), QStringLiteral("ValidCards")}},
        {QStringLiteral("Pump"), {QStringLiteral("PumpAll"), QStringLiteral("ValidCards")}},
        {QStringLiteral("PutCounter"), {QStringLiteral("PutCounterAll"), QStringLiteral("ValidCards")}},
        {QStringLiteral("ChangeZone"), {QStringLiteral("ChangeZoneAll"), QStringLiteral("ChangeType")}},
    };
    static const QStringList kTargetKeys = {QStringLiteral("ValidTgts"),    QStringLiteral("TgtPrompt"),
                                            QStringLiteral("TargetMin"),    QStringLiteral("TargetMax"),
                                            QStringLiteral("TargetUnique"), QStringLiteral("TargetType")};
    ScriptAbility out;
    if (!spell.isValid() || spell.kind != QLatin1String("SP")) {
        reason = QStringLiteral("spell");
        return out;
    }
    const auto form = kAllForms.constFind(spell.api);
    if (form == kAllForms.constEnd()) {
        reason = QStringLiteral("api:") + spell.api;
        return out;
    }
    const QString valid = spell.param(QStringLiteral("ValidTgts")).trimmed();
    if (valid.isEmpty() || valid.contains(QLatin1String("Player")) || valid.startsWith(QLatin1String("Any"))) {
        reason = QStringLiteral("validtgts");
        return out;
    }
    if (spell.api == QLatin1String("ChangeZone") &&
        spell.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield")) {
        reason = QStringLiteral("origin");
        return out;
    }
    // A later link that names the target ("Defined$ Targeted") has nothing to read once there is no target.
    QString sub = spell.param(QStringLiteral("SubAbility")).trimmed();
    for (int guard = 0; !sub.isEmpty() && guard < kMaxSubAbilityHops; ++guard) {
        const QString line = svars.value(sub);
        if (line.contains(QLatin1String("Targeted"))) {
            reason = QStringLiteral("sub-targeted");
            return out;
        }
        sub = ScriptAbility::parse(line).param(QStringLiteral("SubAbility")).trimmed();
    }
    out.kind = spell.kind;
    out.api = form->first;
    out.params.append({form->second, valid});
    for (const auto &pair : spell.params) {
        if (!kTargetKeys.contains(pair.first)) {
            out.params.append(pair);
        }
    }
    return out;
}

namespace
{
/// Whether the steps @p steps of @p face (one line and everything it can reach by SVar) take one target at most.
bool takesOneTarget(const CardFace &face, QList<ScriptAbility> steps)
{
    if (steps.isEmpty()) {
        // An Aura spell targets the one thing its Enchant keyword names (303.4a).
        const bool aura = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("Aura"));
        return aura && std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &keyword) {
                   return keyword.startsWith(QLatin1String("Enchant:"));
               });
    }
    if (steps.size() > 1) {
        return false;
    }
    // Every step the spell can reach, by any parameter that names an ability SVar.
    QSet<QString> seen;
    int targeted = 0;
    for (int i = 0; i < steps.size(); ++i) {
        const ScriptAbility step = steps.at(i);
        if (step.api == QLatin1String("Charm")) {
            return false; // the modes chosen decide the targets
        }
        if (step.has(QStringLiteral("ValidTgts"))) {
            const QString max = step.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed();
            const QString min = step.param(QStringLiteral("TargetMin"), QStringLiteral("1")).trimmed();
            if (++targeted > 1 || max != QLatin1String("1") ||
                (min != QLatin1String("0") && min != QLatin1String("1")) ||
                step.has(QStringLiteral("TargetsForEachPlayer")) || step.has(QStringLiteral("DividedAsYouChoose"))) {
                return false;
            }
        }
        for (const auto &param : step.params) {
            for (const QString &part : param.second.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString name = part.trimmed();
                const auto svar = face.svars.constFind(name);
                if (svar == face.svars.constEnd() || seen.contains(name)) {
                    continue;
                }
                seen.insert(name);
                const ScriptAbility next = ScriptAbility::parse(*svar);
                if (next.isValid()) {
                    steps.append(next);
                }
            }
        }
    }
    return targeted == 1;
}
} // namespace

int spellAbilityIndexForCast(const CardFace &face, bool cleave, bool *multiple)
{
    QList<int> spells;
    for (int i = 0; i < face.abilities.size(); ++i) {
        if (face.abilities[i].kind == QLatin1String("SP")) {
            spells.append(i);
        }
    }
    if (multiple) {
        *multiple = false;
    }
    if (spells.isEmpty()) {
        return -1;
    }
    if (spells.size() == 1) {
        return cleave ? -1 : spells.first();
    }
    if (spells.size() == 2) {
        int normal = -1;
        int cleaveIndex = -1;
        for (int index : spells) {
            const bool markedCleave = face.abilities[index]
                                          .param(QStringLiteral("NonBasicSpell"))
                                          .trimmed()
                                          .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
            if (markedCleave && cleaveIndex < 0) {
                cleaveIndex = index;
            } else if (!markedCleave && normal < 0) {
                normal = index;
            } else {
                normal = -1;
                cleaveIndex = -1;
                break;
            }
        }
        if (normal >= 0 && cleaveIndex >= 0) {
            return cleave ? cleaveIndex : normal;
        }
    }
    if (multiple) {
        *multiple = true;
    }
    return -1;
}

bool spellTakesOneTarget(const CardFace &face)
{
    QList<ScriptAbility> steps;
    for (const ScriptAbility &ability : face.abilities) {
        if (ability.kind == QLatin1String("SP")) {
            steps.append(ability);
        }
    }
    return takesOneTarget(face, steps);
}

bool abilityTakesOneTarget(const CardFace &face, int abilityIndex)
{
    if (abilityIndex < 0 || abilityIndex >= face.abilities.size()) {
        return false;
    }
    const ScriptAbility ability = face.abilities[abilityIndex];
    if (ability.kind != QLatin1String("AB")) {
        return false;
    }
    return takesOneTarget(face, {ability});
}

QString firebendingAmount(const QString &line, const QMap<QString, QString> &svars)
{
    const QString amount = line.section(QLatin1Char(':'), 1, 1).trimmed();
    const QString text = line.section(QLatin1Char(':'), 2).trimmed();
    if (amount == QLatin1String("X")) {
        const bool described = text.isEmpty() || text.startsWith(QLatin1Char(','));
        return described && svars.contains(amount) && CountExpr::parseAmount(amount, svars).isSupported() ? amount
                                                                                                          : QString();
    }
    bool ok = false;
    const int n = amount.toInt(&ok);
    return ok && n >= 1 && line.count(QLatin1Char(':')) == 1 ? QString::number(n) : QString();
}

QString StickerSpec::label() const
{
    if (kind == QLatin1String("Name")) {
        return QStringLiteral("Name:") + word;
    }
    if (kind == QLatin1String("Ability")) {
        return QStringLiteral("Ability:") + text;
    }
    if (kind == QLatin1String("PT")) {
        return QStringLiteral("PT:%1/%2").arg(power).arg(toughness);
    }
    return kind;
}

QList<StickerSpec> parseStickerSheet(const QString &line, const QMap<QString, QString> &svars)
{
    if (line.section(QLatin1Char(':'), 0, 0).trimmed() != QLatin1String("StickerSheet")) {
        return {};
    }
    QList<StickerSpec> sheet;
    const QStringList names = line.section(QLatin1Char(':'), 1).split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &rawName : names) {
        const QString name = rawName.trimmed();
        if (!svars.contains(name)) {
            return {};
        }
        StickerSpec spec;
        spec.svar = name;
        for (const QString &part : svars.value(name).split(QLatin1Char('|'))) {
            const qsizetype dollar = part.indexOf(QLatin1Char('$'));
            if (dollar < 0) {
                continue;
            }
            const QString key = part.left(dollar).trimmed();
            const QString value = part.mid(dollar + 1).trimmed();
            if (key == QLatin1String("Kind")) {
                spec.kind = value;
            } else if (key == QLatin1String("Word")) {
                spec.word = value;
            } else if (key == QLatin1String("Tickets")) {
                spec.tickets = value.toInt();
            } else if (key == QLatin1String("Power")) {
                spec.power = value.toInt();
            } else if (key == QLatin1String("Toughness")) {
                spec.toughness = value.toInt();
            } else if (key == QLatin1String("Text")) {
                spec.text = value;
            } else if (key == QLatin1String("Keywords")) {
                spec.keywords = value;
            }
        }
        static const QSet<QString> kinds = {"Name", "Art", "Ability", "PT"};
        if (!kinds.contains(spec.kind)) {
            return {};
        }
        sheet.append(spec);
    }
    return sheet;
}

QString graveyardTokenCopyAbility(const QString &family, const QString &cost)
{
    const bool embalm = family == QLatin1String("Embalm");
    if ((!embalm && family != QLatin1String("Eternalize")) || cost.isEmpty() || cost.contains(QLatin1Char('|')) ||
        cost.contains(QLatin1Char('$')) || cost.contains(QLatin1Char(':')) || cost.contains(QLatin1Char('<'))) {
        return {};
    }
    // CR 702.128a Embalm: white Zombie copy; CR 702.129a Eternalize: black 4/4 Zombie copy. Both have no mana cost.
    return QStringLiteral("AB$ CopyPermanent | Cost$ %1 ExileFromGrave<1/CARDNAME> | ActivationZone$ Graveyard | "
                          "SorcerySpeed$ True | Defined$ Exiled | SetColor$ %3 | AddTypes$ Zombie | "
                          "SetManaCost$ None%4 | PrecostDesc$ %2")
        .arg(cost, family, embalm ? QStringLiteral("White") : QStringLiteral("Black"),
             embalm ? QString() : QStringLiteral(" | SetPower$ 4 | SetToughness$ 4"));
}

QString graveyardKeywordAbility(const QString &family, const QString &cost, QMap<QString, QString> *svars)
{
    if (family == QLatin1String("Embalm")) {
        return graveyardTokenCopyAbility(family, cost);
    }
    if (family != QLatin1String("Encore") || cost.isEmpty() || cost.contains(QLatin1Char('|')) ||
        cost.contains(QLatin1Char('$')) || cost.contains(QLatin1Char(':')) || cost.contains(QLatin1Char('<'))) {
        return {};
    }
    if (svars) {
        svars->insert(keywordSVar(u"DBEncoreCopy"),
                      QStringLiteral("DB$ CopyPermanent | Defined$ Exiled | PumpKeywords$ Haste | "
                                     "AtEOT$ Sacrifice | MustAttackPlayer$ Remembered"));
    }
    return QStringLiteral("AB$ RepeatEach | Cost$ %1 ExileFromGrave<1/CARDNAME> | ActivationZone$ Graveyard | "
                          "SorcerySpeed$ True | RepeatPlayers$ Opponent | RepeatSubAbility$ __kw_DBEncoreCopy | "
                          "PrecostDesc$ Encore")
        .arg(cost);
}

namespace
{

/// The one self `Mode$ RaiseCost | Amount$ <name>` static the payer can charge an announced number of times, and its
/// cost written as `<family><cost>` in @p keyword; -1 when there is none or it has another shape.
int announcedRaise(const CardFace &face, const QString &name, const QString &family, QString &keyword)
{
    int staticIndex = -1;
    int raises = 0;
    for (int i = 0; i < face.statics.size(); ++i) {
        const ScriptAbility &st = face.statics[i];
        if (st.api == QLatin1String("RaiseCost") && st.param(QStringLiteral("Amount")).trimmed() == name) {
            staticIndex = i;
            ++raises;
        }
    }
    if (raises != 1) {
        return -1;
    }
    const ScriptAbility &raise = face.statics[staticIndex];
    const QString cost = raise.param(QStringLiteral("Cost")).trimmed();
    static const QSet<QString> readKeys = {
        QStringLiteral("Mode"),   QStringLiteral("ValidCard"),  QStringLiteral("Type"),       QStringLiteral("Cost"),
        QStringLiteral("Amount"), QStringLiteral("EffectZone"), QStringLiteral("Description")};
    // Only a fixed, non-zero mana cost the payer can charge n times, on a static with `EffectZone$ All`.
    keyword = family + cost;
    const AltCastSpec repeated = AltCastSpec::parse(keyword);
    bool plain = !cost.contains(QLatin1Char(':')) && repeated.isSupported() && repeated.cost.mana.manaValue() > 0 &&
                 repeated.cost.mana.xCount() == 0 && !repeated.cost.tap && !repeated.cost.untap &&
                 raise.param(QStringLiteral("EffectZone")).trimmed() == QLatin1String("All") &&
                 raise.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self") &&
                 raise.param(QStringLiteral("Type")).trimmed() == QLatin1String("Spell");
    for (const auto &pair : raise.params) {
        plain = plain && readKeys.contains(pair.first);
    }
    return plain ? staticIndex : -1;
}

/// True when @p face already has a keyword paid an announced or chosen number of times (kicker and the like).
bool hasCountedCost(const CardFace &face)
{
    for (const QString &keyword : face.keywords) {
        if (keyword.startsWith(QLatin1String("Kicker:")) || keyword.startsWith(QLatin1String("Multikicker:")) ||
            keyword.startsWith(QLatin1String("Replicate:")) || keyword.startsWith(QLatin1String("Squad:")) ||
            keyword.startsWith(QLatin1String("Offspring:"))) {
            return true;
        }
    }
    return false;
}

/// ANNOUNCED-COST: see the call in CardScript::parse.
void rewriteAnnouncedCosts(CardFace &face)
{
    int spellIndex = -1;
    int spells = 0;
    for (int i = 0; i < face.abilities.size(); ++i) {
        if (face.abilities[i].kind == QLatin1String("SP")) {
            spellIndex = i;
            ++spells;
        }
    }
    if (spells != 1 || hasCountedCost(face)) {
        return;
    }
    const QStringList names =
        face.abilities[spellIndex].param(QStringLiteral("Announce")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (names.size() < 2) {
        return;
    }
    CardFace rewritten = face;
    for (int i = 0; i < names.size(); ++i) {
        const QString name = names[i].trimmed();
        if (rewritten.svars.value(name).trimmed() != QLatin1String("Number$0")) {
            return;
        }
        QString keyword;
        const int staticIndex = announcedRaise(rewritten, name, QStringLiteral("AnnouncedCost:"), keyword);
        if (staticIndex < 0) {
            return;
        }
        rewritten.statics.removeAt(staticIndex);
        rewritten.keywords.append(keyword);
        rewritten.svars[name] = QStringLiteral("Count$AnnouncedNumber.%1").arg(i);
    }
    auto &params = rewritten.abilities[spellIndex].params;
    for (qsizetype i = params.size() - 1; i >= 0; --i) {
        if (params.at(i).first == QLatin1String("Announce")) {
            params.removeAt(i);
        }
    }
    face = rewritten;
}

/// HAND-EXILE-DISCOUNT (the March cycle): "as an additional cost to cast this spell, you may exile any number of
/// <valid> cards from your hand. This spell costs {2} less to cast for each card exiled this way." Forge writes it as
/// `Announce$ N` on the one spell line (`SVar:N:Number$0`), a self `RaiseCost` of `ExileFromHand<Y/<valid>/...>` with
/// `SVar:Y:SVar$N`, and a self `Relative$ True` `ReduceCost` whose amount is `SVar:Z:SVar$Y/Times.2`. It becomes
/// `K:HandExileDiscount:<valid>`: the payer picks the cards as the spell is paid, each one covers {2} generic, and N
/// reads the number exiled (the count the payment records as the convoked number, which no spell with this keyword
/// can otherwise have). A shape this can't write is left as it was.
void rewriteHandExileDiscount(CardFace &face)
{
    int spellIndex = -1;
    int spells = 0;
    for (int i = 0; i < face.abilities.size(); ++i) {
        if (face.abilities[i].kind == QLatin1String("SP")) {
            spellIndex = i;
            ++spells;
        }
    }
    if (spells != 1 || hasCountedCost(face)) {
        return;
    }
    for (const QString &keyword : std::as_const(face.keywords)) {
        const QString word = keyword.section(QLatin1Char(':'), 0, 0);
        if (word == QLatin1String("Convoke") || word == QLatin1String("Delve") || word == QLatin1String("Improvise") ||
            word == QLatin1String("HandExileDiscount")) {
            return;
        }
    }
    const QString name = face.abilities[spellIndex].param(QStringLiteral("Announce")).trimmed();
    if (name.isEmpty() || name.contains(QLatin1Char(',')) ||
        face.svars.value(name).trimmed() != QLatin1String("Number$0")) {
        return;
    }
    static const QSet<QString> readKeys = {
        QStringLiteral("Mode"),        QStringLiteral("ValidCard"), QStringLiteral("Type"),
        QStringLiteral("Cost"),        QStringLiteral("Amount"),    QStringLiteral("EffectZone"),
        QStringLiteral("Description"), QStringLiteral("Relative"),  QStringLiteral("Secondary")};
    const auto selfSpell = [](const ScriptAbility &st) {
        bool plain = st.param(QStringLiteral("ValidCard")).trimmed() == QLatin1String("Card.Self") &&
                     st.param(QStringLiteral("Type")).trimmed() == QLatin1String("Spell") &&
                     st.param(QStringLiteral("EffectZone")).trimmed() == QLatin1String("All");
        for (const auto &pair : st.params) {
            plain = plain && readKeys.contains(pair.first);
        }
        return plain;
    };
    int raiseIndex = -1;
    int reduceIndex = -1;
    for (int i = 0; i < face.statics.size(); ++i) {
        const ScriptAbility &st = face.statics[i];
        if (st.api == QLatin1String("RaiseCost") && selfSpell(st) && !st.has(QStringLiteral("Amount"))) {
            if (raiseIndex >= 0) {
                return;
            }
            raiseIndex = i;
        } else if (st.api == QLatin1String("ReduceCost") && selfSpell(st) &&
                   st.param(QStringLiteral("Relative")).trimmed() == QLatin1String("True")) {
            if (reduceIndex >= 0) {
                return;
            }
            reduceIndex = i;
        }
    }
    if (raiseIndex < 0 || reduceIndex < 0) {
        return;
    }
    // Cost$ ExileFromHand<Y/<valid>/<description>>: the whole cost, Y the announced name.
    const QString cost = face.statics[raiseIndex].param(QStringLiteral("Cost")).trimmed();
    static const QString prefix = QStringLiteral("ExileFromHand<");
    if (!cost.startsWith(prefix) || !cost.endsWith(QLatin1Char('>'))) {
        return;
    }
    const QStringList fields = cost.mid(prefix.size(), cost.size() - prefix.size() - 1).split(QLatin1Char('/'));
    if (fields.size() < 2 || fields.size() > 3) {
        return;
    }
    const QString count = fields[0].trimmed();
    const QString valid = fields[1].trimmed();
    if (face.svars.value(count).trimmed() != QLatin1String("SVar$") + name || valid.isEmpty() ||
        valid.contains(QLatin1Char(';')) || valid.contains(QLatin1Char(':')) || valid.contains(QLatin1Char('|'))) {
        return;
    }
    const QString amount = face.statics[reduceIndex].param(QStringLiteral("Amount")).trimmed();
    if (face.svars.value(amount).trimmed() != QLatin1String("SVar$") + count + QLatin1String("/Times.2")) {
        return;
    }
    // The valid selector must be one a hand pick reads whole (`Card.Blue`).
    const Cost parsedCost = Cost::parse(QStringLiteral("ExileFromHand<1/%1>").arg(valid));
    AltCostPick pick;
    QStringList why;
    if (parsedCost.parts.size() != 1 || !AltCostPick::fromAbilityCostPart(parsedCost.parts.first(), pick, why) ||
        pick.kind != AltCostPick::ExileFromHand || pick.cmcEqualsX || pick.self || !pick.alternates.isEmpty()) {
        return;
    }
    // Remove the later index first so the earlier one stays valid.
    face.statics.removeAt(qMax(raiseIndex, reduceIndex));
    face.statics.removeAt(qMin(raiseIndex, reduceIndex));
    face.keywords.append(QStringLiteral("HandExileDiscount:") + valid);
    face.svars[name] = QStringLiteral("Count$Convoked$Amount");
    auto &params = face.abilities[spellIndex].params;
    for (qsizetype i = params.size() - 1; i >= 0; --i) {
        if (params.at(i).first == QLatin1String("Announce")) {
            params.removeAt(i);
        }
    }
}

} // namespace

// KW-EVOKE: `K:Evoke:<cost>` (CR 702.74) is a way to cast the spell for <cost> instead of its mana cost, plus a
// triggered ability that sacrifices the permanent when it enters, but only if it was cast that way. The trigger is
// offered only for an evoked card (`Card.Self+evoked`) and rechecks on resolution (`Condition$ Evoked`), both read
// from the card. The alternative cost is the generic AlternativeCost static the payer picks with alt_cost.
static void expandEvoke(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Evoke:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Evoke$ True")
                    .arg(keyword.mid(6).trimmed())));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                "ValidCard$ Card.Self+evoked | Execute$ __kw_EvokeSac | TriggerDescription$ Evoke (When this "
                "enters, sacrifice it if its evoke cost was paid.)")));
            face.svars.insert(keywordSVar(u"EvokeSac"), QStringLiteral("DB$ Sacrifice | Condition$ Evoked"));
            break;
        }
    }
}

// t8-638: "as this enters, pay any amount of life" keeps the amount in an SVar (`StoreSVar`) that the card's other
// lines read. The permanent holds it as its chosen number, so the SVar reads that. Only for a face that names no
// number of its own.
static void expandStoredChosenAmount(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        if (text.contains(QLatin1String("ChooseNumber")) || text.contains(QLatin1String("ChosenNumber"))) {
            break;
        }
        for (const ScriptAbility &line : std::as_const(face.replacements)) {
            const ScriptAbility body =
                ScriptAbility::parse(face.svars.value(line.param(QStringLiteral("ReplaceWith")).trimmed()));
            const QString stored = body.param(QStringLiteral("SVar")).trimmed();
            if (line.api == QLatin1String("Moved") && body.api == QLatin1String("StoreSVar") &&
                body.param(QStringLiteral("Cost")).trimmed() == QLatin1String("Mandatory PayLife<X>") &&
                face.svars.value(stored).trimmed() == QLatin1String("Number$0")) {
                face.svars.insert(stored, QStringLiteral("Count$ChosenNumber"));
            }
        }
    }
}

// KW-SPECTACLE: `K:Spectacle:<cost>` (CR 702.137) is a way to cast the spell for <cost> if an opponent lost life
// this turn: the generic AlternativeCost static gated by the turn's life-lost count (measured only with automation
// on).
static void expandSpectacle(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Spectacle:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ Hand | CheckSVar$ __kw_SpectacleX | SVarCompare$ GE1 | "
                               "CastMode$ Spectacle")
                    .arg(keyword.mid(10).trimmed())));
            face.svars.insert(keywordSVar(u"SpectacleX"), QStringLiteral("Count$LifeOppsLostThisTurn"));
            break;
        }
    }
}

// KW-EMERGE: `K:Emerge:<cost>[:<valid>]` (CR 702.119) is a way to cast the spell by sacrificing a creature (or the
// <valid> permanent) and paying <cost> reduced by its mana value. The sacrifice is the one pick of the generic
// AlternativeCost static (Emerge$ marks it); the payment prices the reduction once the pick is made.
static void expandEmerge(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Emerge:"))) {
                continue;
            }
            const QStringList fields = keyword.split(QLatin1Char(':'));
            const QString valid = fields.size() > 2 && !fields.at(2).trimmed().isEmpty() ? fields.at(2).trimmed()
                                                                                         : QStringLiteral("Creature");
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 Sac<1/%2> | EffectZone$ All | Emerge$ True")
                    .arg(fields.at(1).trimmed(), valid)));
            break;
        }
    }
}

// KW-MUTATE: `K:Mutate:<cost>` (CR 702.140) is a way to cast a creature spell for <cost>, targeting a non-Human
// creature its caster owns; as it resolves it merges with that creature instead of entering. The alternative cost
// is the generic AlternativeCost static (Mutate$ marks it); the target is the spell's arrow, read on resolution.
static void expandMutate(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Mutate:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Mutate$ True")
                    .arg(keyword.mid(7).trimmed())));
            break;
        }
    }
}

// BEGINPHASE-OPTIONAL: "You may skip your draw step. If you do, <body>" (a BeginPhase replacement with Optional$)
// is offered as the step begins: an optional Phase trigger whose chain skips the rest of the step (SkipPhase
// Duration$ CurrentStep) and then runs the line's ReplaceWith$ body. Declining the offer leaves the step.
static void expandBeginPhaseOptional(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const ScriptAbility &line : std::as_const(face.replacements)) {
            const BeginPhaseOptional optional = BeginPhaseOptional::parse(line, face);
            if (!optional.supported) {
                continue;
            }
            QString chain = QStringLiteral("DB$ SkipPhase | Defined$ You | Step$ Draw | Duration$ CurrentStep");
            if (!optional.replaceWith.isEmpty()) {
                chain += QStringLiteral(" | SubAbility$ ") + optional.replaceWith;
            }
            face.svars.insert(keywordSVar(u"BeginPhaseOptionalSkip"), chain);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Phase | Phase$ Draw | ValidPlayer$ You | TriggerZones$ Battlefield | "
                               "OptionalDecider$ You | Execute$ __kw_BeginPhaseOptionalSkip | TriggerDescription$ %1")
                    .arg(optional.description.isEmpty() ? QStringLiteral("You may skip your draw step.")
                                                        : optional.description)));
            break;
        }
    }
}

// KW-BLITZ: `K:Blitz:<cost>` (CR 702.152) is a way to cast the spell for <cost> instead of its mana cost. The
// permanent gains haste, "when this creature dies, draw a card", and is sacrificed at the next end step. Like
// Evoke, the alternative cost is the generic AlternativeCost static the payer picks with alt_cost (marked Blitz$),
// which the payment records on the card. Both triggers are offered only for a blitzed card (`Card.Self+blitzed`).
// The dies trigger looks back at the permanent as it last was on the battlefield (CR 603.10a), so its draw has no
// `Condition$ Blitzed`: by the time it resolves the card has left and the record is gone.
static void expandBlitz(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Blitz:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Blitz$ True")
                    .arg(keyword.mid(6).trimmed())));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                "ValidCard$ Card.Self+blitzed | Execute$ __kw_BlitzEnter | TriggerDescription$ Blitz (If "
                "this creature was cast for its blitz cost, it gains haste and \"When this creature "
                "dies, draw a card.\" Sacrifice it at the beginning of the next end step.)")));
            face.svars.insert(keywordSVar(u"BlitzEnter"),
                              QStringLiteral("DB$ Pump | KW$ Haste | Defined$ Self | Duration$ Permanent | "
                                             "Condition$ Blitzed | SubAbility$ __kw_BlitzSchedule"));
            face.svars.insert(keywordSVar(u"BlitzSchedule"),
                              QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                             "RememberObjects$ Self | Execute$ __kw_BlitzSac | TriggerDescription$ "
                                             "Sacrifice this creature at the beginning of the next end step."));
            // The delayed trigger has no source permanent: it finds the creature by what it remembered (the same object
            // only), and its controller can sacrifice it only while they control it.
            face.svars.insert(keywordSVar(u"BlitzSac"),
                              QStringLiteral("DB$ SacrificeAll | Defined$ Remembered | Controller$ You"));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                "Card.Self+blitzed | Execute$ __kw_BlitzDraw | TriggerDescription$ When this creature dies, draw a "
                "card.")));
            face.svars.insert(keywordSVar(u"BlitzDraw"), QStringLiteral("DB$ Draw | NumCards$ 1"));
            break;
        }
    }
}

// KW-DASH: `K:Dash:<cost>` (CR 702.109) is a way to cast the spell from hand for <cost> instead of its mana cost.
// The permanent has haste and is returned to its owner's hand at the beginning of the next end step. The cost is
// the generic AlternativeCost static (marked Dash$, hand only) and the payment records it on the card; the haste
// and the return are offered only for a dashed card (`Card.Self+dashed`). The return finds the card by what the
// delayed trigger remembered, so a card that has left meanwhile is not moved.
static void expandDash(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Dash:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Dash$ True")
                    .arg(keyword.mid(5).trimmed())));
            face.statics.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ Continuous | Affected$ Card.Self+dashed | AddKeyword$ Haste | Description$ It has haste while "
                "dashed.")));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self+dashed | "
                "Execute$ __kw_DashSchedule | TriggerDescription$ Dash (Return it to its owner's hand at the beginning "
                "of "
                "the next end step.)")));
            face.svars.insert(keywordSVar(u"DashSchedule"),
                              QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                             "RememberObjects$ Self | Execute$ __kw_DashReturn | TriggerDescription$ "
                                             "Return it to its owner's hand."));
            face.svars.insert(keywordSVar(u"DashReturn"),
                              QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                                             "Destination$ Hand"));
            break;
        }
    }
}

// KW-IMPENDING (CR 702.176): `K:Impending:<N>:<cost>` is a way to cast the permanent from hand for <cost>; cast so,
// it enters with N time counters (the etbCounter keyword, judged on the cast record), is not a creature while it
// has a time counter, and at the beginning of its controller's end step loses one. The cost is the generic
// AlternativeCost static (marked Impending$, hand only) and the payment records it on the card, so everything else
// is offered only for an impended card (`Card.Self+impended`); the record stays while it is on the battlefield and
// goes when it leaves.
static void expandImpending(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        QStringList added;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            if (parts.value(0).trimmed() != QLatin1String("Impending") || parts.size() != 3) {
                continue;
            }
            bool isInt = false;
            const int amount = parts.value(1).trimmed().toInt(&isInt);
            if (!isInt || amount < 1 || parts.value(2).trimmed().isEmpty()) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ Hand | Impending$ True")
                    .arg(parts.value(2).trimmed())));
            added.append(QStringLiteral("etbCounter:TIME:%1:ValidCard$ Card.Self+impended").arg(amount));
            face.statics.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ Continuous | Affected$ Card.Self+impended+counters_GE1_TIME | "
                "RemoveType$ Creature | Description$ It isn't a creature while it has a time counter.")));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                "IsPresent$ Card.Self+impended+counters_GE1_TIME | Execute$ __kw_ImpendingTick | "
                "TriggerDescription$ At the beginning of your end step, remove a time counter from it.")));
            face.svars.insert(keywordSVar(u"ImpendingTick"),
                              QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1"));
            break;
        }
        face.keywords.append(added);
    }
}

// KW-BESTOW: `K:Bestow:<cost>[:<extra>]` (CR 702.103) is a way to cast the spell for <cost> instead of its mana
// cost; the spell is then an Aura spell with enchant creature. The cost is the generic AlternativeCost static
// (marked Bestow$, any zone) and the payment records it on the card; the server reads that record to give the spell
// and the attached permanent the Aura face, and to turn it back into a creature when it is unattached.
static void expandBestow(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Bestow:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Bestow$ True")
                    .arg(keyword.mid(7).section(QLatin1Char(':'), 0, 0).trimmed())));
            break;
        }
    }
}

// KW-WARP: `K:Warp:<cost>` (CR 702.185) is a way to cast the spell from hand for <cost> instead of its mana cost.
// The permanent is exiled at the beginning of the next end step, and its owner may cast it from exile on a later
// turn. The cost is the generic AlternativeCost static (marked Warp$, hand, or the graveyard through a Warp
// permission), the payment records it on the card, and the exile is offered only for a warped card
// (`Card.Self+warped`), so a flickered permanent (a new object) is not exiled. The exile finds the card by what the
// delayed trigger remembered, then grants the cast through a stored play permission that lasts while the card stays
// in exile and is listed only from a later turn
// (`MayPlayLaterTurn$`), so a card another effect exiled has none.
static void expandWarp(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Warp:"))) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ Hand,Graveyard | Warp$ True")
                    .arg(keyword.mid(5).trimmed())));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self+warped | "
                "Execute$ __kw_WarpSchedule | TriggerDescription$ Warp (Exile it at the beginning of the next end "
                "step, "
                "then you may cast it from exile on a later turn.)")));
            face.svars.insert(keywordSVar(u"WarpSchedule"),
                              QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                             "RememberObjects$ Self | Execute$ __kw_WarpExile | TriggerDescription$ "
                                             "Exile it."));
            face.svars.insert(
                keywordSVar(u"WarpExile"),
                QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                               "Destination$ Exile | RememberChanged$ True | ForgetOtherRemembered$ True | "
                               "SubAbility$ __kw_WarpLater"));
            face.svars.insert(
                keywordSVar(u"WarpLater"),
                QStringLiteral("DB$ Effect | StaticAbilities$ __kw_WarpPlay | RememberObjects$ Remembered | "
                               "Duration$ Permanent | ForgetOnMoved$ Exile | SubAbility$ __kw_WarpClean"));
            face.svars.insert(
                keywordSVar(u"WarpPlay"),
                QStringLiteral("Mode$ Continuous | MayPlay$ True | MayPlayPlayer$ CardOwner | MayPlayLaterTurn$ True | "
                               "Affected$ Card.IsRemembered | AffectedZone$ Exile | Description$ You "
                               "may cast it from exile on a later turn."));
            face.svars.insert(keywordSVar(u"WarpClean"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True"));
            break;
        }
    }
}

// KW-PROTOTYPE (CR 702.160): `K:Prototype:<cost>:<P>:<T>` is a way to cast the spell from hand for <cost> instead
// of its mana cost; the permanent then has that mana cost (so its colour and mana value) and that power and
// toughness (CR 718.3b). The cost is the generic AlternativeCost static (marked Prototype$, hand only) and the
// payment records it on the card; the server reads the prototype values from the keyword while it is recorded.
static void expandPrototype(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Prototype:"))) {
                continue;
            }
            const QStringList fields = keyword.split(QLatin1Char(':'));
            if (fields.size() != 4) {
                continue;
            }
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ Hand | Prototype$ True | Description$ Prototype %1")
                    .arg(fields.at(1).trimmed())));
            break;
        }
    }
}

// KW-OVERLOAD (CR 702.96): `K:Overload:<cost>` is a way to cast the spell for <cost> instead of its mana cost, and
// if you do its text says "each" where it said "target". The cost is the generic AlternativeCost static (marked
// Overload$ so paying it marks the spell overloaded); the "each" text is stored as an SVar the resolver runs in
// place of the `SP$` line. A spell with no such form gets neither, so it is cast only the normal way.
static void expandOverload(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Overload:"))) {
                continue;
            }
            const ScriptAbility *spell = nullptr;
            int spells = 0;
            for (const ScriptAbility &a : std::as_const(face.abilities)) {
                if (a.kind == QLatin1String("SP")) {
                    spell = &a;
                    ++spells;
                }
            }
            QString reason;
            const ScriptAbility each = spells == 1 ? overloadedSpell(*spell, face.svars, reason) : ScriptAbility();
            if (!each.isValid()) {
                break;
            }
            QStringList text{QStringLiteral("%1$ %2").arg(each.kind, each.api)};
            for (const auto &pair : each.params) {
                text << QStringLiteral("%1$ %2").arg(pair.first, pair.second);
            }
            face.svars.insert(kOverloadSpellSVar, text.join(QStringLiteral(" | ")));
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Overload$ True")
                    .arg(keyword.mid(9).trimmed())));
            break;
        }
    }
}

// KW-AWAKEN (CR 702.113): `K:Awaken:<N>:<cost>` is a way to cast the spell for <cost> instead of its mana cost; if
// it was, put N +1/+1 counters on a land you control and it becomes a 0/0 Elemental creature with haste that's
// still a land. Written as the generic AlternativeCost static (marked Awaken$ so the payer records the cast as
// "kicked") and two `Condition$ Kicked` links at the end of the spell's chain. A shape this can't write (a second
// kicker, no one `SP$` line, an N that isn't a positive integer, an odd cost) is left as it was; checkKeywords
// reports it as `keyword:Awaken.shape`.
static void expandAwaken(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Awaken:"))) {
                continue;
            }
            const QStringList parts = keyword.split(QLatin1Char(':'));
            bool isInt = false;
            const int counters = parts.size() == 3 ? parts[1].trimmed().toInt(&isInt) : 0;
            const QString cost = parts.size() == 3 ? parts[2].trimmed() : QString();
            if (!isInt || counters < 1 || cost.isEmpty() || cost.contains(QLatin1Char('|')) ||
                cost.contains(QLatin1Char('$')) || cost.contains(QLatin1Char('<')) ||
                face.svars.contains(keywordSVar(u"AwakenCounters"))) {
                break;
            }
            bool hasKicker = false;
            for (const QString &other : std::as_const(face.keywords)) {
                hasKicker = hasKicker || other.startsWith(QLatin1String("Kicker:")) ||
                            other.startsWith(QLatin1String("Multikicker:"));
            }
            int spellIndex = -1;
            int spells = 0;
            for (int i = 0; i < face.abilities.size(); ++i) {
                if (face.abilities[i].kind == QLatin1String("SP")) {
                    spellIndex = i;
                    ++spells;
                }
            }
            if (hasKicker || spells != 1) {
                break;
            }
            // Walk the SubAbility chain to its last link.
            QString tail; // empty: the SP$ line itself
            QSet<QString> seen;
            bool walkable = true;
            QString next = face.abilities[spellIndex].param(QStringLiteral("SubAbility"));
            while (!next.isEmpty()) {
                const auto found = face.svars.constFind(next);
                if (found == face.svars.constEnd() || seen.contains(next)) {
                    walkable = false;
                    break;
                }
                seen.insert(next);
                tail = next;
                next = ScriptAbility::parse(found.value()).param(QStringLiteral("SubAbility"));
            }
            if (!walkable) {
                break;
            }
            if (tail.isEmpty()) {
                face.abilities[spellIndex].params.append(
                    {QStringLiteral("SubAbility"), keywordSVar(u"AwakenCounters")});
            } else {
                face.svars[tail] += QStringLiteral(" | SubAbility$ __kw_AwakenCounters");
            }
            face.svars.insert(keywordSVar(u"AwakenCounters"),
                              QStringLiteral("DB$ PutCounter | ValidTgts$ Land.YouCtrl | TgtPrompt$ Select target land "
                                             "you control | CounterType$ P1P1 | CounterNum$ %1 | Condition$ Kicked | "
                                             "SubAbility$ __kw_AwakenAnimate")
                                  .arg(counters));
            face.svars.insert(keywordSVar(u"AwakenAnimate"),
                              QStringLiteral("DB$ Animate | Defined$ Targeted | Power$ 0 | Toughness$ 0 | Types$ "
                                             "Creature,Elemental | Keywords$ Haste | Duration$ Permanent | "
                                             "Condition$ Kicked"));
            face.statics.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                               "Cost$ %1 | EffectZone$ All | Awaken$ True")
                    .arg(cost)));
            break;
        }
    }
}

// PSEUDO-KICKER: "as an additional cost to cast this spell, you may pay <cost> any number of times" is written as a
// self `Mode$ RaiseCost | Type$ Spell | Cost$ <cost> | Amount$ N` static plus `Announce$ N` on the one spell line,
// with `SVar:N:Number$0` as the placeholder the announce fills. It is not kicker (CR 702.33), so the spell must
// never count as kicked. Written as `K:RepeatedCost:<cost>` (the payer charges it the announced number of times)
// with N read as `Count$TimesCostRepeated`; the Announce$ the payment now answers is dropped. A shape this can't
// write is left as it was (the Announce$ then stays unreadable).
static void expandPseudoKicker(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int spellIndex = -1;
        int spells = 0;
        for (int i = 0; i < face.abilities.size(); ++i) {
            if (face.abilities[i].kind == QLatin1String("SP")) {
                spellIndex = i;
                ++spells;
            }
        }
        // The payer announces one count, so a face that already has a counted cost is left alone.
        if (spells != 1 || hasCountedCost(face)) {
            continue;
        }
        const QString name = face.abilities[spellIndex].param(QStringLiteral("Announce")).trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char(',')) || name.contains(QLatin1Char(';')) ||
            face.svars.value(name).trimmed() != QLatin1String("Number$0")) {
            continue;
        }
        QString keyword;
        const int staticIndex = announcedRaise(face, name, QStringLiteral("RepeatedCost:"), keyword);
        if (staticIndex < 0) {
            continue;
        }
        face.statics.removeAt(staticIndex);
        face.keywords.append(keyword);
        face.svars[name] = QStringLiteral("Count$TimesCostRepeated");
        auto &params = face.abilities[spellIndex].params;
        for (qsizetype i = params.size() - 1; i >= 0; --i) {
            if (params.at(i).first == QLatin1String("Announce")) {
                params.removeAt(i);
            }
        }
    }
}

// ANNOUNCED-COST: the same shape with two or more names (`Announce$ N,M`, one RaiseCost static each). One payment
// count can't carry several, so each becomes `K:AnnouncedCost:<cost>`, asked as the spell is cast, and its name
// reads `Count$AnnouncedNumber.<index>`. All names must fit, or the face is left as it was.
static void expandAnnouncedCost(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        rewriteAnnouncedCosts(face);
    }
}

// HAND-EXILE-DISCOUNT: the March cycle's "exile any number of <colour> cards from your hand, {2} less each".
static void expandHandExileDiscount(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        rewriteHandExileDiscount(face);
    }
}

// KW-EVOLVE (CR 702.100a): "whenever a creature enters the battlefield under your control, if that creature's
// power is greater than this creature's power or that creature's toughness is greater than this creature's
// toughness, put a +1/+1 counter on this creature". The comparison is the existing `Condition$ Evolve` (the server
// fills the entering card and the source's P/T); the counter is an ordinary PutCounter.
static void expandEvolve(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QStringLiteral("Evolve")) || face.svars.contains(keywordSVar(u"EvolvePut"))) {
            continue;
        }
        face.triggers.append(ScriptAbility::parse(QStringLiteral(
            "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
            "Creature.YouCtrl+Other | Condition$ Evolve | TriggerZones$ Battlefield | Execute$ "
            "__kw_EvolvePut | TriggerDescription$ Evolve (Whenever a creature enters the battlefield under "
            "your control, if that creature has greater power or toughness than this creature, put a "
            "+1/+1 counter on this creature.)")));
        face.svars.insert(keywordSVar(u"EvolvePut"),
                          QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1"));
    }
}

// KW-LIVING-WEAPON (CR 702.92a): on entering, make a 0/0 black Phyrexian Germ token and attach this Equipment to
// it. KW-JOB-SELECT and KW-FOR-MIRRODIN are the same shape with their own token (a 1/1 Hero, a 2/2 red Rebel).
// The token's stats and abilities come from the token script, not from here.
static void expandLivingWeapon(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        expandAttachTokenKeyword(
            face, QStringLiteral("Living Weapon"), keywordSVar(u"LivingWeapon"), QStringLiteral("b_0_0_phyrexian_germ"),
            QStringLiteral("Living weapon: on entering, make a 0/0 black Phyrexian Germ token and attach this "
                           "Equipment to it."));
        expandAttachTokenKeyword(face, QStringLiteral("Job select"), keywordSVar(u"JobSelect"),
                                 QStringLiteral("c_1_1_hero"),
                                 QStringLiteral("Job select: on entering, make a 1/1 colorless Hero token and attach "
                                                "this Equipment to it."));
        expandAttachTokenKeyword(
            face, QStringLiteral("For Mirrodin"), keywordSVar(u"ForMirrodin"), QStringLiteral("r_2_2_rebel"),
            QStringLiteral("For Mirrodin! On entering, make a 2/2 red Rebel and attach this Equipment to it."));
    }
}

// KW-LIVING-METAL (CR 702.148): "During your turn, this permanent is a creature in addition to its other types."
// The printed type line stays and the existing AddType static adds Creature while its controller's turn it is, so
// combat, blocking and the printed P/T read a Vehicle as a creature. Only the face that prints the keyword gets
// the line (a transforming card's back face has its own keywords), and a script that already writes the static
// out keeps its own line instead of getting a second one.
static void expandLivingMetal(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QStringLiteral("Living metal"))) {
            continue;
        }
        const bool present = std::any_of(face.statics.cbegin(), face.statics.cend(), [](const ScriptAbility &line) {
            return line.api == QLatin1String("Continuous") &&
                   line.param(QStringLiteral("Condition")).trimmed() == QLatin1String("PlayerTurn") &&
                   line.param(QStringLiteral("AddType")).contains(QLatin1String("Creature"));
        });
        if (present) {
            continue;
        }
        face.statics.append(ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | Condition$ PlayerTurn | AddType$ Creature | "
                           "Description$ Living metal")));
    }
}

// KW-EXPLOIT (CR 702.110): "when this creature enters, you may sacrifice a creature". Exploit$ marks the sacrifice
// so the server notes it for Mode$ Exploited triggers.
static void expandExploit(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QStringLiteral("Exploit"))) {
            continue;
        }
        face.triggers.append(ScriptAbility::parse(
            QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                           "Execute$ __kw_ExploitSac | TriggerDescription$ Exploit (When this creature enters, you may "
                           "sacrifice a creature.)")));
        face.svars.insert(keywordSVar(u"ExploitSac"),
                          QStringLiteral("DB$ Sacrifice | SacValid$ Creature | Optional$ True | Exploit$ True"));
    }
}

// E5 KW-SOULBOND (CR 702.95): a bare `K:Soulbond` is two "you may pair" triggers: this creature enters (pick an
// unpaired creature you control), and another creature you control enters (pair with it). The resolve checks the
// pair is still legal. Any parameter is another shape and stays manual (checkKeywords).
static void expandSoulbond(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QStringLiteral("Soulbond")) || face.svars.contains(keywordSVar(u"SoulbondSelf"))) {
            continue;
        }
        face.triggers.append(ScriptAbility::parse(
            QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                           "Execute$ __kw_SoulbondSelf | TriggerDescription$ Soulbond (You may pair this creature with "
                           "another unpaired "
                           "creature when either enters.)")));
        face.triggers.append(ScriptAbility::parse(QStringLiteral(
            "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
            "TriggerZones$ Battlefield | Execute$ __kw_SoulbondOther | TriggerDescription$ Soulbond (You may pair this "
            "creature with another unpaired creature when either enters.)")));
        face.svars.insert(keywordSVar(u"SoulbondSelf"), QStringLiteral("DB$ Soulbond | Pair$ Pick"));
        face.svars.insert(keywordSVar(u"SoulbondOther"), QStringLiteral("DB$ Soulbond | Pair$ Entering"));
    }
}

// KW-FABRICATE (CR 702.123): `K:Fabricate:<N>` (integer N >= 1) is "when this permanent enters, put N +1/+1
// counters on it or create N 1/1 colorless Servo artifact creature tokens", a choice made by its controller.
// Written as the enters trigger and the GenericChoice it stands for; anything else is left for checkKeywords.
static void expandFabricate(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            static const QLatin1String prefix("Fabricate:");
            if (!keyword.startsWith(prefix)) {
                continue;
            }
            bool isInt = false;
            const int amount = keyword.mid(prefix.size()).trimmed().toInt(&isInt);
            if (!isInt || amount < 1) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            const QString trig = keywordSVar(u"FabricateTrig") + suffix;
            const QString counters = keywordSVar(u"FabricateCounters") + suffix;
            const QString servos = keywordSVar(u"FabricateServos") + suffix;
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                               "Execute$ %1 | TriggerDescription$ Fabricate %2 (When this permanent enters, put %2 "
                               "+1/+1 counter(s) on it or create %2 1/1 colorless Servo artifact creature "
                               "token(s).)")
                    .arg(trig)
                    .arg(amount)));
            face.svars.insert(
                trig, QStringLiteral("DB$ GenericChoice | Choices$ %1,%2 | Defined$ You").arg(counters, servos));
            face.svars.insert(counters, QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                                                       "CounterNum$ %1 | SpellDescription$ Put %1 +1/+1 counter(s) "
                                                       "on this permanent.")
                                            .arg(amount));
            face.svars.insert(servos, QStringLiteral("DB$ Token | TokenScript$ c_1_1_a_servo | TokenAmount$ %1 | "
                                                     "SpellDescription$ Create %1 1/1 Servo artifact creature "
                                                     "token(s).")
                                          .arg(amount));
            ++instance;
        }
    }
}

// KW-CHAMPION (CR 702.72): `K:Champion:<types>` is "when this enters, sacrifice it unless you exile another <type>
// you control; when it leaves, return the exiled card". `<types>` is `Creature` or comma-separated creature types.
// Written as the two triggers and the SVars they stand for; a type that is not a plain word is left for
// checkKeywords.
static void expandChampion(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            static const QLatin1String prefix("Champion:");
            if (!keyword.startsWith(prefix) || instance > 0) {
                continue;
            }
            const QStringList types = keyword.mid(prefix.size()).split(QLatin1Char(','), Qt::KeepEmptyParts);
            QStringList alternatives;
            bool valid = !types.isEmpty();
            static const QRegularExpression word(QStringLiteral("^[A-Za-z]+$"));
            for (const QString &raw : types) {
                const QString type = raw.trimmed();
                if (!word.match(type).hasMatch()) {
                    valid = false;
                    break;
                }
                alternatives.append(type == QLatin1String("Creature")
                                        ? QStringLiteral("Creature.Other+YouCtrl")
                                        : QStringLiteral("Permanent.%1+Other+YouCtrl").arg(type));
            }
            if (!valid) {
                continue;
            }
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ __kw_ChampionExile | TriggerDescription$ Champion (When this enters, sacrifice it unless you "
                "exile another permanent you control of the type.)")));
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
                               "Execute$ __kw_ChampionReturn | TriggerDescription$ Champion (When this leaves the "
                               "battlefield, return the "
                               "exiled card to the battlefield under its owner's control.)")));
            face.svars.insert(keywordSVar(u"ChampionExile"),
                              QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                             "ChangeType$ %1 | ChangeNum$ 1 | Hidden$ True | Optional$ True | "
                                             "RememberChanged$ True | SubAbility$ __kw_ChampionSac")
                                  .arg(alternatives.join(QLatin1Char(','))));
            face.svars.insert(keywordSVar(u"ChampionSac"),
                              QStringLiteral("DB$ Sacrifice | Defined$ Self | ConditionCheckSVar$ __kw_ChampionX | "
                                             "ConditionSVarCompare$ EQ0 | SubAbility$ __kw_ChampionCleanup"));
            face.svars.insert(keywordSVar(u"ChampionX"), QStringLiteral("Count$RememberedSize"));
            face.svars.insert(keywordSVar(u"ChampionCleanup"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True"));
            face.svars.insert(keywordSVar(u"ChampionReturn"),
                              QStringLiteral("DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | "
                                             "Destination$ Battlefield"));
            ++instance;
        }
    }
}

// KW-HAND-SELF-COST (CR 702.87, 702.53, 702.57, 702.95): `Level up`, `Transmute`, `Transfigure` and `Reinforce` are
// activated abilities whose cost discards or sacrifices this card. Written as the ability each stands for; the
// paid card's mana value is read back through the cost-paid record (`Discarded$` / `Sacrificed$`). A cost that is
// not plain mana is left for checkKeywords.
static void expandHandSelfCost(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            const int colon = keyword.indexOf(QLatin1Char(':'));
            if (colon < 0) {
                continue;
            }
            const QString name = keyword.left(colon);
            QString rest = keyword.mid(colon + 1).trimmed();
            const bool oneCost = name == QLatin1String("Level up") || name == QLatin1String("Transmute") ||
                                 name == QLatin1String("Transfigure");
            const bool reinforce = name == QLatin1String("Reinforce");
            if (!oneCost && !reinforce) {
                continue;
            }
            QString amount;
            if (reinforce) {
                const int split = rest.indexOf(QLatin1Char(':'));
                if (split < 1) {
                    continue;
                }
                amount = rest.left(split).trimmed();
                rest = rest.mid(split + 1).trimmed();
            }
            if (rest.isEmpty() || rest.contains(QLatin1Char('|')) || rest.contains(QLatin1Char('$')) ||
                rest.contains(QLatin1Char(':'))) {
                continue;
            }
            const QString cost = rest;
            if (name == QLatin1String("Level up")) {
                face.abilities.append(ScriptAbility::parse(
                    QStringLiteral("AB$ PutCounter | Cost$ %1 | Defined$ Self | CounterType$ LEVEL | CounterNum$ 1 | "
                                   "SorcerySpeed$ True | PrecostDesc$ Level up")
                        .arg(cost)));
            } else if (name == QLatin1String("Transmute") || name == QLatin1String("Transfigure")) {
                const bool transmute = name == QLatin1String("Transmute");
                const QString svar = transmute ? keywordSVar(u"TransmuteX") : keywordSVar(u"TransfigureX");
                if (face.svars.contains(svar)) {
                    continue; // a second instance reads the first one's value; leave it for checkKeywords
                }
                face.svars.insert(svar, transmute ? QStringLiteral("Discarded$CardManaCost")
                                                  : QStringLiteral("Sacrificed$CardManaCost"));
                face.abilities.append(ScriptAbility::parse(
                    transmute ? QStringLiteral("AB$ ChangeZone | Cost$ %1 Discard<1/CARDNAME> | ActivationZone$ Hand | "
                                               "SorcerySpeed$ True | Origin$ Library | Destination$ Hand | "
                                               "ChangeType$ Card.cmcEQ%2 | ChangeNum$ 1 | Reveal$ True | "
                                               "PrecostDesc$ Transmute")
                                    .arg(cost, svar)
                              : QStringLiteral("AB$ ChangeZone | Cost$ %1 Sac<1/CARDNAME> | SorcerySpeed$ True | "
                                               "Origin$ Library | Destination$ Battlefield | "
                                               "ChangeType$ Creature.cmcEQ%2 | ChangeNum$ 1 | PrecostDesc$ Transfigure")
                                    .arg(cost, svar)));
            } else {
                const bool xAmount = amount == QLatin1String("X");
                bool isInt = false;
                const int number = amount.toInt(&isInt);
                if (!xAmount && (!isInt || number < 1)) {
                    continue;
                }
                if (xAmount) {
                    if (face.svars.contains(keywordSVar(u"ReinforceX"))) {
                        continue;
                    }
                    face.svars.insert(keywordSVar(u"ReinforceX"), QStringLiteral("Count$xPaid"));
                }
                face.abilities.append(ScriptAbility::parse(
                    QStringLiteral("AB$ PutCounter | Cost$ %1 Discard<1/CARDNAME> | ActivationZone$ Hand | "
                                   "ValidTgts$ Creature | TgtPrompt$ Select target creature | CounterType$ P1P1 | "
                                   "CounterNum$ %2 | PrecostDesc$ Reinforce")
                        .arg(cost, xAmount ? keywordSVar(u"ReinforceX") : amount)));
            }
        }
    }
}

// KW-SPECIALIZE (Alchemy): `Specialize:<cost>` is a sorcery-speed ability of the base face: pay the cost, discard a
// card of a specialized face's colour and become the face of the discarded card's colour. Written as the SetState
// it stands for; the face is chosen where it resolves. The cost can only say "a coloured card", which is exact
// when the card has a face for each of the five colours; any other set of faces stays manual.
static void expandSpecialize(CardScript &script, const QString & /*text*/)
{
    if (script.faces.size() > 1 && !script.faces[0].keywords.isEmpty()) {
        QSet<QString> colors;
        for (const CardFace &specialized : std::as_const(script.faces)) {
            if (!specialized.specializeColor.isEmpty()) {
                colors.insert(specialized.specializeColor);
            }
        }
        CardFace &base = script.faces[0];
        const bool allFive = colors.size() == wubrgNames().size() &&
                             std::all_of(wubrgNames().cbegin(), wubrgNames().cend(),
                                         [&](const QString &name) { return colors.contains(name.toUpper()); });
        for (const QString &keyword : std::as_const(base.keywords)) {
            const QStringList parts = keyword.split(QLatin1Char(':'));
            if (parts.value(0) != QLatin1String("Specialize") || parts.size() != 2 || !allFive) {
                continue;
            }
            const QString cost = parts[1].trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$')) ||
                cost.contains(QLatin1Char('<'))) {
                continue;
            }
            base.abilities.append(ScriptAbility::parse(
                QStringLiteral(
                    "AB$ SetState | Cost$ %1 Discard<1/Card.nonColorless;Plains;Island;Swamp;Mountain;"
                    "Forest> | Defined$ Self | Mode$ Specialize | SorcerySpeed$ True | PrecostDesc$ Specialize")
                    .arg(cost)));
            break;
        }
    }
}

// KW-GRAVE-SELF-EXILE (CR 702.97): `Scavenge` is a sorcery-speed ability activated from the graveyard whose cost
// exiles this card. Written as the ability it stands for; the exiled card's printed power is read back through the
// cost-paid record. Embalm (CR 702.128a) is written through graveyardTokenCopyAbility, which t8-553a2 (Eternalize)
// and t8-553b (granted Embalm) reuse; Eternalize (CR 702.129a) goes through the same helper.
static void expandScavenge(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (face.pt.section(QLatin1Char('/'), 0, 0).contains(QLatin1Char('*'))) {
            continue; // CR 604.3: a `*` power is defined in the graveyard too; the paid record can't read it yet
        }
        for (const QString &keyword : std::as_const(face.keywords)) {
            const int colon = keyword.indexOf(QLatin1Char(':'));
            if (colon < 0 || keyword.left(colon) != QLatin1String("Scavenge")) {
                continue;
            }
            const QString cost = keyword.mid(colon + 1).trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$')) ||
                cost.contains(QLatin1Char(':')) || cost.contains(QLatin1Char('<'))) {
                continue;
            }
            if (face.svars.contains(keywordSVar(u"ScavengeX"))) {
                continue; // a second line would read the first one's SVar; leave it for checkKeywords
            }
            face.svars.insert(keywordSVar(u"ScavengeX"), QStringLiteral("Exiled$CardPower"));
            face.abilities.append(ScriptAbility::parse(
                QStringLiteral("AB$ PutCounter | Cost$ %1 ExileFromGrave<1/CARDNAME> | ActivationZone$ Graveyard | "
                               "SorcerySpeed$ True | ValidTgts$ Creature | TgtPrompt$ Select target creature | "
                               "CounterType$ P1P1 | CounterNum$ __kw_ScavengeX | PrecostDesc$ Scavenge")
                    .arg(cost)));
        }
    }
}

static void expandGraveTokenCopy(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            const int colon = keyword.indexOf(QLatin1Char(':'));
            if (colon < 0 || (keyword.left(colon) != QLatin1String("Embalm") &&
                              keyword.left(colon) != QLatin1String("Eternalize"))) {
                continue;
            }
            const QString line = graveyardTokenCopyAbility(keyword.left(colon), keyword.mid(colon + 1).trimmed());
            if (!line.isEmpty()) {
                face.abilities.append(ScriptAbility::parse(line));
            }
            break;
        }
    }
}

// KW-ENCORE (CR 702.141): `K:Encore:<cost>` is "<cost>, exile this card from your graveyard: for each opponent,
// create a token copy that attacks that opponent this turn if able. They gain haste. Sacrifice them at the next
// end step. Activate only as a sorcery." Written as the RepeatEach over opponents it stands for: each pass copies
// the exiled card (the cost-paid record) with Haste and an end-step sacrifice, and `MustAttackPlayer$` binds
// each token to the pass's player (it attacks that player this turn if able).
static void expandEncore(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            const int colon = keyword.indexOf(QLatin1Char(':'));
            if (colon < 0 || keyword.left(colon) != QLatin1String("Encore")) {
                continue;
            }
            const QString cost = keyword.mid(colon + 1).trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$')) ||
                cost.contains(QLatin1Char(':')) || cost.contains(QLatin1Char('<'))) {
                continue;
            }
            if (face.svars.contains(keywordSVar(u"DBEncoreCopy"))) {
                continue; // a second line would share the first one's SVars; leave it for checkKeywords
            }
            QMap<QString, QString> encoreSvars;
            const QString line = graveyardKeywordAbility(QStringLiteral("Encore"), cost, &encoreSvars);
            if (line.isEmpty()) {
                continue;
            }
            for (auto it = encoreSvars.cbegin(); it != encoreSvars.cend(); ++it) {
                face.svars.insert(it.key(), it.value());
            }
            face.abilities.append(ScriptAbility::parse(line));
            break;
        }
    }
}

// KW-NINJUTSU (CR 702.49): `K:Ninjutsu:<cost>` is "<cost>, return an unblocked attacker you control to hand: put
// this card onto the battlefield from your hand tapped and attacking", an activated ability from the hand. Written
// as the ChangeZone it stands for; the Return cost part is paid with the usual cost pick (and only an unblocked
// attacker qualifies), and `Attacking$ True` joins the defender of the attacker returned. Commander ninjutsu
// (`Ninjutsu:<cost>:Commander`, CR 702.49d) adds a second ability, the same move from the command zone.
static void expandNinjutsu(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (!keyword.startsWith(QLatin1String("Ninjutsu:"))) {
                continue;
            }
            QString cost = keyword.mid(9);
            bool commander = false;
            if (const int colon = cost.indexOf(QLatin1Char(':')); colon >= 0) {
                if (cost.mid(colon + 1).trimmed() != QLatin1String("Commander")) {
                    continue; // any other trailer stays manual
                }
                commander = true;
                cost = cost.left(colon);
            }
            for (const QLatin1String zone : {QLatin1String("Hand"), QLatin1String("Command")}) {
                if (zone == QLatin1String("Command") && !commander) {
                    break;
                }
                face.abilities.append(ScriptAbility::parse(
                    QStringLiteral(
                        "AB$ ChangeZone | Cost$ %1 Return<1/Creature.attacking+unblocked/an unblocked attacker you "
                        "control> | Defined$ Self | Origin$ %2 | Destination$ Battlefield | Tapped$ True | "
                        "Attacking$ True | ActivationZone$ %2 | SpellDescription$ Ninjutsu")
                        .arg(cost.trimmed(), QString(zone))));
            }
            break;
        }
    }
}

// KW-CUMULATIVE-UPKEEP (CR 702.24): `K:Cumulative upkeep:<cost>[:<description>]` is "at the beginning of your
// upkeep, put an age counter on this permanent, then sacrifice it unless you pay its upkeep cost for each age
// counter on it". Expanded into an Upkeep trigger: PutCounter AGE, then a Sacrifice of the card gated by
// UnlessCost$ with the synthetic UnlessPerCounter$ AGE (the server multiplies the cost by the age counters, the new
// one included). Non-mana costs fail UnlessSpec's mana-only check and show up as `unless:cost:<cost>`.
static void expandCumulativeUpkeep(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            static const QLatin1String prefix("Cumulative upkeep:");
            if (!keyword.startsWith(prefix)) {
                continue;
            }
            QString cost = keyword.mid(prefix.size());
            if (const int colon = cost.indexOf(QLatin1Char(':')); colon >= 0) {
                cost = cost.left(colon); // the trailing text is Forge's description of a non-mana cost
            }
            cost = cost.trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$'))) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            const QString putSvar = keywordSVar(u"CumUpkeepTrig") + suffix;
            const QString paySvar = keywordSVar(u"CumUpkeepPay") + suffix;
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral(
                    "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                    "Execute$ %1 | TriggerDescription$ Cumulative upkeep (At the beginning of your upkeep, put "
                    "an age counter on this permanent, then sacrifice it unless you pay its upkeep cost for "
                    "each age counter on it.)")
                    .arg(putSvar)));
            face.svars.insert(putSvar,
                              QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ AGE | CounterNum$ 1 | "
                                             "SubAbility$ %1")
                                  .arg(paySvar));
            face.svars.insert(paySvar,
                              QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ You | "
                                             "UnlessPerCounter$ AGE | CumulativeUpkeep$ True")
                                  .arg(cost));
            ++instance;
        }
    }
}

// KW-CUMULATIVE-UPKEEP-GRANT: `S:Mode$ Continuous | AddKeyword$ Cumulative upkeep:<cost>` gives the affected
// permanents the same upkeep trigger. The keyword is taken out of AddKeyword$ and the grantor's face holds the
// trigger and its chain, granted through AddTrigger$ (the host's controller pays, Self is the host).
static void expandCumulativeUpkeepGrant(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (ScriptAbility &line : face.statics) {
            if (line.api != QLatin1String("Continuous")) {
                continue;
            }
            int keywordAt = -1;
            for (int i = 0; i < line.params.size(); ++i) {
                if (line.params[i].first == QLatin1String("AddKeyword")) {
                    keywordAt = i;
                    break;
                }
            }
            if (keywordAt < 0) {
                continue;
            }
            QStringList kept;
            QStringList grants;
            for (const QString &entry : line.params[keywordAt].second.split(QLatin1Char('&'))) {
                static const QLatin1String prefix("Cumulative upkeep:");
                QString cost = entry.trimmed();
                if (!cost.startsWith(prefix)) {
                    kept.append(entry.trimmed());
                    continue;
                }
                cost = cost.mid(prefix.size());
                if (const int colon = cost.indexOf(QLatin1Char(':')); colon >= 0) {
                    cost = cost.left(colon);
                }
                cost = cost.trimmed();
                if (cost.isEmpty() || cost.contains(QLatin1Char('$'))) {
                    kept.append(entry.trimmed());
                    continue;
                }
                const QString suffix = QString::number(instance++);
                const QString trigSvar = keywordSVar(u"CumUpkeepGrantTrig") + suffix;
                const QString putSvar = keywordSVar(u"CumUpkeepGrantPut") + suffix;
                const QString paySvar = keywordSVar(u"CumUpkeepGrantPay") + suffix;
                face.svars.insert(trigSvar,
                                  QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | "
                                                 "TriggerZones$ Battlefield | Execute$ %1 | TriggerDescription$ "
                                                 "Cumulative upkeep (At the beginning of your upkeep, put an age "
                                                 "counter on this permanent, then sacrifice it unless you pay its "
                                                 "upkeep cost for each age counter on it.)")
                                      .arg(putSvar));
                face.svars.insert(putSvar,
                                  QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ AGE | CounterNum$ 1 | "
                                                 "SubAbility$ %1")
                                      .arg(paySvar));
                face.svars.insert(paySvar,
                                  QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ You | "
                                                 "UnlessPerCounter$ AGE | CumulativeUpkeep$ True")
                                      .arg(cost));
                grants.append(trigSvar);
            }
            if (grants.isEmpty()) {
                continue;
            }
            if (kept.isEmpty()) {
                line.params.removeAt(keywordAt);
            } else {
                line.params[keywordAt].second = kept.join(QStringLiteral(" & "));
            }
            bool merged = false;
            for (auto &pair : line.params) {
                if (pair.first == QLatin1String("AddTrigger")) {
                    pair.second += QLatin1Char(',') + grants.join(QLatin1Char(','));
                    merged = true;
                    break;
                }
            }
            if (!merged) {
                line.params.append({QStringLiteral("AddTrigger"), grants.join(QLatin1Char(','))});
            }
        }
    }
}

// KW-ECHO (CR 702.30): `K:Echo:<cost>[:<description>]` is "at the beginning of your upkeep, if this permanent came
// under your control since your last upkeep, sacrifice it unless you pay its echo cost". The cost is the Echo
// cost, never the mana cost. Only the cost shapes UnlessSpec reads are kept (so Echo:X stays manual).
static void expandEcho(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            static const QLatin1String prefix("Echo:");
            if (!keyword.startsWith(prefix)) {
                continue;
            }
            QString cost = keyword.mid(prefix.size());
            if (const int colon = cost.indexOf(QLatin1Char(':')); colon >= 0) {
                cost = cost.left(colon); // the trailing text is Forge's description of a non-mana cost
            }
            cost = cost.trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$'))) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            const QString paySvar = keywordSVar(u"EchoPay") + suffix;
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                               "IsPresent$ Card.Self+cameUnderControlSinceLastUpkeep | Execute$ %1 | "
                               "TriggerDescription$ Echo (At the beginning of your upkeep, if this permanent came "
                               "under your control since the beginning of your last upkeep, sacrifice it unless you "
                               "pay its echo cost.)")
                    .arg(paySvar)));
            face.svars.insert(paySvar, QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | "
                                                      "UnlessPayer$ You")
                                           .arg(cost));
            ++instance;
        }
    }
}

// KW-VANISHING (CR 702.62) / KW-FADING (CR 702.31): `K:Vanishing:N` is "enters with N time counters", "at the
// beginning of your upkeep remove a time counter" and "when the last time counter is removed, sacrifice it";
// `K:Fading:N` is the same with fade counters, except that the upkeep checks first and sacrifices when there is
// none left to remove. The counters are the `etbCounter` keyword the server already applies as the permanent
// enters; a bare `K:Vanishing` (Tidewalker) has its own and only needs the triggers. The sacrifice is a
// CounterRemoved trigger for Vanishing (any removal of the last counter counts) and, for Fading, one upkeep
// trigger whose Branch is decided once when it resolves: a fade counter is removed if there is one, else the
// permanent is sacrificed.
static void expandVanishingFading(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        QStringList etbKeywords;
        bool vanishing = false;
        bool fading = false;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            const QString family = parts.value(0).trimmed();
            if (family != QLatin1String("Vanishing") && family != QLatin1String("Fading")) {
                continue;
            }
            bool isInt = false;
            const int amount = parts.size() == 2 ? parts.value(1).trimmed().toInt(&isInt) : 0;
            const int counters = isInt && amount >= 1 ? amount : 0; // bare: the card's own etbCounter says how many
            if (family == QLatin1String("Vanishing") && !vanishing) {
                vanishing = true;
                if (counters > 0) {
                    etbKeywords.append(QStringLiteral("etbCounter:TIME:%1").arg(counters));
                }
                face.triggers.append(ScriptAbility::parse(
                    QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                   "Execute$ __kw_VanishingRemove")));
                face.svars.insert(
                    keywordSVar(u"VanishingRemove"),
                    QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1"));
                face.triggers.append(ScriptAbility::parse(
                    QStringLiteral("Mode$ CounterRemoved | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                                   "CounterType$ TIME | NewCounterAmount$ 0 | Execute$ __kw_VanishingSac")));
                face.svars.insert(keywordSVar(u"VanishingSac"), QStringLiteral("DB$ Sacrifice"));
            } else if (family == QLatin1String("Fading") && !fading) {
                fading = true;
                if (counters > 0) {
                    etbKeywords.append(QStringLiteral("etbCounter:FADE:%1").arg(counters));
                }
                face.triggers.append(ScriptAbility::parse(
                    QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                   "Execute$ __kw_FadingUpkeep")));
                face.svars.insert(
                    keywordSVar(u"FadingUpkeep"),
                    QStringLiteral("DB$ Branch | BranchConditionSVar$ __kw_FadingLeft | "
                                   "BranchConditionSVarCompare$ GE1 | TrueSubAbility$ __kw_FadingRemove | "
                                   "FalseSubAbility$ __kw_FadingSac"));
                face.svars.insert(keywordSVar(u"FadingLeft"), QStringLiteral("Count$CardCounters.FADE"));
                face.svars.insert(
                    keywordSVar(u"FadingRemove"),
                    QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ FADE | CounterNum$ 1"));
                face.svars.insert(keywordSVar(u"FadingSac"), QStringLiteral("DB$ Sacrifice"));
            }
        }
        for (const QString &keyword : std::as_const(etbKeywords)) {
            face.keywords.append(keyword);
        }
    }
}

// KW-PERSIST (CR 702.79) / KW-UNDYING (CR 702.92): a creature with no -1/-1 (persist) or +1/+1 (undying) counter
// that dies returns to the battlefield with one counter of that kind. Written as the dies trigger and the
// ChangeZone that brings the last-known copy back, so a second death (the counter is there now) does not trigger.
static void expandPersistUndying(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString text = keyword.trimmed();
            const bool persist = text == QLatin1String("Persist");
            if (!persist && text != QLatin1String("Undying")) {
                continue;
            }
            const QString counter = persist ? QStringLiteral("M1M1") : QStringLiteral("P1P1");
            const QString svar = (persist ? keywordSVar(u"PersistReturn") : keywordSVar(u"UndyingReturn")) +
                                 (instance == 0 ? QString() : QString::number(instance));
            ++instance;
            if (face.svars.contains(svar)) {
                continue;
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                               "ValidCard$ Card.Self+counters_EQ0_%1 | TriggerZones$ Battlefield | Execute$ %2")
                    .arg(counter, svar)));
            face.svars.insert(svar, QStringLiteral("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ "
                                                   "Graveyard | Destination$ Battlefield | WithCountersType$ %1")
                                        .arg(counter));
        }
    }
}

// KW-AFTERLIFE (CR 702.99): `K:Afterlife:<N>` is "when this permanent dies, create N 1/1 white and black Spirit
// creature tokens with flying".
static void expandAfterlife(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString text = keyword.trimmed();
            if (!text.startsWith(QLatin1String("Afterlife:"))) {
                continue;
            }
            bool isInt = false;
            const int amount = text.mid(10).trimmed().toInt(&isInt); // after "Afterlife:"
            if (!isInt || amount < 1) {
                continue;
            }
            const QString svar =
                keywordSVar(u"AfterlifeTokens") + (instance == 0 ? QString() : QString::number(instance));
            ++instance;
            if (face.svars.contains(svar)) {
                continue;
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                               "ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ %1")
                    .arg(svar)));
            face.svars.insert(svar, QStringLiteral("DB$ Token | TokenAmount$ %1 | TokenScript$ wb_1_1_spirit_flying "
                                                   "| TokenOwner$ You")
                                        .arg(amount));
        }
    }
}

// KW-SPLIT-SECOND (CR 702.61): while the spell is on the stack, players can't cast spells or activate abilities
// that aren't mana abilities. Triggered abilities, mana abilities and special actions stay allowed.
static void expandSplitSecond(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QStringLiteral("Split second"))) {
            continue;
        }
        // Card.Other: the split-second spell itself is being cast or paid for while it sits on the stack.
        face.statics.append(ScriptAbility::parse(
            QStringLiteral("Mode$ CantBeCast | ValidCard$ Card.Other | Caster$ Player | EffectZone$ Stack")));
        // AffectedZone$: every zone an ability can be activated from, not just the battlefield (cycling, graveyard...).
        face.statics.append(ScriptAbility::parse(
            QStringLiteral("Mode$ CantBeActivated | ValidCard$ Card | ValidSA$ Activated.!ManaAbility | "
                           "Activator$ Player | AffectedZone$ Battlefield,Hand,Graveyard,Exile | EffectZone$ Stack")));
    }
}

// KW-SOULSHIFT (CR 702.95): `K:Soulshift:<N>` is "when this permanent dies, you may return target Spirit card
// with mana value N or less from your graveyard to your hand".
static void expandSoulshift(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString text = keyword.trimmed();
            if (!text.startsWith(QLatin1String("Soulshift:"))) {
                continue;
            }
            bool isInt = false;
            const int amount = text.mid(10).trimmed().toInt(&isInt);
            if (!isInt || amount < 1) {
                continue;
            }
            const QString svar =
                keywordSVar(u"SoulshiftReturn") + (instance == 0 ? QString() : QString::number(instance));
            ++instance;
            if (face.svars.contains(svar)) {
                continue;
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                               "ValidCard$ Card.Self | OptionalDecider$ You | Execute$ %1")
                    .arg(svar)));
            face.svars.insert(svar,
                              QStringLiteral("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ "
                                             "Spirit.YouOwn+cmcLE%1 | TgtPrompt$ Select target Spirit card with mana "
                                             "value %1 or less")
                                  .arg(amount));
        }
    }
}

// KW-RECOVER (CR 702.84): `K:Recover:<cost>` is "when a creature is put into your graveyard from the
// battlefield, you may pay <cost>. If you do, return this card from your graveyard to your hand. Otherwise, exile
// this card." The trailing text after a second colon is Forge's description, as for Cumulative upkeep. Only a
// cost UnlessSpec can ask for is expanded (Garza's Assassin's half-your-life cost stays manual).
static void expandRecover(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            QString cost = keyword.trimmed();
            if (!cost.startsWith(QLatin1String("Recover:"))) {
                continue;
            }
            cost = cost.mid(8);
            if (const int colon = cost.indexOf(QLatin1Char(':')); colon >= 0) {
                cost = cost.left(colon);
            }
            cost = cost.trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$'))) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            const QString svar = keywordSVar(u"RecoverReturn") + suffix;
            ++instance;
            if (face.svars.contains(svar)) {
                continue;
            }
            const ScriptAbility link = ScriptAbility::parse(
                QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Hand | "
                               "UnlessCost$ %1 | UnlessPayer$ You | UnlessSwitched$ True | UnlessResolveSubs$ "
                               "WhenNotPaid | SubAbility$ %2")
                    .arg(cost, keywordSVar(u"RecoverExile") + suffix));
            // The cost is judged as an opponent's payment; inside the pass the payer is the iteration's player.
            const ScriptAbility probe = ScriptAbility::parse(
                QStringLiteral("DB$ CopyPermanent | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ Player.Opponent | "
                               "UnlessSwitched$ True")
                    .arg(cost));
            if (!UnlessSpec::parse(probe, &face.svars).isSupported()) {
                continue;
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                               "ValidCard$ Creature.YouOwn | TriggerZones$ Graveyard | Execute$ %1")
                    .arg(svar)));
            face.svars.insert(svar, abilityText(link));
            face.svars.insert(
                keywordSVar(u"RecoverExile") + suffix,
                QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Exile"));
        }
    }
}

// KW-STORM (CR 702.40a): `K:Storm` is "when you cast this spell, copy it for each other spell cast before it this
// turn", by any player. A SpellCast trigger the spell has while on the stack (the same shape SPELLCAST-SELF
// offers). The count is taken when the spell is cast (TriggerCount$CurrentStormCount), so spells cast in response
// to the trigger don't add copies.
static void expandStorm(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QLatin1String("Storm")) || face.svars.contains(keywordSVar(u"StormCopy"))) {
            continue;
        }
        face.svars.insert(
            keywordSVar(u"StormCopy"),
            QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ __kw_StormCount | "
                           "MayChooseTarget$ True"));
        face.svars.insert(keywordSVar(u"StormCount"), QStringLiteral("TriggerCount$CurrentStormCount"));
        face.triggers.append(
            ScriptAbility::parse(QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ __kw_StormCopy | "
                                                "TriggerDescription$ Storm")));
    }
}

// REPLICATE (CR 702.56a): `K:Replicate:<cost>` is an optional additional cost paid any number of times, and "when
// you cast this spell, if a replicate cost was paid for it, copy it for each time its replicate cost was paid",
// the copies' targets chosen anew. The count is the number the payer announced, read from the cast spell as the
// trigger resolves (`TriggeredCard$TimesReplicated`), and kept apart from the kick count.
static void expandReplicate(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (face.svars.contains(keywordSVar(u"ReplicateCopy"))) {
            continue;
        }
        const bool replicate = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &line) {
            return line.trimmed().startsWith(QLatin1String("Replicate:"));
        });
        if (!replicate) {
            continue;
        }
        face.svars.insert(
            keywordSVar(u"ReplicateCopy"),
            QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ __kw_ReplicateCount | "
                           "MayChooseTarget$ True"));
        face.svars.insert(keywordSVar(u"ReplicateCount"), QStringLiteral("TriggeredCard$TimesReplicated"));
        face.triggers.append(ScriptAbility::parse(
            QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ __kw_ReplicateCopy | "
                           "TriggerDescription$ Replicate")));
    }
}

// CASUALTY (CR 702.153) N: "as you cast this spell, you may sacrifice a creature with power N or greater. When
// you do, copy this spell." The optional sacrifice is the cast's additional-cost question (ExtraCostChoice, kept
// as the spell's bargained answer); the copy trigger reads whether it was paid, the copy's targets chosen anew.
static void expandCasualty(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (face.svars.contains(keywordSVar(u"CasualtyCopy"))) {
            continue;
        }
        const bool casualty = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &line) {
            // Only `Casualty:N` (a whole number): ExtraCostChoice refuses any other shape, so no copy trigger either.
            const QStringList fields = line.split(QLatin1Char(':'));
            bool numeric = false;
            return fields.size() == 2 && fields.first().trimmed() == QLatin1String("Casualty") &&
                   fields.at(1).trimmed().toInt(&numeric) > 0 && numeric;
        });
        if (!casualty) {
            continue;
        }
        face.svars.insert(
            keywordSVar(u"CasualtyCopy"),
            QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ __kw_CasualtyCount | "
                           "MayChooseTarget$ True"));
        face.svars.insert(keywordSVar(u"CasualtyCount"), QStringLiteral("TriggeredCard$Casualty"));
        face.triggers.append(
            ScriptAbility::parse(QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ __kw_CasualtyCopy | "
                                                "TriggerDescription$ Casualty")));
    }
}

// CONSPIRE (CR 702.78): "as you cast this spell, you may tap two untapped creatures you control that share a color
// with it. When you do, copy this spell." The optional tap is the cast's additional-cost question
// (ExtraCostChoice); the copy trigger reads whether it was paid, the copy's targets chosen anew.
static void expandConspire(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (face.svars.contains(keywordSVar(u"ConspireCopy"))) {
            continue;
        }
        const bool conspire = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &line) {
            return line.trimmed() == QLatin1String("Conspire");
        });
        if (!conspire) {
            continue;
        }
        face.svars.insert(
            keywordSVar(u"ConspireCopy"),
            QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ __kw_ConspireCount | "
                           "MayChooseTarget$ True"));
        face.svars.insert(keywordSVar(u"ConspireCount"), QStringLiteral("TriggeredCard$Casualty"));
        face.triggers.append(
            ScriptAbility::parse(QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ __kw_ConspireCopy | "
                                                "TriggerDescription$ Conspire")));
    }
}

// DEMONSTRATE (CR 702.144a): "when you cast this spell, you may copy it. If you do, choose an opponent to also
// copy it. Copies created this way may have new targets." The optional first copy is remembered; only when it was
// made does the caster pick an opponent (asked only with several), who then makes and aims the second copy.
static void expandDemonstrate(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (face.svars.contains(keywordSVar(u"DemonstrateCopy"))) {
            continue;
        }
        const bool demonstrate = std::any_of(face.keywords.cbegin(), face.keywords.cend(), [](const QString &line) {
            return line.trimmed() == QLatin1String("Demonstrate");
        });
        if (!demonstrate) {
            continue;
        }
        face.svars.insert(keywordSVar(u"DemonstrateCopy"),
                          QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Optional$ True | "
                                         "MayChooseTarget$ True | RememberCopies$ True | "
                                         "SubAbility$ __kw_DemonstrateChoose"));
        face.svars.insert(keywordSVar(u"DemonstrateChoose"),
                          QStringLiteral("DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | "
                                         "ConditionDefined$ Remembered | ConditionPresent$ Card | "
                                         "SubAbility$ __kw_DemonstrateOpponentCopy"));
        face.svars.insert(keywordSVar(u"DemonstrateOpponentCopy"),
                          QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | "
                                         "Controller$ ChosenPlayer | MayChooseTarget$ True | "
                                         "ConditionDefined$ Remembered | ConditionPresent$ Card | "
                                         "SubAbility$ __kw_DemonstrateCleanup"));
        face.svars.insert(keywordSVar(u"DemonstrateCleanup"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True"));
        face.triggers.append(ScriptAbility::parse(
            QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ __kw_DemonstrateCopy | "
                           "TriggerDescription$ Demonstrate")));
    }
}

// SQUAD (CR 702.157) and OFFSPRING (CR 702.175): the optional additional cost is paid with the cast (CostPayer
// records the count as timesCostRepeated, never as a kick; it stays on the permanent), and "when this creature
// enters, if its squad/offspring cost was paid, create a token that's a copy of it" (Offspring: one copy with base
// 1/1). The trigger needs a recorded payment: a token copy or a blinked object has none, so it never fires again.
static void expandSquadOffspring(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString line = keyword.trimmed();
            const bool squad = line.startsWith(QLatin1String("Squad:"));
            if (!squad && !line.startsWith(QLatin1String("Offspring:"))) {
                continue;
            }
            const QString copy = squad ? keywordSVar(u"SquadCopy") : keywordSVar(u"OffspringCopy");
            if (face.svars.contains(copy)) {
                break;
            }
            if (squad) {
                face.svars.insert(copy,
                                  QStringLiteral("DB$ CopyPermanent | Defined$ Self | NumCopies$ __kw_SquadCount"));
                face.svars.insert(keywordSVar(u"SquadCount"), QStringLiteral("Count$TimesCostRepeated"));
            } else {
                face.svars.insert(copy, QStringLiteral("DB$ CopyPermanent | Defined$ Self | NumCopies$ 1 | "
                                                       "SetPower$ 1 | SetToughness$ 1"));
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                               "Card.Self+extraCostRepeated | Execute$ %1 | TriggerDescription$ %2")
                    .arg(copy, squad ? QStringLiteral("Squad") : QStringLiteral("Offspring"))));
            break;
        }
    }
}

// REFLECT: "as this enters, each opponent may pay the cost; when they do, they create a token copy of it that lacks
// this ability". Read as an enter trigger whose copy is made only when an opponent pays (UnlessSwitched), the token
// losing Reflect. A token never reflects again (the copy's own enter would otherwise ask again).
static void expandReflect(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (face.svars.contains(keywordSVar(u"ReflectCopy"))) {
            continue;
        }
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString line = keyword.trimmed();
            if (!line.startsWith(QLatin1String("Reflect:"))) {
                continue;
            }
            const QString cost = line.mid(8).trimmed();
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$'))) {
                break;
            }
            const ScriptAbility link = ScriptAbility::parse(
                QStringLiteral("DB$ CopyPermanent | Defined$ Self | NumCopies$ 1 | RemoveKeywords$ Reflect | "
                               "Controller$ Player.IsRemembered | UnlessCost$ %1 | "
                               "UnlessPayer$ Player.IsRemembered | UnlessSwitched$ True")
                    .arg(cost));
            // The cost is judged as an opponent's payment; inside the pass the payer is the iteration's player.
            const ScriptAbility probe = ScriptAbility::parse(
                QStringLiteral("DB$ CopyPermanent | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ Player.Opponent | "
                               "UnlessSwitched$ True")
                    .arg(cost));
            if (!UnlessSpec::parse(probe, &face.svars).isSupported()) {
                break;
            }
            // Each opponent in turn is asked and the copy is theirs: one RepeatEach pass per opponent.
            face.svars.insert(keywordSVar(u"ReflectCopyOne"), abilityText(link));
            face.svars.insert(keywordSVar(u"ReflectCopy"),
                              QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player.Opponent | "
                                             "RepeatSubAbility$ __kw_ReflectCopyOne"));
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                               "Card.Self+nonToken | Execute$ __kw_ReflectCopy | TriggerDescription$ Reflect")));
            break;
        }
    }
}

// KW-GRAVESTORM (CR 702.69a): `K:Gravestorm` is "when you cast this spell, copy it for each permanent put into a
// graveyard from the battlefield this turn". Storm's SpellCast trigger with the count read from this turn's moves
// (read when the trigger resolves, so a permanent that dies in response to the trigger adds a copy too).
static void expandGravestorm(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QLatin1String("Gravestorm")) ||
            face.svars.contains(keywordSVar(u"GravestormCopy"))) {
            continue;
        }
        face.svars.insert(
            keywordSVar(u"GravestormCopy"),
            QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ __kw_GravestormCount | "
                           "MayChooseTarget$ True"));
        face.svars.insert(keywordSVar(u"GravestormCount"),
                          QStringLiteral("Count$ThisTurnEntered_Graveyard_from_Battlefield_Permanent"));
        face.triggers.append(ScriptAbility::parse(
            QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ __kw_GravestormCopy | "
                           "TriggerDescription$ Gravestorm")));
    }
}

// KW-CLASS: each Class face's levels become a gated level-up ability and gated triggers and statics (class_spec.h).
static void expandClass(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        ClassSpec::synthesize(face);
    }
}

// KW-PROWESS: each plain `K:Prowess` line is the triggered ability it stands for (CR 702.108), written the way
// Forge scripts it: a noncreature spell cast by this card's controller pumps the card +1/+1 until end of turn.
// Several instances are separate triggers, each with its own SVar. The generic trigger and Pump paths run it.
static void expandProwess(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Prowess")) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"ProwessTrig") : keywordSVar(u"ProwessTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral(
                    "Mode$ SpellCast | ValidCard$ Card.nonCreature | ValidActivatingPlayer$ You | "
                    "TriggerZones$ Battlefield | Execute$ %1 | TriggerDescription$ Prowess (Whenever you cast "
                    "a noncreature spell, this creature gets +1/+1 until end of turn.)")
                    .arg(svar)));
            face.svars.insert(svar, QStringLiteral("DB$ Pump | Defined$ Self | NumAtt$ +1 | NumDef$ +1"));
            ++instance;
        }
    }
}

// KW-COMBAT-SENTENCE: a printed combat sentence the hidden-keyword reader knows
// (CombatRestriction::fromHiddenKeyword) is the `Mode$ Continuous | AddHiddenKeyword$` static it stands for.
// KW-DECAYED (CR 702.147): Decayed is "can't block" plus an Attacks trigger that sets up an end-of-combat sacrifice
// of itself; each instance has its own SVars, and a second sacrifice of a card that is already gone is a no-op.
static void expandCombatSentence(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        static const QSet<QString> sentences = {
            QStringLiteral("CARDNAME can't attack or block."),
            QStringLiteral("CARDNAME must be blocked if able."),
            QStringLiteral("All creatures able to block CARDNAME do so."),
            QStringLiteral("CARDNAME must be blocked by two or more creatures if able."),
            QStringLiteral("CARDNAME must be blocked by exactly one creature if able."),
            QStringLiteral("CARDNAME can only attack alone.")};
        int decayed = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString text = keyword.trimmed();
            if (sentences.contains(text) || CombatRestriction::isCompanionOrFilteredKeyword(text)) {
                face.statics.append(ScriptAbility::parse(
                    QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddHiddenKeyword$ %1").arg(text)));
            } else if (text == QLatin1String("Decayed")) {
                const QString trig = keywordSVar(u"DecayedDelTrig%1").arg(decayed);
                const QString sac = keywordSVar(u"DecayedSac%1").arg(decayed);
                face.statics.append(ScriptAbility::parse(QStringLiteral(
                    "Mode$ Continuous | Affected$ Card.Self | AddHiddenKeyword$ CARDNAME can't block.")));
                face.triggers.append(ScriptAbility::parse(
                    QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | Execute$ %1 | TriggerDescription$ Decayed "
                                   "(This creature can't block. When it attacks, sacrifice it at end of combat.)")
                        .arg(trig)));
                face.svars.insert(trig, QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | "
                                                       "RememberObjects$ Self | Execute$ %1")
                                            .arg(sac));
                // The delayed trigger has no source permanent: it finds the creature by what it remembered (that object
                // only, so a blinked Decayed creature is a new object and stays), and its controller sacrifices it.
                face.svars.insert(sac, QStringLiteral("DB$ SacrificeAll | Defined$ Remembered | Controller$ You"));
                ++decayed;
            }
        }
    }
}

// KW-BLOODTHIRST / KW-SUNBURST / KW-RAVENOUS (CR 702.54 / 702.44 / 702.156): enters-with-counters keywords written
// as the `etbCounter` line the server already applies as the permanent enters, with its own SVars. Each is written
// only when its whole shape parses and none of its SVar names is already taken by the face (otherwise the keyword
// stays manual). The lines are collected first and appended after the loop over the keywords.
static void expandCounterEntry(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        QStringList added;
        QList<ScriptAbility> addedTriggers;
        QMap<QString, QString> addedSvars;
        bool bloodthirst = false;
        bool sunburst = false;
        bool ravenous = false;
        bool modular = false;
        bool graft = false;
        auto free = [&face](const char16_t *name) { return !face.svars.contains(keywordSVar(name)); };
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            const QString family = parts.value(0).trimmed();
            if (family == QLatin1String("Bloodthirst") && !bloodthirst && parts.size() == 2 &&
                free(u"BloodthirstDmg")) {
                const QString amount = parts.value(1).trimmed();
                bool isInt = false;
                const int n = amount.toInt(&isInt);
                if (amount == QLatin1String("X")) {
                    // Never the face's own X (Indoraptor's X is its power): the damage SVar is the count.
                    added.append(QStringLiteral("etbCounter:P1P1:__kw_BloodthirstDmg:Bloodthirst X"));
                } else if (isInt && n >= 1) {
                    added.append(QStringLiteral("etbCounter:P1P1:%1:CheckSVar$ __kw_BloodthirstDmg | SVarCompare$ GE1:"
                                                "Bloodthirst %1")
                                     .arg(n));
                } else {
                    continue;
                }
                bloodthirst = true;
                addedSvars.insert(keywordSVar(u"BloodthirstDmg"),
                                  QStringLiteral("PlayerCountPropertyYou$DamageToOppsThisTurn"));
            } else if (family == QLatin1String("Sunburst") && !sunburst && parts.size() == 1 &&
                       free(u"SunburstCount")) {
                sunburst = true;
                const bool creature = face.types.contains(QLatin1String("Creature"));
                added.append(
                    QStringLiteral(
                        "etbCounter:%1:__kw_SunburstCount:Sunburst - enters with a counter for each color spent")
                        .arg(creature ? QLatin1String("P1P1") : QLatin1String("CHARGE")));
                addedSvars.insert(keywordSVar(u"SunburstCount"), QStringLiteral("Count$Converge"));
            } else if (family == QLatin1String("Ravenous") && !ravenous && parts.size() == 1 && free(u"RavenousDraw") &&
                       face.svars.value(QStringLiteral("X")) == QLatin1String("Count$xPaid")) {
                ravenous = true;
                added.append(QStringLiteral("etbCounter:P1P1:X:Ravenous - enters with X +1/+1 counters"));
                addedTriggers.append(ScriptAbility::parse(QStringLiteral(
                    "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "CheckSVar$ X | SVarCompare$ GE5 | Execute$ __kw_RavenousDraw | TriggerDescription$ "
                    "Ravenous (When this creature enters, if X is 5 or more, draw a card.)")));
                addedSvars.insert(keywordSVar(u"RavenousDraw"),
                                  QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1"));
            } else if (family == QLatin1String("Modular") && !modular && parts.size() == 2 && free(u"ModularPut") &&
                       free(u"ModularCount")) {
                // KW-MODULAR (CR 702.43): enters with N counters; when it dies, its counters may move onto a target
                // artifact creature. The count is the dying card's counters as last known (TriggeredCard).
                const QString amount = parts.value(1).trimmed();
                bool isInt = false;
                const int n = amount.toInt(&isInt);
                const bool bySunburst = amount == QLatin1String("Sunburst");
                if (!bySunburst && !(isInt && n >= 1)) {
                    continue;
                }
                if (bySunburst && (sunburst || !free(u"SunburstCount"))) {
                    continue;
                }
                modular = true;
                if (bySunburst) {
                    sunburst = true;
                    added.append(
                        QStringLiteral("etbCounter:P1P1:__kw_SunburstCount:Modular - enters with a counter for "
                                       "each color spent"));
                    addedSvars.insert(keywordSVar(u"SunburstCount"), QStringLiteral("Count$Converge"));
                } else {
                    added.append(QStringLiteral("etbCounter:P1P1:%1:Modular %1").arg(n));
                }
                addedTriggers.append(ScriptAbility::parse(QStringLiteral(
                    "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "OptionalDecider$ You | Execute$ __kw_ModularPut | TriggerDescription$ Modular (When this creature "
                    "dies, you may put its +1/+1 counters on target artifact creature.)")));
                addedSvars.insert(keywordSVar(u"ModularPut"),
                                  QStringLiteral("DB$ PutCounter | ValidTgts$ Artifact.Creature | CounterType$ P1P1 | "
                                                 "CounterNum$ __kw_ModularCount"));
                addedSvars.insert(keywordSVar(u"ModularCount"), QStringLiteral("TriggeredCard$CardCounters.P1P1"));
            } else if (family == QLatin1String("Graft") && !graft && parts.size() == 2 && free(u"GraftMove")) {
                // KW-GRAFT (CR 702.58): enters with N counters; whenever another creature enters, a counter may move
                // from this permanent onto it (any controller's creature).
                bool isInt = false;
                const int n = parts.value(1).trimmed().toInt(&isInt);
                if (!isInt || n < 1) {
                    continue;
                }
                graft = true;
                added.append(QStringLiteral("etbCounter:P1P1:%1:Graft %1").arg(n));
                addedTriggers.append(ScriptAbility::parse(QStringLiteral(
                    "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
                    "TriggerZones$ Battlefield | OptionalDecider$ You | IsPresent$ Card.Self+counters_GE1_P1P1 | "
                    "Execute$ __kw_GraftMove | TriggerDescription$ Graft (Whenever another creature enters, you may "
                    "move "
                    "a +1/+1 counter from this permanent onto it.)")));
                addedSvars.insert(keywordSVar(u"GraftMove"),
                                  QStringLiteral("DB$ MoveCounter | Source$ Self | Defined$ TriggeredCard | "
                                                 "CounterType$ P1P1 | CounterNum$ 1"));
            }
        }
        for (const QString &line : std::as_const(added)) {
            face.keywords.append(line);
        }
        for (const ScriptAbility &trigger : std::as_const(addedTriggers)) {
            face.triggers.append(trigger);
        }
        for (auto it = addedSvars.cbegin(); it != addedSvars.cend(); ++it) {
            face.svars.insert(it.key(), it.value());
        }
    }
}

// KW-RIOT (CR 702.136): "this creature enters with your choice of a +1/+1 counter or haste", written the way Forge
// scripts it: an enters replacement asking a GenericChoice whose branches put the counter or grant haste. Written
// for a face with exactly one plain `Riot` line, and only while the face has none of the SVar names (otherwise
// manual).
static void expandRiot(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        auto free = [&face](const char16_t *name) { return !face.svars.contains(keywordSVar(name)); };
        // Several Riot lines (CR 702.136b) are not expanded; they stay manual.
        const bool plain = std::count_if(face.keywords.cbegin(), face.keywords.cend(),
                                         [](const QString &k) { return k.trimmed() == QLatin1String("Riot"); }) == 1;
        if (!plain || !free(u"RiotChoice") || !free(u"RiotCounter") || !free(u"RiotHaste")) {
            continue;
        }
        face.replacements.append(ScriptAbility::parse(QStringLiteral(
            "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ __kw_RiotChoice | "
            "Description$ Riot (This creature enters with your choice of a +1/+1 counter or haste.)")));
        face.svars.insert(
            keywordSVar(u"RiotChoice"),
            QStringLiteral("DB$ GenericChoice | Defined$ You | Choices$ __kw_RiotCounter,__kw_RiotHaste"));
        face.svars.insert(keywordSVar(u"RiotCounter"),
                          QStringLiteral("DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ P1P1 | "
                                         "CounterNum$ 1 | SpellDescription$ +1/+1 counter"));
        face.svars.insert(keywordSVar(u"RiotHaste"),
                          QStringLiteral("DB$ Animate | Defined$ Self | Keywords$ Haste | Duration$ Permanent | "
                                         "SpellDescription$ Haste"));
    }
}

// KW-UNLEASH (CR 702.98): "you may have this creature enter with a +1/+1 counter on it. It can't block as long as
// it has a +1/+1 counter on it." An enters replacement asking a choice between the counter and nothing, plus a
// static that reads the creature's current counters (so a counter put on it later stops its blocking too). Written
// for a face with exactly one plain `Unleash` line, and only while the face has none of the SVar names (otherwise
// manual).
static void expandUnleash(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        auto free = [&face](const char16_t *name) { return !face.svars.contains(keywordSVar(name)); };
        const bool plain = std::count_if(face.keywords.cbegin(), face.keywords.cend(),
                                         [](const QString &k) { return k.trimmed() == QLatin1String("Unleash"); }) == 1;
        if (!plain || !free(u"UnleashChoice") || !free(u"UnleashCounter") || !free(u"UnleashNone")) {
            continue;
        }
        face.replacements.append(ScriptAbility::parse(QStringLiteral(
            "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ __kw_UnleashChoice | "
            "Description$ Unleash (You may have this creature enter with a +1/+1 counter on it.)")));
        face.statics.append(ScriptAbility::parse(
            QStringLiteral("Mode$ CantBlock | ValidCard$ Card.Self+counters_GE1_P1P1 | Description$ Unleash (This "
                           "creature can't block as long as it has a +1/+1 counter on it.)")));
        face.svars.insert(
            keywordSVar(u"UnleashChoice"),
            QStringLiteral("DB$ GenericChoice | Defined$ You | Choices$ __kw_UnleashCounter,__kw_UnleashNone"));
        face.svars.insert(keywordSVar(u"UnleashCounter"),
                          QStringLiteral("DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ P1P1 | "
                                         "CounterNum$ 1 | SpellDescription$ +1/+1 counter"));
        face.svars.insert(keywordSVar(u"UnleashNone"),
                          QStringLiteral("DB$ Pump | Defined$ Self | SpellDescription$ No counter"));
    }
}

// KW-TRIBUTE (CR 702.104): "as this creature enters, an opponent of your choice may put N +1/+1 counters on it",
// and "when it enters, if tribute wasn't paid, <TrigNotTribute>". Written the way Forge scripts it: an enters
// replacement asking an opponent a GenericChoice (the counters, or nothing) plus the enters trigger gated on the
// `tributeDeclined` property the "no counters" branch sets. Written for a face with exactly one `Tribute:N` line (N
// a number) and a `TrigNotTribute` SVar, and only while the face has none of the other SVar names (otherwise
// manual).
static void expandTribute(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        auto free = [&face](const char16_t *name) { return !face.svars.contains(keywordSVar(name)); };
        QString amount;
        int lines = 0;
        for (const QString &k : std::as_const(face.keywords)) {
            if (k.trimmed().startsWith(QLatin1String("Tribute:"))) {
                ++lines;
                amount = k.section(QLatin1Char(':'), 1).trimmed();
            }
        }
        bool numeric = false;
        const int count = amount.toInt(&numeric);
        if (lines != 1 || !numeric || count < 1 || !face.svars.contains(QStringLiteral("TrigNotTribute")) ||
            !free(u"TributeChoice") || !free(u"TributeCounter") || !free(u"TributeNone")) {
            continue;
        }
        face.replacements.append(ScriptAbility::parse(
            QStringLiteral("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ "
                           "__kw_TributeChoice | Description$ Tribute %1 (As this creature enters, an opponent of your "
                           "choice may put %1 +1/+1 counter(s) on it.)")
                .arg(count)));
        face.triggers.append(ScriptAbility::parse(QStringLiteral(
            "Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self+tributeDeclined | Execute$ "
            "TrigNotTribute | TriggerDescription$ When this creature enters, if tribute wasn't paid, ...")));
        face.svars.insert(
            keywordSVar(u"TributeChoice"),
            QStringLiteral("DB$ GenericChoice | Defined$ Opponent | Choices$ __kw_TributeCounter,__kw_TributeNone"));
        face.svars.insert(keywordSVar(u"TributeCounter"),
                          QStringLiteral("DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ P1P1 | "
                                         "CounterNum$ %1 | SpellDescription$ Put %1 +1/+1 counter(s)")
                              .arg(count));
        face.svars.insert(keywordSVar(u"TributeNone"),
                          QStringLiteral("DB$ Pump | Defined$ Self | SpellDescription$ No counters"));
    }
}

// KW-EXALTED: each plain `K:Exalted` line is "whenever a creature you control attacks alone, that
// creature gets +1/+1 until end of turn". Written the way Forge scripts it, so the generic Attacks trigger
// (Alone$) and Pump paths run it. Several instances are separate triggers, each with its own SVar.
static void expandExalted(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Exalted")) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"ExaltedTrig") : keywordSVar(u"ExaltedTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Attacks | ValidCard$ Creature.YouCtrl | Alone$ True | TriggerZones$ "
                               "Battlefield | Execute$ %1 | TriggerDescription$ Exalted (Whenever a creature you "
                               "control attacks alone, that creature gets +1/+1 until end of turn.)")
                    .arg(svar)));
            face.svars.insert(svar,
                              QStringLiteral("DB$ Pump | Defined$ TriggeredAttackerLKICopy | NumAtt$ +1 | NumDef$ +1"));
            ++instance;
        }
    }
}

// KW-INGEST (CR 701.13): each plain `K:Ingest` line is the combat-damage trigger it stands for: that player
// exiles the top card of their library. Written the way Forge scripts it, so the generic DamageDone trigger path
// and Dig play it. Several instances are separate triggers, each with its own SVar.
static void expandIngest(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Ingest")) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"IngestTrig") : keywordSVar(u"IngestTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True "
                               "| TriggerZones$ Battlefield | Execute$ %1 | TriggerDescription$ Ingest (Whenever "
                               "this creature deals combat damage to a player, that player exiles the top card of "
                               "their library.)")
                    .arg(svar)));
            face.svars.insert(svar, QStringLiteral("DB$ Dig | Defined$ TriggeredTarget | DigNum$ 1 | ChangeNum$ All "
                                                   "| DestinationZone$ Exile"));
            ++instance;
        }
    }
}

// KW-EXTORT: each plain `K:Extort` line is the spell-cast trigger it stands for: whenever you cast a spell, you may
// pay {W/B}; if you do, each opponent loses 1 life and you gain that much life. The unless link is the payment
// (UnlessSwitched$: the drain only happens when it is paid); the gain reads `Count$AFLifeLost`, the life the drain
// actually took, which the LoseLife link records for the chain. Several instances are separate triggers.
static void expandExtort(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Extort")) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral(
                    "Mode$ SpellCast | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                    "Execute$ __kw_ExtortTrig%1 | TriggerDescription$ Extort (Whenever you cast a spell, you "
                    "may pay {W/B}. If you do, each opponent loses 1 life and you gain that much life.)")
                    .arg(suffix)));
            face.svars.insert(keywordSVar(u"ExtortTrig") + suffix,
                              QStringLiteral("DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1 | UnlessCost$ "
                                             "W/B | UnlessPayer$ You | UnlessSwitched$ True | UnlessResolveSubs$ "
                                             "WhenPaid | SubAbility$ __kw_ExtortGain") +
                                  suffix);
            face.svars.insert(keywordSVar(u"ExtortGain") + suffix,
                              QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ __kw_ExtortLost") + suffix);
            face.svars.insert(keywordSVar(u"ExtortLost") + suffix, QStringLiteral("Count$AFLifeLost"));
            ++instance;
        }
    }
}

// KW-INCREMENT: each plain `K:Increment` line is the spell-cast trigger it stands for: when you cast a spell that
// cost more mana than this creature's power (the threshold capped at its toughness), put a +1/+1 counter on it.
// Written the way Forge scripts it, so the generic SpellCast trigger path, the CheckSVar gate and PutCounter play
// it. Several instances are separate triggers, each with its own SVars.
static void expandIncrement(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Increment")) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ SpellCast | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                               "CheckSVar$ __kw_IncMana%1 | SVarCompare$ GT__kw_IncMin%1 | Execute$ __kw_IncTrig%1 | "
                               "TriggerDescription$ Increment (Whenever you cast a spell, if the amount of mana spent "
                               "to cast it was greater than this creature's power, put a +1/+1 counter on this "
                               "creature.)")
                    .arg(suffix)));
            face.svars.insert(keywordSVar(u"IncMana") + suffix, QStringLiteral("TriggeredCard$CastTotalManaSpent"));
            face.svars.insert(keywordSVar(u"IncTough") + suffix, QStringLiteral("Count$CardToughness"));
            face.svars.insert(keywordSVar(u"IncMin") + suffix,
                              QStringLiteral("Count$CardPower/LimitMax.__kw_IncTough") + suffix);
            face.svars.insert(keywordSVar(u"IncTrig") + suffix,
                              QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1"));
            ++instance;
        }
    }
}

// KW-BUSHIDO: `K:Bushido:<N>` is "whenever this creature blocks or becomes blocked, it gets +N/+N
// until end of turn". Both events share one Pump SVar; AttackerBlocked is offered once per attacker however
// many creatures block it. Only a plain positive N is expanded; an X amount stays a bare keyword (manual).
static void expandBushido(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (parts[0].trimmed() != QLatin1String("Bushido") || !ok || amount < 1) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"BushidoTrig") : keywordSVar(u"BushidoTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Blocks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ %1 | "
                               "TriggerDescription$ Bushido %2 (This creature gets +%2/+%2 for each creature that "
                               "blocks or is blocked by it.)")
                    .arg(svar)
                    .arg(amount)));
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AttackerBlocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                               "Execute$ %1 | TriggerDescription$ Bushido %2")
                    .arg(svar)
                    .arg(amount)));
            face.svars.insert(svar, QStringLiteral("DB$ Pump | Defined$ Self | NumAtt$ +%1 | NumDef$ +%1").arg(amount));
            ++instance;
        }
    }
}

// KW-RAMPAGE: `K:Rampage:<N>` is "whenever this creature becomes blocked, it gets +N/+N for each
// creature blocking it beyond the first". The count reads the blockers named by the offered AttackerBlocked
// event. Only a plain positive N is expanded.
static void expandRampage(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (parts[0].trimmed() != QLatin1String("Rampage") || !ok || amount < 1) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"RampageTrig") : keywordSVar(u"RampageTrig%1").arg(instance);
            const QString countSvar =
                instance == 0 ? keywordSVar(u"RampageX") : keywordSVar(u"RampageX%1").arg(instance);
            const QString extraSvar =
                instance == 0 ? keywordSVar(u"RampageExtra") : keywordSVar(u"RampageExtra%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AttackerBlocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                               "Execute$ %1 | TriggerDescription$ Rampage %2 (Whenever this creature becomes "
                               "blocked, it gets +%2/+%2 until end of turn for each creature blocking it beyond the "
                               "first.)")
                    .arg(svar)
                    .arg(amount)));
            // One pump, given only when a creature beyond the first is blocking as it resolves: with one blocker or
            // none left, the condition fails and the trigger is done without a change. The amount takes two SVars
            // because a count expression reads one operation.
            face.svars.insert(svar, QStringLiteral("DB$ Pump | Defined$ Self | NumAtt$ +%1 | NumDef$ +%1 | "
                                                   "ConditionCheckSVar$ %1 | ConditionSVarCompare$ GE1")
                                        .arg(countSvar));
            face.svars.insert(countSvar, QStringLiteral("SVar$%1/Times.%2").arg(extraSvar).arg(amount));
            face.svars.insert(extraSvar, QStringLiteral("Count$Valid Creature.blockingTriggeredAttacker/Minus.1"));
            ++instance;
        }
    }
}

// KW-HIDEAWAY (CR 702.75a): `K:Hideaway:<N>` is "when this permanent enters, look at the top N cards of your
// library, exile one face down, then put the rest on the bottom in a random order". Written the way Forge scripts
// it, so the generic ChangesZone trigger path and Dig play it. Several instances (Evercoat Ursine has two
// Hideaway:3) are separate triggers, each with its own SVar.
static void expandHideaway(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (parts[0].trimmed() != QLatin1String("Hideaway") || !ok || amount < 1) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                               "Execute$ __kw_HideawayDig%1")
                    .arg(suffix)));
            face.svars.insert(keywordSVar(u"HideawayDig") + suffix,
                              QStringLiteral("DB$ Dig | Defined$ You | DigNum$ %1 | ChangeNum$ 1 | DestinationZone$ "
                                             "Exile | ExileFaceDown$ True | WithMayLook$ True | NoReveal$ True | "
                                             "DestinationZone2$ Library | LibraryPosition2$ -1 | RestRandomOrder$ True")
                                  .arg(amount));
            ++instance;
        }
    }
}

// KW-HAUNT (CR 702.55): `K:Haunt:<SVar>` on a creature is "when this creature enters or the creature it haunts
// dies, <SVar>" plus "when this creature dies, exile it haunting target creature". Written the way Forge scripts
// it: the entry and the haunt-host triggers both run the card's own SVar, and the exile is a ChangeZone carrying
// `Haunting$ True` (the server links the exiled card to the target). A Haunt on a spell stays manual: it needs a
// "put into a graveyard after resolving" trigger, which the script does not write.
static void expandHaunt(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        const bool creature =
            face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("Creature"));
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString line = keyword.trimmed();
            if (!line.startsWith(QLatin1String("Haunt:"))) {
                continue;
            }
            const QString svar = line.mid(6).trimmed();
            if (svar.isEmpty() || !creature || face.svars.value(svar).isEmpty()) {
                continue;
            }
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            const QString exileSvar = keywordSVar(u"HauntExile") + suffix;
            ++instance;
            if (!face.svars.contains(exileSvar)) {
                face.svars.insert(exileSvar,
                                  QStringLiteral("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ "
                                                 "Graveyard | Destination$ Exile | ValidTgts$ Creature | Haunting$ "
                                                 "True"));
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                               "Execute$ %1")
                    .arg(svar)));
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                               "Card.Self | Execute$ %1")
                    .arg(exileSvar)));
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                               "Creature.HauntedBy | TriggerZones$ Exile | Execute$ %1")
                    .arg(svar)));
        }
    }
}

// KW-CIPHER (CR 702.99): a bare `K:Cipher` on an instant or sorcery. After the spell resolves into the graveyard
// its controller may exile it encoded on a creature they control (the Haunt link: the exiled card is linked to the
// creature). While the card sits in exile, whenever the encoded creature deals combat damage to a player, its
// controller may cast a copy of the card without paying its mana cost. The encode is untargeted and optional (no
// ValidTgts$: the controller picks a creature at resolution, or declines); the cast offer goes to the encoded
// creature's controller (OptionalDecider$), which differs from the exiled card's owner if the creature is stolen;
// the Play's Controller$ makes that same controller cast the copy on their own stack.
static void expandCipher(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        const bool spell =
            face.types.contains(QLatin1String("Instant")) || face.types.contains(QLatin1String("Sorcery"));
        if (!spell || !face.keywords.contains(QLatin1String("Cipher")) ||
            face.svars.contains(keywordSVar(u"CipherExile"))) {
            continue;
        }
        face.svars.insert(keywordSVar(u"CipherExile"),
                          QStringLiteral("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                                         "Destination$ Exile | Haunting$ True | Optional$ True"));
        face.svars.insert(keywordSVar(u"CipherCast"),
                          QStringLiteral("DB$ Play | Defined$ Self | CopyCard$ True | WithoutManaCost$ True | "
                                         "Optional$ True | Controller$ TriggeredSourceController"));
        face.triggers.append(ScriptAbility::parse(QStringLiteral(
            "Mode$ ChangesZone | Origin$ Stack | Destination$ Graveyard | ValidCard$ Card.Self | SpellResolved$ True | "
            "TriggerZones$ Graveyard | "
            "Execute$ __kw_CipherExile | TriggerDescription$ Cipher (Then you may exile this spell card encoded on a "
            "creature you control.)")));
        face.triggers.append(ScriptAbility::parse(QStringLiteral(
            "Mode$ DamageDone | ValidSource$ Creature.HauntedBy | ValidTarget$ Player | CombatDamage$ True | "
            "TriggerZones$ Exile | OptionalDecider$ TriggeredSourceController | Execute$ __kw_CipherCast | "
            "TriggerDescription$ Whenever the encoded creature deals "
            "combat damage to a player, its controller may cast a copy of the encoded card without paying its mana "
            "cost.")));
    }
}

// KW-EPIC (CR 702.50): a bare `K:Epic` on an instant or sorcery with one `SP$` line. As the spell resolves its
// controller can't cast spells for the rest of the game (a permanent Effect carrying the CantBeCast static) and the
// Effect's upkeep trigger copies the spell each of their upkeeps (CopySpellAbility of the remembered spell card,
// new targets allowed). A copy is a token and doesn't add the Effect again, so it has no epic ability.
static void expandEpic(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        const bool spell =
            face.types.contains(QLatin1String("Instant")) || face.types.contains(QLatin1String("Sorcery"));
        if (!spell || !face.keywords.contains(QLatin1String("Epic")) ||
            face.svars.contains(keywordSVar(u"EpicEffect"))) {
            continue;
        }
        int spellIndex = -1;
        int spells = 0;
        for (int i = 0; i < face.abilities.size(); ++i) {
            if (face.abilities[i].kind == QLatin1String("SP")) {
                spellIndex = i;
                ++spells;
            }
        }
        if (spells != 1) {
            continue;
        }
        QString tail; // empty: the SP$ line itself
        QSet<QString> seen;
        bool walkable = true;
        QString next = face.abilities[spellIndex].param(QStringLiteral("SubAbility"));
        while (!next.isEmpty()) {
            const auto found = face.svars.constFind(next);
            if (found == face.svars.constEnd() || seen.contains(next)) {
                walkable = false;
                break;
            }
            seen.insert(next);
            tail = next;
            next = ScriptAbility::parse(found.value()).param(QStringLiteral("SubAbility"));
        }
        if (!walkable) {
            continue;
        }
        if (tail.isEmpty()) {
            face.abilities[spellIndex].params.append({QStringLiteral("SubAbility"), keywordSVar(u"EpicEffect")});
        } else {
            face.svars[tail] += QStringLiteral(" | SubAbility$ __kw_EpicEffect");
        }
        face.svars.insert(keywordSVar(u"EpicEffect"),
                          QStringLiteral("DB$ Effect | StaticAbilities$ __kw_EpicLock | Triggers$ __kw_EpicUpkeep | "
                                         "RememberObjects$ Self | Duration$ Permanent | ConditionDefined$ Self | "
                                         "ConditionPresent$ Card.token | ConditionCompare$ EQ0"));
        face.svars.insert(keywordSVar(u"EpicLock"),
                          QStringLiteral("Mode$ CantBeCast | ValidCard$ Card | Caster$ You | Description$ For the "
                                         "rest of the game, you can't cast spells."));
        face.svars.insert(
            keywordSVar(u"EpicUpkeep"),
            QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | "
                           "Execute$ __kw_EpicCopy | TriggerDescription$ At the beginning of each of your "
                           "upkeeps, copy this spell except for its epic ability."));
        face.svars.insert(keywordSVar(u"EpicCopy"),
                          QStringLiteral("DB$ CopySpellAbility | Defined$ Remembered | MayChooseTarget$ True"));
    }
}

// KW-FLANKING: each plain `K:Flanking` line is "whenever a creature without flanking blocks this
// creature, the blocking creature gets -1/-1 until end of turn". AttackerBlockedByCreature offers one event per
// blocker, so each blocking creature is pumped on its own.
static void expandFlanking(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Flanking")) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"FlankingTrig") : keywordSVar(u"FlankingTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocker$ "
                               "Creature.withoutFlanking | TriggerZones$ Battlefield | Execute$ %1 | "
                               "TriggerDescription$ Flanking (Whenever a creature without flanking blocks this "
                               "creature, the blocking creature gets -1/-1 until end of turn.)")
                    .arg(svar)));
            face.svars.insert(svar,
                              QStringLiteral("DB$ Pump | Defined$ TriggeredBlockerLKICopy | NumAtt$ -1 | NumDef$ -1"));
            ++instance;
        }
    }
}

// KW-PROVOKE (CR 702.112): each plain `K:Provoke` line is "whenever this creature attacks, you may have target
// creature defending player controls untap and block it if able". Written the way Forge scripts it, so the
// generic Attacks trigger (OptionalDecider$) and the Untap/MustBlock chain run it. The target is written
// `ControlledBy TriggeredDefendingPlayer`, the attack event's defending player: `Creature.DefenderCtrl` is only
// answered where a combat restriction is scanned per attack, so the target picker leaves it unknown.
// Several instances are separate triggers.
static void expandProvoke(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Provoke")) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"ProvokeTrig") : keywordSVar(u"ProvokeTrig%1").arg(instance);
            const QString blockSvar =
                instance == 0 ? keywordSVar(u"ProvokeBlock") : keywordSVar(u"ProvokeBlock%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | OptionalDecider$ You | TriggerZones$ "
                               "Battlefield | Execute$ %1 | TriggerDescription$ Provoke (Whenever this creature "
                               "attacks, you may have target creature defending player controls untap and block it "
                               "if able.)")
                    .arg(svar)));
            face.svars.insert(svar,
                              QStringLiteral("DB$ Untap | ValidTgts$ Creature.ControlledBy TriggeredDefendingPlayer | "
                                             "TgtPrompt$ Select target creature defending player controls | "
                                             "SubAbility$ %1")
                                  .arg(blockSvar));
            face.svars.insert(blockSvar, QStringLiteral("DB$ MustBlock | Defined$ Targeted | DefinedAttacker$ Self"));
            ++instance;
        }
    }
}

// KW-PARTNER-WITH (CR 702.124j): `K:Partner with:<name>[:<short>]` is also "when this creature enters, target
// player may search their library for a card named <name>, reveal it, put it into their hand, then shuffle".
// Written the way Forge scripts a targeted tutor, so the generic ChangesZone trigger and the library search paths
// run it; the target player is the searcher and may find nothing. A comma in the name is escaped for the `named`
// selector.
static void expandPartnerWith(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString line = keyword.trimmed();
            if (!line.startsWith(QLatin1String("Partner with:"))) {
                continue;
            }
            const QString name = line.mid(13).split(QLatin1Char(':')).value(0).trimmed();
            if (name.isEmpty() || name.contains(QLatin1Char('|')) || name.contains(QLatin1Char('$')) ||
                name.contains(QLatin1Char('+')) || name.contains(QLatin1Char('.')) ||
                name.contains(QLatin1Char('\\'))) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"PartnerWithTrig") : keywordSVar(u"PartnerWithTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                               "Execute$ %1 | TriggerDescription$ Partner with %2 (When this creature enters, target "
                               "player may put %2 into their hand from their library, then shuffle.)")
                    .arg(svar, name)));
            QString escaped = name;
            escaped.replace(QLatin1Char(','), QStringLiteral("\\,"));
            face.svars.insert(svar, QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Hand | "
                                                   "ValidTgts$ Player | Chooser$ Targeted | ChangeType$ Card.named%1 | "
                                                   "ChangeNum$ 1 | Reveal$ True")
                                        .arg(escaped));
            ++instance;
        }
    }
}

// KW-MOBILIZE (CR 702.181): `K:Mobilize:<N>` is "whenever this creature attacks, create N tapped and attacking 1/1
// red Warrior tokens; sacrifice them at the beginning of the next end step". Written the way Forge scripts the
// pieces, so the generic Attacks trigger and Token paths run it. Only a plain positive N is expanded; an X amount
// or anything extra stays a bare keyword (manual). Several instances are separate triggers.
static void expandMobilize(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QStringList parts = keyword.trimmed().split(QLatin1Char(':'));
            bool ok = false;
            const int amount = parts.size() == 2 ? parts[1].trimmed().toInt(&ok) : 0;
            if (parts[0].trimmed() != QLatin1String("Mobilize") || !ok || amount < 1) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"MobilizeTrig") : keywordSVar(u"MobilizeTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ %1 | "
                               "TriggerDescription$ Mobilize %2 (Whenever this creature attacks, create %2 tapped and "
                               "attacking 1/1 red Warrior creature tokens. Sacrifice them at the beginning of the next "
                               "end step.)")
                    .arg(svar)
                    .arg(amount)));
            face.svars.insert(svar, QStringLiteral("DB$ Token | TokenAmount$ %1 | TokenScript$ r_1_1_warrior | "
                                                   "TokenOwner$ You | TokenTapped$ True | TokenAttacking$ True | "
                                                   "AtEOT$ Sacrifice")
                                        .arg(amount));
            ++instance;
        }
    }
}

// KW-FIREBENDING: `K:Firebending:<N>` is "whenever this creature attacks, add N {R}. Until end of combat, you
// don't lose this mana as steps and phases end". Written the way Forge scripts it, so the generic Attacks trigger
// and the Mana effect (CombatMana$ True) run it. An amount that can't be read still gets the trigger, with an
// amount the effect check refuses: a keyword line alone never changes the card's verdict, so without it the card
// would show as automated and do nothing. An X that is the creature's own power is read from the attacker, which is
// unknown once it has left (added by hand); `Count$CardPower` would give its printed power then. Several instances
// are separate triggers.
static void expandFirebending(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.section(QLatin1Char(':'), 0, 0).trimmed() != QLatin1String("Firebending")) {
                continue;
            }
            const QString amount = firebendingAmount(keyword, face.svars);
            QString counted = amount.isEmpty() ? QStringLiteral("?") : amount;
            if (amount == QLatin1String("X") &&
                face.svars.value(amount).trimmed() == QLatin1String("Count$CardPower")) {
                counted = QStringLiteral("TriggeredAttacker$CardPower");
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"FirebendTrig") : keywordSVar(u"FirebendTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ %1 | "
                               "TriggerDescription$ Firebending %2 (Whenever this creature attacks, add %2 {R}. "
                               "Until end of combat, you don't lose this mana as steps and phases end.)")
                    .arg(svar, amount.isEmpty() ? QStringLiteral("X") : amount)));
            face.svars.insert(svar,
                              QStringLiteral("DB$ Mana | Produced$ R | Amount$ %1 | CombatMana$ True").arg(counted));
            ++instance;
        }
    }
}

// ROLL-ADJUST keyword form: `K:After you roll a die, you may <pay>. If you do, increase or decrease the result
// by 1.` with RollModifyCost / RollModificationsLimit / ModsThisTurn SVars is the `S:Mode$ RollDiceIncrement` line
// (rollAdjustKeywordStaticText), so the static check and the roll resolver read both forms the same way.
static void expandRollAdjust(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (isRollAdjustKeyword(keyword)) {
                face.statics.append(ScriptAbility::parse(rollAdjustKeywordStaticText(keyword, face.svars)));
            }
        }
    }
}

// KW-ATTACK-TRIGGERS (CR 702.86 Annihilator, 702.91 Battle cry, 702.105 Dethrone, 702.121 Melee, 702.130 Afflict,
// 702.133 Mentor, 702.149 Training): each `K:` line is the triggered ability it stands for, written the way Forge
// scripts it, so the generic Attacks / AttackerBlocked trigger paths and the effects they run play it. Only the
// exact keyword or a plain positive integer amount is expanded; anything else stays a bare keyword (checkKeywords
// reports it). Several instances are separate triggers, each with its own SVars.
static void expandAttackTriggers(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        QMap<QString, int> instances;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString line = keyword.trimmed();
            const QString family = line.section(QLatin1Char(':'), 0, 0).trimmed();
            const QString amountText = line.section(QLatin1Char(':'), 1, 1).trimmed();
            bool isInt = false;
            const int amount = amountText.toInt(&isInt);
            const bool bare = line == family;
            const bool plainAmount = line.count(QLatin1Char(':')) == 1; // Annihilator:<N>, exactly one amount
            QString prefix; // the SVar names: <prefix>Trig<N> and, for the power checks, <prefix>X<N>
            QString trigger;
            QString effect;
            QString description;
            QString extraText; // the value of the second SVar, when the trigger or effect reads the card's power
            if (family == QLatin1String("Dethrone") && bare) {
                prefix = keywordSVar(u"Dethrone");
                trigger = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.withMostLife | "
                                         "TriggerZones$ Battlefield | Execute$ %1Trig%2");
                effect = QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1");
                description = QStringLiteral("Dethrone (Whenever this creature attacks the player with the most life "
                                             "or tied for most life, put a +1/+1 counter on it.)");
            } else if (family == QLatin1String("Battle cry") && bare) {
                prefix = keywordSVar(u"BattleCry");
                trigger = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                                         "Execute$ %1Trig%2");
                effect = QStringLiteral("DB$ PumpAll | ValidCards$ Creature.attacking+Other | NumAtt$ +1");
                description = QStringLiteral("Battle cry (Whenever this creature attacks, each other attacking "
                                             "creature gets +1/+0 until end of turn.)");
            } else if (family == QLatin1String("Melee") && bare) {
                prefix = keywordSVar(u"Melee");
                trigger = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                                         "Execute$ %1Trig%2");
                effect = QStringLiteral("DB$ Pump | Defined$ Self | NumAtt$ +%1X%2 | NumDef$ +%1X%2");
                extraText = QStringLiteral("PlayerCountPropertyYou$OpponentsAttackedThisCombat");
                description = QStringLiteral("Melee (Whenever this creature attacks, it gets +1/+1 until end of "
                                             "turn for each opponent you attacked this combat.)");
            } else if (family == QLatin1String("Afflict") && plainAmount && isInt && amount >= 1) {
                prefix = keywordSVar(u"Afflict");
                trigger = QStringLiteral("Mode$ AttackerBlocked | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                                         "Execute$ %1Trig%2");
                effect =
                    QStringLiteral("DB$ LoseLife | Defined$ TriggeredDefendingPlayer | LifeAmount$ %1").arg(amount);
                description = QStringLiteral("Afflict %1 (Whenever this creature becomes blocked, defending player "
                                             "loses %1 life.)")
                                  .arg(amount);
            } else if (family == QLatin1String("Annihilator") && plainAmount && isInt && amount >= 1) {
                prefix = keywordSVar(u"Annihilator");
                trigger = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
                                         "Execute$ %1Trig%2");
                effect = QStringLiteral("DB$ Sacrifice | Defined$ TriggeredDefendingPlayer | SacValid$ Permanent | "
                                        "Amount$ %1")
                             .arg(amount);
                description = QStringLiteral("Annihilator %1 (Whenever this creature attacks, defending player "
                                             "sacrifices %1 permanents.)")
                                  .arg(amount);
            } else if (family == QLatin1String("Training") && bare) {
                prefix = keywordSVar(u"Training");
                // The bigger attacker is part of the trigger event (CR 702.149a), so it is not looked for again as the
                // trigger resolves.
                trigger = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | "
                                         "IsPresent$ Creature.attacking+Other+powerGT%1X%2 | "
                                         "NoResolvingCheck$ True | TriggerZones$ Battlefield | Execute$ %1Trig%2");
                effect = QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1");
                extraText = QStringLiteral("Count$CardPower");
                description = QStringLiteral("Training (Whenever this creature attacks with another creature with "
                                             "greater power, put a +1/+1 counter on this creature.)");
            } else if (family == QLatin1String("Mentor") && bare) {
                prefix = keywordSVar(u"Mentor");
                // The target is an attacking creature with lesser power; the gate keeps the trigger from being
                // offered when there is none (a trigger with no legal target is not put on the stack).
                // Only the target is checked again as it resolves.
                trigger = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | "
                                         "IsPresent$ Creature.attacking+Other+powerLT%1X%2 | "
                                         "NoResolvingCheck$ True | TriggerZones$ Battlefield | Execute$ %1Trig%2");
                effect = QStringLiteral("DB$ PutCounter | ValidTgts$ Creature.attacking+powerLT%1X%2 | "
                                        "TgtPrompt$ Select target attacking creature with lesser power | "
                                        "CounterType$ P1P1 | CounterNum$ 1");
                extraText = QStringLiteral("Count$CardPower");
                description = QStringLiteral("Mentor (Whenever this creature attacks, put a +1/+1 counter on target "
                                             "attacking creature with lesser power.)");
            } else {
                continue;
            }
            const int instance = instances.value(family);
            instances.insert(family, instance + 1);
            const QString suffix = instance == 0 ? QString() : QString::number(instance);
            // %1 is the SVar prefix, %2 the instance suffix.
            const auto fill = [&prefix, &suffix](QString text) {
                text.replace(QLatin1String("%1"), prefix);
                text.replace(QLatin1String("%2"), suffix);
                return text;
            };
            face.triggers.append(
                ScriptAbility::parse(fill(trigger) + QStringLiteral(" | TriggerDescription$ ") + description));
            face.svars.insert(prefix + QStringLiteral("Trig") + suffix, fill(effect));
            if (!extraText.isEmpty()) {
                face.svars.insert(prefix + QStringLiteral("X") + suffix, extraText);
            }
        }
    }
}

// KW-DOUBLE-TEAM (CR 702.153): each face with a plain `K:Double team` line gets the trigger Forge builds for it:
// when it attacks and is not a token, conjure a duplicate of it into its controller's hand, then both cards
// perpetually lose the keyword. The keyword line stays, so the face still lists it; the Animate takes it away. A
// second line is the same keyword (it would only duplicate the trigger), so only the first is expanded.
static void expandDoubleTeam(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Double team")) {
                continue;
            }
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self+!token+withDouble team | "
                               "TriggerZones$ Battlefield | Execute$ __kw_DoubleTeamTrig | TriggerDescription$ Double "
                               "team (When this creature attacks, if it's not a token, conjure a duplicate of it "
                               "into your hand. Then both cards perpetually lose double team.)")));
            face.svars.insert(keywordSVar(u"DoubleTeamTrig"),
                              QStringLiteral("DB$ MakeCard | DefinedName$ Self | Zone$ Hand | RememberMade$ True | "
                                             "Conjure$ True | SubAbility$ __kw_DoubleTeamBook"));
            face.svars.insert(
                keywordSVar(u"DoubleTeamBook"),
                QStringLiteral("DB$ Bookkeeping | RememberObjects$ Self | SubAbility$ __kw_DoubleTeamLose"));
            face.svars.insert(keywordSVar(u"DoubleTeamLose"),
                              QStringLiteral("DB$ Animate | Duration$ Perpetual | Defined$ Remembered | "
                                             "RemoveKeywords$ Double team | SubAbility$ __kw_DoubleTeamClean"));
            face.svars.insert(keywordSVar(u"DoubleTeamClean"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True"));
            break;
        }
    }
}

// KW-MYRIAD (CR 702.116): each plain `K:Myriad` line is "whenever this creature attacks, for each opponent other
// than defending player, you may create a token that's a copy of this creature tapped and attacking that player
// or a planeswalker they control; exile the tokens at end of combat". Written the way Forge scripts it, so the
// generic Attacks trigger, RepeatEach over players and CopyPermanent run it. Any parameter is another shape and
// stays a bare keyword (manual). Several instances are separate triggers.
static void expandMyriad(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Myriad")) {
                continue;
            }
            const QString trig =
                instance == 0 ? keywordSVar(u"MyriadTrig") : keywordSVar(u"MyriadTrig%1").arg(instance);
            const QString copy =
                instance == 0 ? keywordSVar(u"MyriadCopy") : keywordSVar(u"MyriadCopy%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ %1 | "
                               "TriggerDescription$ Myriad (Whenever this creature attacks, for each opponent other "
                               "than defending player, you may create a token that's a copy of this creature tapped "
                               "and attacking that player or a planeswalker they control. Exile the tokens at end of "
                               "combat.)")
                    .arg(trig)));
            face.svars.insert(trig, QStringLiteral("DB$ RepeatEach | RepeatPlayers$ OppNonDefendingPlayer | "
                                                   "StartingWith$ Opponent | RepeatSubAbility$ %1")
                                        .arg(copy));
            face.svars.insert(copy, QStringLiteral("DB$ CopyPermanent | Defined$ Self | TokenTapped$ True | "
                                                   "TokenAttacking$ Remembered | AtEOT$ ExileCombat"));
            ++instance;
        }
    }
}

// KW-ENLIST (CR 702.154): each plain `K:Enlist` line is the optional attack cost it stands for: as this creature
// attacks, you may tap a nonattacking creature you control without summoning sickness; if you do, this creature
// gets +X/+0 until end of turn, X being the tapped creature's power. Written as Forge's attack-cost static
// (`Mode$ OptionalAttackCost | Cost$ Enlist`), so the attack-cost offer path runs it; the server resolves it as
// `DB$ AttackEnlist` (attack_enlist_handler.cpp).
static void expandEnlist(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QLatin1String("Enlist"))) {
            continue;
        }
        face.statics.append(
            ScriptAbility::parse(QStringLiteral("Mode$ OptionalAttackCost | ValidCard$ Card.Self | Cost$ Enlist")));
    }
}

// KW-CASCADE: each plain `K:Cascade` line is the triggered ability it stands for (CR 702.85): when this spell is
// cast, its controller exiles from the top of their library until a nonland card with a lesser mana value, may cast
// it for free, and puts the rest on the bottom at random. Several instances are separate triggers.
static void expandCascade(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.trimmed() != QLatin1String("Cascade")) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"CascadeTrig") : keywordSVar(u"CascadeTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral(
                    "Mode$ SpellCast | ValidCard$ Card.Self | Execute$ %1 | TriggerDescription$ Cascade (When "
                    "you cast this spell, exile cards from the top of your library until you exile a nonland "
                    "card that costs less. You may cast it without paying its mana cost. Put the exiled cards "
                    "on the bottom in a random order.)")
                    .arg(svar)));
            face.svars.insert(svar, QStringLiteral("DB$ Cascade"));
            ++instance;
        }
    }
}

// KW-RIPPLE (CR 702.60): `K:Ripple:<N>` is "when you cast this spell, you may reveal the top N cards of your
// library; you may cast spells with the same name from among them without paying their mana costs; put the rest
// on the bottom". A SpellCast self trigger running `DB$ Ripple`; each instance is its own trigger.
static void expandRipple(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        int instance = 0;
        for (const QString &keyword : std::as_const(face.keywords)) {
            const QString line = keyword.trimmed();
            bool ok = false;
            const int amount = line.startsWith(QLatin1String("Ripple:")) ? line.mid(7).trimmed().toInt(&ok) : 0;
            if (!ok || amount < 1) {
                continue;
            }
            const QString svar =
                instance == 0 ? keywordSVar(u"RippleTrig") : keywordSVar(u"RippleTrig%1").arg(instance);
            face.triggers.append(ScriptAbility::parse(
                QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ %1 | TriggerDescription$ Ripple %2")
                    .arg(svar)
                    .arg(amount)));
            face.svars.insert(svar, QStringLiteral("DB$ Ripple | Amount$ %1").arg(amount));
            ++instance;
        }
    }
}

// STACK-CASCADE / STACK-STORM: `S:Mode$ Continuous | AffectedZone$ Stack | AddKeyword$ Cascade|Storm` gives the
// spells it names the cast trigger. The grantor's face holds the trigger and its chain; the server offers it, in
// the grantor's name, when an affected spell is cast (the same SVar shape an Animate-granted trigger uses). An
// Effect's static lives in an SVar (`DB$ Effect | StaticAbilities$ GrantCascade|GrantStorm`), so the SVar lines
// are read too.
static void expandStackCascadeStatics(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        const auto grantsStackKeyword = [](const ScriptAbility &line, const char *wanted) {
            if (line.api != QLatin1String("Continuous")) {
                return false;
            }
            bool stack = false;
            for (const QString &zone : line.param(QStringLiteral("AffectedZone")).split(QLatin1Char(','))) {
                stack = stack || zone.trimmed() == QLatin1String("Stack");
            }
            if (!stack) {
                return false;
            }
            for (const QString &keyword : line.param(QStringLiteral("AddKeyword")).split(QLatin1Char('&'))) {
                if (keyword.trimmed() == QLatin1String(wanted)) {
                    return true;
                }
            }
            return false;
        };
        bool cascade = false;
        bool storm = false;
        const auto scanLine = [&](const ScriptAbility &line) {
            cascade = cascade || grantsStackKeyword(line, "Cascade");
            storm = storm || grantsStackKeyword(line, "Storm");
        };
        for (const ScriptAbility &line : std::as_const(face.statics)) {
            scanLine(line);
        }
        for (auto it = face.svars.cbegin(); (!cascade || !storm) && it != face.svars.cend(); ++it) {
            if (!it.value().contains(QLatin1String("Mode$ Continuous"))) {
                continue;
            }
            scanLine(ScriptAbility::parse(it.value()));
        }
        if (cascade) {
            face.svars.insert(QString::fromLatin1(kStackCascadeTrigger),
                              QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ %1 | "
                                             "TriggerDescription$ Cascade (When you cast this spell, exile cards "
                                             "from the top of your library until you exile a nonland card that costs "
                                             "less. You may cast it without paying its mana cost.)")
                                  .arg(QString::fromLatin1(kStackCascadeRun)));
            face.svars.insert(QString::fromLatin1(kStackCascadeRun), QStringLiteral("DB$ Cascade"));
        }
        if (storm) {
            face.svars.insert(QString::fromLatin1(kStackStormTrigger),
                              QStringLiteral("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ %1 | "
                                             "TriggerDescription$ Storm (When you cast this spell, copy it for each "
                                             "spell cast before it this turn. You may choose new targets for the "
                                             "copies.)")
                                  .arg(QString::fromLatin1(kStackStormRun)));
            face.svars.insert(QString::fromLatin1(kStackStormRun),
                              QStringLiteral("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ %1 | "
                                             "MayChooseTarget$ True")
                                  .arg(QString::fromLatin1(kStackStormCount)));
            face.svars.insert(QString::fromLatin1(kStackStormCount), QStringLiteral("TriggerCount$CurrentStormCount"));
        }
    }
}

// KW-REBOUND (CR 702.88): a bare `K:Rebound`. The server exiles a spell cast from hand as it resolves and puts a
// REBOUND counter on it (CardEffectResolver, ReboundExile). The card then has an upkeep trigger in exile: clear the
// marker (so it fires once whether or not the player casts) and offer a free cast. Not cast: it stays in exile.
static void expandRebound(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QLatin1String("Rebound")) || face.svars.contains(keywordSVar(u"ReboundCast"))) {
            continue;
        }
        face.triggers.append(ScriptAbility::parse(QStringLiteral(
            "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Exile | "
            "CheckSVar$ __kw_ReboundTime | SVarCompare$ GE1 | Execute$ __kw_ReboundCast | "
            "TriggerDescription$ Rebound (At the beginning of your next upkeep, you may cast this card from exile "
            "without paying its mana cost.)")));
        face.svars.insert(keywordSVar(u"ReboundTime"), QStringLiteral("Count$CardCounters.REBOUND"));
        face.svars.insert(keywordSVar(u"ReboundCast"),
                          QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ REBOUND | CounterNum$ 1 | "
                                         "SubAbility$ __kw_ReboundPlay"));
        face.svars.insert(keywordSVar(u"ReboundPlay"),
                          QStringLiteral("DB$ Play | Defined$ Self | WithoutManaCost$ True | Optional$ True"));
    }
}

// KW-PARADIGM (CR 702.192a): a bare `K:Paradigm`. The server exiles the resolving spell and, the first time its
// controller resolves a spell of that name, makes a permanent effect for the rest of the game (controller + name,
// not tied to any card). The effect's trigger SVar below runs at the beginning of each of that player's first main
// phases and offers a free cast of a copy. The face has no card-bound trigger: the effect carries it.
static void expandParadigm(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        if (!face.keywords.contains(QLatin1String("Paradigm")) || face.svars.contains(keywordSVar(u"ParadigmCast"))) {
            continue;
        }
        face.svars.insert(keywordSVar(u"ParadigmTrigger"),
                          QStringLiteral("Mode$ Phase | Phase$ Main1 | ValidPlayer$ You | Execute$ __kw_ParadigmCast | "
                                         "TriggerDescription$ Paradigm (At the beginning of each of your first main "
                                         "phases, you may cast a copy of this spell without paying its mana cost.)"));
        face.svars.insert(keywordSVar(u"ParadigmCast"),
                          QStringLiteral("DB$ Play | Defined$ Self | WithoutManaCost$ True | CopyCard$ True | "
                                         "Optional$ True"));
    }
}

// KW-AMPLIFY (CR 702.38): `K:Amplify:N` is "as this enters, reveal any number of cards from your hand that share a
// creature type with it; it enters with N +1/+1 counters for each". Written out as the enter prompt line the
// server asks (ReplacementSpec::EnterPrompt Reveal). A second Amplify is not expanded; checkKeywords refuses it.
static void expandAmplify(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        QStringList amplifies;
        for (const QString &keyword : std::as_const(face.keywords)) {
            if (keyword.startsWith(QLatin1String("Amplify:"))) {
                amplifies.append(keyword);
            }
        }
        if (amplifies.size() != 1 || face.svars.contains(keywordSVar(u"AmplifyReveal"))) {
            continue;
        }
        bool ok = false;
        const int n = amplifies.first().section(QLatin1Char(':'), 1).trimmed().toInt(&ok);
        if (!ok || n <= 0 || n > 99) {
            continue;
        }
        face.replacements.append(ScriptAbility::parse(QStringLiteral(
            "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ __kw_AmplifyReveal")));
        face.svars.insert(keywordSVar(u"AmplifyReveal"),
                          QStringLiteral("DB$ Reveal | AnyNumber$ True | RevealValid$ Card.sharesCreatureTypeWith | "
                                         "RememberRevealed$ True | SubAbility$ __kw_AmplifyPut"));
        face.svars.insert(keywordSVar(u"AmplifyPut"),
                          QStringLiteral("DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ P1P1 | "
                                         "CounterNum$ __kw_AmplifyX"));
        face.svars.insert(keywordSVar(u"AmplifyX"), QStringLiteral("Count$RememberedSize/Times.%1").arg(n));
    }
}

// KW-SUSPEND (CR 702.62): `K:Suspend:<N>:<cost>` is a hand ability (pay <cost>, exile this card with N time
// counters; sorcery speed unless the card is an instant or has flash) plus an upkeep trigger the card has while in
// exile: remove a time counter, and when that removes the last one, its owner may cast it without paying its mana
// cost. The cast is a Play flagged SuspendCast$, which gives a creature haste while its caster controls it. The
// hand ability uses the stack (CR 116.2f makes it a special action) and its timing is advisory, like SorcerySpeed$
// everywhere. Only an integer N >= 1 and a plain cost are expanded; anything else is reported by checkKeywords.
static void expandSuspend(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const QString &keyword : std::as_const(face.keywords)) {
            static const QLatin1String prefix("Suspend:");
            if (!keyword.startsWith(prefix)) {
                continue;
            }
            const QString rest = keyword.mid(prefix.size());
            const int colon = rest.indexOf(QLatin1Char(':'));
            if (colon < 0) {
                break;
            }
            bool isInt = false;
            const QString timeText = rest.left(colon).trimmed();
            const int time = timeText.toInt(&isInt);
            const QString cost = rest.mid(colon + 1).trimmed();
            // SUSPEND-X (CR 702.62a): `Suspend:X:<cost with X>` with `SVar:X:Count$xPaid`: the player picks X when
            // paying the cost and the card enters exile with that many time counters.
            const bool xTime = timeText == QLatin1String("X") &&
                               cost.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("X")) &&
                               face.svars.value(QStringLiteral("X")).trimmed() == QLatin1String("Count$xPaid");
            if ((!isInt || time < 1) && !xTime) {
                break;
            }
            if (cost.isEmpty() || cost.contains(QLatin1Char('|')) || cost.contains(QLatin1Char('$')) ||
                face.svars.contains(keywordSVar(u"SuspendRemove"))) {
                break;
            }
            const bool instantSpeed =
                face.types.contains(QLatin1String("Instant")) || face.keywords.contains(QLatin1String("Flash"));
            face.abilities.append(ScriptAbility::parse(
                QStringLiteral("AB$ ChangeZone | Cost$ %1 | ActivationZone$ Hand | Defined$ Self | Origin$ Hand | "
                               "Destination$ Exile | WithCountersType$ TIME | WithCountersAmount$ %2%3 | "
                               "SpellDescription$ Suspend %2 (Exile this card from your hand with %2 time counters on "
                               "it.)")
                    .arg(cost)
                    .arg(xTime ? QStringLiteral("X") : QString::number(time))
                    .arg(instantSpeed ? QString() : QStringLiteral(" | SorcerySpeed$ True"))));
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Exile | "
                "CheckSVar$ __kw_SuspendTime | SVarCompare$ GE1 | Execute$ __kw_SuspendRemove | "
                "TriggerDescription$ Suspend (At the beginning of your upkeep, remove a time counter.)")));
            // CR 702.62a: the cast is offered whenever the last time counter comes off, not only in the upkeep (a
            // sacrifice ability, another player's effect, on any turn).
            face.triggers.append(ScriptAbility::parse(QStringLiteral(
                "Mode$ CounterRemoved | ValidCard$ Card.Self | TriggerZones$ Exile | CounterType$ TIME | "
                "NewCounterAmount$ 0 | Execute$ __kw_SuspendCast | "
                "TriggerDescription$ Suspend (When the last is removed, you may cast it without paying "
                "its mana cost.)")));
            face.svars.insert(keywordSVar(u"SuspendTime"), QStringLiteral("Count$CardCounters.TIME"));
            face.svars.insert(keywordSVar(u"SuspendRemove"),
                              QStringLiteral("DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | CounterNum$ 1"));
            face.svars.insert(keywordSVar(u"SuspendCast"),
                              QStringLiteral("DB$ Play | Defined$ Self | WithoutManaCost$ True | Optional$ True | "
                                             "SuspendCast$ True | ConditionCheckSVar$ __kw_SuspendTime | "
                                             "ConditionSVarCompare$ EQ0"));
            break;
        }
    }
}

// DELAYED-ABILITY-LINE: an `AB$` / `SP$` / `DB$ DelayedTrigger` line registers its trigger when the ability
// resolves. The trigger offer path reads the trigger line back as an SVar of the face, so the trigger part of the
// line (without its cost, targets and SubAbility chain) is stored under a synthetic name. Equal lines share one
// SVar. The line may itself live in an SVar (a SubAbility chain link), so the face's SVars are scanned too.
static void expandDelayedAbilityLine(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        QStringList texts;
        for (const ScriptAbility &ability : std::as_const(face.abilities)) {
            const QString text = delayedAbilityLineText(ability);
            if (!text.isEmpty() && !texts.contains(text)) {
                texts << text;
            }
        }
        for (const QString &svarValue : std::as_const(face.svars)) {
            if (!svarValue.contains(QLatin1String("DelayedTrigger"))) {
                continue; // cheap pre-filter: most SVars hold no delayed trigger
            }
            ScriptAbility line = ScriptAbility::parse(svarValue);
            // `Condition$ Kicked` (and kin) gate whether the link makes the trigger at all; the support check
            // drops them before judging the link, so the trigger line stored here must not carry them.
            for (int i = line.params.size() - 1; i >= 0; --i) {
                if (line.params[i].first == QLatin1String("Condition")) {
                    line.params.removeAt(i);
                }
            }
            const QString text = delayedAbilityLineText(line);
            if (!text.isEmpty() && !texts.contains(text)) {
                texts << text;
            }
        }
        for (int i = 0; i < texts.size(); ++i) {
            QString name = keywordSVar(u"DelayedAbilityLine%1").arg(i == 0 ? QString() : QString::number(i));
            while (face.svars.contains(name) && face.svars.value(name) != texts[i]) {
                name += QLatin1Char('_');
            }
            face.svars.insert(name, texts[i]);
        }
    }
}

// Q3c: a spell's NameCard line is the face's own ability, not an SVar, yet a `MakeCard | Name$ ChosenName` link of
// its chain conjures the name it chose. The SVar checks look for the link among the SVars, so the line is shown
// there.
static void expandNameCardLine(CardScript &script, const QString & /*text*/)
{
    for (CardFace &face : script.faces) {
        for (const ScriptAbility &ability : std::as_const(face.abilities)) {
            if (ability.api == QLatin1String("NameCard") && !face.svars.contains(keywordSVar(u"NameCardLine"))) {
                face.svars.insert(keywordSVar(u"NameCardLine"), QStringLiteral("DB$ NameCard"));
            }
        }
    }
}

// COPY-ADDED-TRIGGER: the end-step trigger `AtEOTTrig$` gives a token copy is read from the card that made it.
static void expandCopyAddedTrigger(CardScript &script, const QString &text)
{
    for (CardFace &face : script.faces) {
        QStringList values;
        for (const ScriptAbility &line : std::as_const(face.abilities)) {
            values.append(line.param(QStringLiteral("AtEOTTrig")).trimmed());
        }
        for (const QString &text : std::as_const(face.svars)) {
            if (text.contains(QLatin1String("AtEOTTrig$"))) {
                values.append(ScriptAbility::parse(text).param(QStringLiteral("AtEOTTrig")).trimmed());
            }
        }
        for (const QString &value : std::as_const(values)) {
            const CopyEndStepTrigger trigger = CopyEndStepTrigger::of(value);
            if (!trigger.svar.isEmpty()) {
                face.svars.insert(trigger.svar, trigger.line);
                face.svars.insert(trigger.execute, trigger.chain);
            }
        }
    }
}

CardScript CardScript::parse(const QString &text)
{
    CardScript script;
    script.faces.append(CardFace{});
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        // `SPECIALIZE:<COLOR>` separates the base card from its specialized versions (Alchemy).
        if (line == QLatin1String("ALTERNATE") || line.startsWith(QLatin1String("SPECIALIZE:"))) {
            script.faces.append(CardFace{});
            if (line.startsWith(QLatin1String("SPECIALIZE:"))) {
                script.faces.last().specializeColor = line.mid(11).trimmed().toUpper();
            }
            continue;
        }
        CardFace &face = script.faces.last();
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon <= 0) {
            face.unknownKeys.append(line);
            continue;
        }
        const QString key = line.left(colon);
        const QString value = line.mid(colon + 1).trimmed();

        if (key == QLatin1String("Name")) {
            face.name = value;
        } else if (key == QLatin1String("ManaCost")) {
            face.manaCost = value;
        } else if (key == QLatin1String("Types")) {
            face.types = value;
        } else if (key == QLatin1String("PT")) {
            face.pt = value;
        } else if (key == QLatin1String("Loyalty")) {
            face.loyalty = value;
        } else if (key == QLatin1String("Colors")) {
            face.colors = value;
        } else if (key == QLatin1String("Oracle")) {
            face.oracle = value;
        } else if (key == QLatin1String("K")) {
            face.keywords.append(value);
        } else if (key == QLatin1String("A")) {
            face.abilities.append(ScriptAbility::parse(value));
        } else if (key == QLatin1String("T")) {
            face.triggers.append(ScriptAbility::parse(value));
        } else if (key == QLatin1String("S")) {
            face.statics.append(ScriptAbility::parse(value));
        } else if (key == QLatin1String("R")) {
            face.replacements.append(ScriptAbility::parse(value));
        } else if (key == QLatin1String("SVar")) {
            const int split = value.indexOf(QLatin1Char(':'));
            if (split > 0) {
                QString svarValue = value.mid(split + 1);
                // DELAY-S1: inside a delayed trigger's Execute chain, the cards the trigger carries are the chain's
                // remembered set; the server reads both forms as `Remembered` (the last-known-information copy is the
                // same card object).
                if (svarValue.contains(QLatin1String("DelayTriggerRemembered"))) {
                    svarValue.replace(QLatin1String("Defined$ DelayTriggerRememberedLKI"),
                                      QLatin1String("Defined$ Remembered"));
                    svarValue.replace(QLatin1String("Defined$ DelayTriggerRemembered"),
                                      QLatin1String("Defined$ Remembered"));
                    // The same for the damage source (a reflexive trigger's "it deals damage": Thorin, Vivien's
                    // Invocation).
                    svarValue.replace(QLatin1String("DamageSource$ DelayTriggerRememberedLKI"),
                                      QLatin1String("DamageSource$ Remembered"));
                    svarValue.replace(QLatin1String("DamageSource$ DelayTriggerRemembered"),
                                      QLatin1String("DamageSource$ Remembered"));
                }
                face.svars.insert(value.left(split), svarValue);
            } else {
                face.unknownKeys.append(key);
            }
        } else if (key == QLatin1String("CopyFaceFrom")) {
            face.copyFaceFrom = value;
        } else if (key == QLatin1String("Defense")) {
            face.loyalty = value; // Battles: same role as a planeswalker's starting loyalty.
        } else if (key == QLatin1String("AlternateMode")) {
            script.alternateMode = value;
        } else if (!ignoredKeys().contains(key)) {
            face.unknownKeys.append(key);
        }
    }
    if (script.alternateMode == QLatin1String("Prepare") && script.faces.size() >= 2) {
        script.faces[1].prepareSpell = true; // PREPARED-1: the inset frame defines the prepare spell
    }
    for (CardFace &face : script.faces) {
        declareRollResults(face);
        declareAnnouncedCounts(face);
        declareLoyaltyX(face);
        const QStringList names = face.svars.keys();
        for (const QString &name : names) {
            const ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            if (line.api == QLatin1String("Earthbend")) {
                const QString head = expandEarthbend(face, line, name); // inserts SVars, so insert the head after
                face.svars.insert(name, head);
            }
        }
        for (int i = 0; i < face.abilities.size(); ++i) {
            if (face.abilities[i].api == QLatin1String("Earthbend")) {
                const ScriptAbility line = face.abilities[i];
                face.abilities[i] = ScriptAbility::parse(expandEarthbend(face, line, QString::number(i)));
            }
        }
        // REPEAT-TARGETED: the loop's own targets become a TargetOnly link ahead of the RepeatEach.
        for (int i = 0; i < face.abilities.size(); ++i) {
            const QString eachName = keywordSVar(u"RepeatEachTargets") + QString::number(i);
            ScriptAbility line = face.abilities[i];
            const QString each = splitRepeatTargets(line, eachName);
            if (!each.isEmpty()) {
                face.svars.insert(eachName, each);
                face.abilities[i] = line;
            }
        }
        for (const QString &name : names) {
            ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            const QString eachName = keywordSVar(u"RepeatEachTargets_") + name;
            const QString each = line.isValid() ? splitRepeatTargets(line, eachName) : QString();
            if (!each.isEmpty()) {
                face.svars.insert(eachName, each);
                face.svars.insert(name, abilityText(line));
            }
        }
        // SUPPORT-N: a Support$ count is written out as targets once the face's SVars are known; the number of
        // targets is worked out when targets are picked (TargetMax$ X).
        const auto expandSupportCount = [&face](ScriptAbility &ability) {
            if (!ability.has(QStringLiteral("Support"))) {
                return false;
            }
            const QString countText = ability.param(QStringLiteral("Support")).trimmed();
            bool numeric = false;
            countText.toInt(&numeric);
            if (numeric) {
                return false; // written out at parse time
            }
            const CountExpr count = CountExpr::parseAmount(countText, face.svars);
            if (!count.isSupported() || count.usesTarget() || count.usesParentTarget()) {
                return false;
            }
            return expandSupport(ability, countText);
        };
        for (ScriptAbility &ability : face.abilities) {
            expandSupportCount(ability);
        }
        for (const QString &name : names) {
            ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            if (line.isValid() && expandSupportCount(line)) {
                face.svars.insert(name, abilityText(line));
            }
        }
    }
    // Every keyword expansion, in the order the server's ability indices depend on (KeywordRegistry).
    for (const KeywordPass &pass : KeywordRegistry::instance().passes()) {
        pass.expand(script, text);
    }
    return script;
}

namespace detail
{

QList<KeywordPass> keywordPasses()
{
    return {
        {"Evoke", {QStringLiteral("Evoke")}, &expandEvoke},
        {"StoredChosenAmount", {}, &expandStoredChosenAmount},
        {"Spectacle", {QStringLiteral("Spectacle")}, &expandSpectacle},
        {"Emerge", {QStringLiteral("Emerge")}, &expandEmerge},
        {"Mutate", {QStringLiteral("Mutate")}, &expandMutate},
        {"BeginPhaseOptional", {}, &expandBeginPhaseOptional},
        {"Blitz", {QStringLiteral("Blitz")}, &expandBlitz},
        {"Dash", {QStringLiteral("Dash")}, &expandDash},
        {"Impending", {QStringLiteral("Impending")}, &expandImpending},
        {"Bestow", {QStringLiteral("Bestow")}, &expandBestow},
        {"Warp", {QStringLiteral("Warp")}, &expandWarp},
        {"Prototype", {QStringLiteral("Prototype")}, &expandPrototype},
        {"Overload", {QStringLiteral("Overload")}, &expandOverload},
        {"Awaken", {QStringLiteral("Awaken")}, &expandAwaken},
        {"PseudoKicker", {}, &expandPseudoKicker},
        {"AnnouncedCost", {QStringLiteral("AnnouncedCost")}, &expandAnnouncedCost},
        {"HandExileDiscount", {QStringLiteral("HandExileDiscount")}, &expandHandExileDiscount},
        {"Evolve", {QStringLiteral("Evolve")}, &expandEvolve},
        {"LivingWeapon",
         {QStringLiteral("Living Weapon"), QStringLiteral("Job select"), QStringLiteral("For Mirrodin")},
         &expandLivingWeapon},
        {"LivingMetal", {QStringLiteral("Living metal")}, &expandLivingMetal},
        {"Exploit", {QStringLiteral("Exploit")}, &expandExploit},
        {"Soulbond", {QStringLiteral("Soulbond")}, &expandSoulbond},
        {"Fabricate", {QStringLiteral("Fabricate")}, &expandFabricate},
        {"Champion", {QStringLiteral("Champion")}, &expandChampion},
        {"HandSelfCost",
         {QStringLiteral("Level up"), QStringLiteral("Transmute"), QStringLiteral("Transfigure"),
          QStringLiteral("Reinforce")},
         &expandHandSelfCost},
        {"Specialize", {QStringLiteral("Specialize")}, &expandSpecialize},
        {"Scavenge", {QStringLiteral("Scavenge")}, &expandScavenge},
        {"GraveTokenCopy", {QStringLiteral("Embalm"), QStringLiteral("Eternalize")}, &expandGraveTokenCopy},
        {"Encore", {QStringLiteral("Encore")}, &expandEncore},
        {"Ninjutsu", {QStringLiteral("Ninjutsu")}, &expandNinjutsu},
        {"CumulativeUpkeep", {QStringLiteral("Cumulative upkeep")}, &expandCumulativeUpkeep},
        {"CumulativeUpkeepGrant", {QStringLiteral("Cumulative upkeep")}, &expandCumulativeUpkeepGrant},
        {"Echo", {QStringLiteral("Echo")}, &expandEcho},
        {"VanishingFading", {QStringLiteral("Vanishing"), QStringLiteral("Fading")}, &expandVanishingFading},
        {"PersistUndying", {QStringLiteral("Persist"), QStringLiteral("Undying")}, &expandPersistUndying},
        {"Afterlife", {QStringLiteral("Afterlife")}, &expandAfterlife},
        {"SplitSecond", {QStringLiteral("Split second")}, &expandSplitSecond},
        {"Soulshift", {QStringLiteral("Soulshift")}, &expandSoulshift},
        {"Recover", {QStringLiteral("Recover")}, &expandRecover},
        {"Storm", {QStringLiteral("Storm")}, &expandStorm},
        {"Replicate", {QStringLiteral("Replicate")}, &expandReplicate},
        {"Casualty", {QStringLiteral("Casualty")}, &expandCasualty},
        {"Conspire", {QStringLiteral("Conspire")}, &expandConspire},
        {"Demonstrate", {QStringLiteral("Demonstrate")}, &expandDemonstrate},
        {"SquadOffspring", {QStringLiteral("Squad"), QStringLiteral("Offspring")}, &expandSquadOffspring},
        {"Reflect", {QStringLiteral("Reflect")}, &expandReflect},
        {"Gravestorm", {QStringLiteral("Gravestorm")}, &expandGravestorm},
        {"Class", {QStringLiteral("Class")}, &expandClass},
        {"Prowess", {QStringLiteral("Prowess")}, &expandProwess},
        {"CombatSentence", {}, &expandCombatSentence},
        {"CounterEntry",
         {QStringLiteral("Bloodthirst"), QStringLiteral("Sunburst"), QStringLiteral("Ravenous"),
          QStringLiteral("Modular"), QStringLiteral("Graft")},
         &expandCounterEntry},
        {"Riot", {QStringLiteral("Riot")}, &expandRiot},
        {"Unleash", {QStringLiteral("Unleash")}, &expandUnleash},
        {"Tribute", {QStringLiteral("Tribute")}, &expandTribute},
        {"Exalted", {QStringLiteral("Exalted")}, &expandExalted},
        {"Ingest", {QStringLiteral("Ingest")}, &expandIngest},
        {"Extort", {QStringLiteral("Extort")}, &expandExtort},
        {"Increment", {QStringLiteral("Increment")}, &expandIncrement},
        {"Bushido", {QStringLiteral("Bushido")}, &expandBushido},
        {"Rampage", {QStringLiteral("Rampage")}, &expandRampage},
        {"Hideaway", {QStringLiteral("Hideaway")}, &expandHideaway},
        {"Haunt", {QStringLiteral("Haunt")}, &expandHaunt},
        {"Cipher", {QStringLiteral("Cipher")}, &expandCipher},
        {"Epic", {QStringLiteral("Epic")}, &expandEpic},
        {"Flanking", {QStringLiteral("Flanking")}, &expandFlanking},
        {"Provoke", {QStringLiteral("Provoke")}, &expandProvoke},
        {"PartnerWith", {QStringLiteral("Partner with")}, &expandPartnerWith},
        {"Mobilize", {QStringLiteral("Mobilize")}, &expandMobilize},
        {"Firebending", {QStringLiteral("Firebending")}, &expandFirebending},
        {"RollAdjust", {}, &expandRollAdjust},
        {"AttackTriggers",
         {QStringLiteral("Dethrone"), QStringLiteral("Battle cry"), QStringLiteral("Melee"), QStringLiteral("Afflict"),
          QStringLiteral("Annihilator"), QStringLiteral("Training"), QStringLiteral("Mentor")},
         &expandAttackTriggers},
        {"DoubleTeam", {QStringLiteral("Double team")}, &expandDoubleTeam},
        {"Myriad", {QStringLiteral("Myriad")}, &expandMyriad},
        {"Enlist", {QStringLiteral("Enlist")}, &expandEnlist},
        {"Cascade", {QStringLiteral("Cascade")}, &expandCascade},
        {"Ripple", {QStringLiteral("Ripple")}, &expandRipple},
        {"StackCascadeStatics", {QStringLiteral("Cascade"), QStringLiteral("Storm")}, &expandStackCascadeStatics},
        {"Rebound", {QStringLiteral("Rebound")}, &expandRebound},
        {"Paradigm", {QStringLiteral("Paradigm")}, &expandParadigm},
        {"Amplify", {QStringLiteral("Amplify")}, &expandAmplify},
        {"Suspend", {QStringLiteral("Suspend")}, &expandSuspend},
        {"DelayedAbilityLine", {}, &expandDelayedAbilityLine},
        {"NameCardLine", {}, &expandNameCardLine},
        {"CopyAddedTrigger", {}, &expandCopyAddedTrigger},
    };
}

} // namespace detail

} // namespace rules
