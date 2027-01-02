// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../ability_grant.h"
#include "../block_count_grant.h"
#include "../cant_target.h"
#include "../card_script.h"
#include "../choose_spec.h"
#include "../control_static.h"
#include "../goad_static.h"
#include "../hand_size_static.h"
#include "../keyword_grant.h"
#include "../lose_abilities.h"
#include "../mana_ability.h"
#include "../play_permission_static.h"
#include "../pt_static.h"
#include "../refusal_reason.h"
#include "../rules_primitives.h"
#include "../script_support.h"
#include "../static_condition.h"
#include "../untap_other_static.h"
#include "../valid_selector.h"
#include "../vote_static.h"
#include "static_checks.h"

#include <QSet>
#include <algorithm>

namespace rules
{
namespace statics
{

namespace
{

/// Keywords a static may grant while the server can still run the card: the ones combat reads, plus the
/// plain ones that change nothing it checks. Hexproof, Shroud, a fixed Ward, Flash, Convoke and the plain trigger
/// keywords are shown on the card but target legality does not read granted keywords yet (KW-S2c), so the server does
/// not enforce them. KW-COST-FORMS: a cost-bearing keyword (Equip:0, Crew:2, ...) whose shape the cost readers
/// understand is granted the same way, shown on the card with its mechanic left to the players.
bool isGrantableKeyword(const QString &keyword, const QMap<QString, QString> &svars)
{
    static const QSet<QString> grantable = {
        "Flying", "Reach", "Trample", "Deathtouch", "Lifelink", "First Strike", "Double Strike", "Vigilance", "Menace",
        "Haste", "Defender", "Indestructible", "Hexproof", "Shroud", "Flash", "Convoke", "Cascade", "Exalted",
        "Prowess", "Melee",
        // Evasion and damage keywords the combat code reads from granted keywords.
        "Infect", "Wither", "Fear", "Intimidate", "Skulk", "Shadow", "Horsemanship",
        // Shown on the card; the trigger or replacement they stand for stays manual.
        "Riot", "Myriad", "Undying", "Persist", "Dethrone", "Evolve", "Training", "Mentor", "Battle cry", "Flanking",
        "Provoke", "Unleash", "Extort", "Battle Cry",
        // KW-COMBAT-TEXT: shown on the card; the trigger, restriction or shield each stands for stays manual
        // (a granted Exploit/Fabricate has no enters trigger, umbra armor no destruction replacement).
        "Devoid", "Exploit", "Living Weapon", "Umbra armor",
        // Banding keeps combat damage manual (server_combat.cpp); Phasing is read from combatKeywordsOf at untap.
        "Banding", "Phasing"};
    if (grantable.contains(keyword) || isFixedWard(keyword) || isGrantableParamKeyword(keyword, svars) ||
        isChosenPlayerProtection(keyword) || isVariableWard(keyword, svars) ||
        detail::grantedCostKeywordReadable(keyword, svars)) {
        return true;
    }
    return false;
}

struct AddColorSpec
{
    bool present = false;
    QStringList unsupported;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty();
    }
};

AddColorSpec parseAddColor(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    AddColorSpec result;
    if (!ability.isValid() || ability.api != QLatin1String("Continuous") || !ability.has(QStringLiteral("AddColor"))) {
        return result;
    }
    result.present = true;
    const QString text = ability.param(QStringLiteral("AddColor")).trimmed();
    if (text != QLatin1String("All") && text != QLatin1String("ChosenColor")) {
        bool any = false;
        for (const QString &part : text.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
            const QString name = part.trimmed();
            any = true;
            if (!isWubrgName(name)) {
                result.unsupported.append(QStringLiteral("color:") + name);
            }
        }
        if (!any) {
            result.unsupported.append(QStringLiteral("color:"));
        }
    }
    const AffectedZones zones = AffectedZones::parse(ability);
    if (!zones.isSupported() || !zones.names(QStringLiteral("Battlefield"))) {
        // The standalone AddColor reader works on the battlefield; the AffectedZone loop reports other zones.
        result.unsupported.append(QStringLiteral("zone:Continuous.AffectedZone.") + zones.text());
    }
    // #2302: the server's colour walk (applyColorStatics / parseAddColorStatic) hosts AddColor$ from the battlefield
    // only; a line hosted anywhere else would be reported automated and change nothing.
    if (ability.has(QStringLiteral("EffectZone")) &&
        ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield")) {
        result.unsupported.append(QStringLiteral("zone:Continuous.EffectZone.") +
                                  ability.param(QStringLiteral("EffectZone")).trimmed());
    }
    if (ability.has(QStringLiteral("AffectedDefined"))) {
        continuousAffectedSelector(ability, result.unsupported);
    } else if (!ability.has(QStringLiteral("Affected"))) {
        result.unsupported.append(QStringLiteral("static:Continuous.no-Affected"));
    }
    const StaticCondition condition = StaticCondition::parse(ability);
    if (condition.conditional) {
        if (!condition.isSupported()) {
            result.unsupported.append(condition.reasons);
        } else {
            result.unsupported.append(condition.unmeasurable(svars));
        }
    }
    result.unsupported.removeDuplicates();
    return result;
}

/// KEY-GATE: the parsers checkContinuous runs each return an empty result unless the line carries their own key.
/// Reading the keys once lets a line that carries none of them skip the call (and its result copy) entirely. The
/// gate only ever mirrors a parser's own first guard, so it cannot change a result (continuous_gate_test).
struct ContinuousKeys
{
    bool pt = false;
    bool setColor = false;
    bool addKeyword = false;
    bool addHiddenKeyword = false;
    bool handSize = false;
    bool vote = false;
    bool setName = false;
    bool removeKeyword = false;
    bool dontUntap = false;
    bool goad = false;
    bool removeAllAbilities = false;
    bool blockCount = false;
    bool gains = false;
    bool abilityGrant = false;
    bool typeGrant = false;

    static ContinuousKeys of(const ScriptAbility &ability)
    {
        const auto has = [&ability](const char *key) { return ability.has(QLatin1String(key)); };
        ContinuousKeys keys;
        keys.pt = has("AddPower") || has("AddToughness") || has("SetPower") || has("SetToughness");
        keys.setColor = has("SetColor");
        keys.addKeyword = has("AddKeyword");
        keys.addHiddenKeyword = has("AddHiddenKeyword");
        keys.handSize = has("SetMaxHandSize") || has("RaiseMaxHandSize");
        keys.vote = has("AdditionalVote") || has("AdditionalOptionalVote");
        keys.setName = has("SetName");
        keys.removeKeyword = has("RemoveKeyword") || has("CantHaveKeyword");
        keys.dontUntap = has("DontUntap");
        keys.goad = has("Goad");
        keys.removeAllAbilities = has("RemoveAllAbilities");
        keys.blockCount = has("CanBlockAmount") || has("CanBlockAny");
        keys.gains = has("GainsAbilitiesOf") || has("GainsAbilitiesOfDefined") || has("GainsTriggerAbsOf");
        keys.abilityGrant = has("AddAbility") || has("AddTrigger") || has("AddStaticAbility") ||
                            has("AddReplacementEffect") || has("AddReplacementEffects") || has("AddSVar");
        keys.typeGrant = TypeGrant::isOn(ability);
        return keys;
    }
};

template <class T, class F> T gated(bool on, F &&parse)
{
    return on ? parse() : T{};
}

} // namespace

/// Mode$ Continuous: additive and characteristic-defining P/T, keyword and type grants.
void checkContinuous(const CardFace &face,
                     const ScriptAbility &ability,
                     QStringList &reasons,
                     QStringList *manualReasons)
{
    const ContinuousKeys keys = ContinuousKeys::of(ability);
    // SEARCH-CONTROL: `Affected$ Opponent | ControlOpponentsSearchingLibrary$ You` (Opposition Agent). The server reads
    // it when a player searches their own library (Server_Game::searchControllerOf); nothing else is on the line.
    if (ability.has(QStringLiteral("ControlOpponentsSearchingLibrary"))) {
        const QString affected = ability.param(QStringLiteral("Affected")).trimmed();
        const bool affectedOk = affected == QLatin1String("Opponent") || affected == QLatin1String("Player.Opponent");
        if (ability.param(QStringLiteral("ControlOpponentsSearchingLibrary")).trimmed() != QLatin1String("You") ||
            !affectedOk) {
            reasons.append(QStringLiteral("static-param:Continuous.ControlOpponentsSearchingLibrary"));
        }
        static const QSet<QString> plain = {
            "Mode", "Description", "Secondary", "Affected", "ControlOpponentsSearchingLibrary", "EffectZone"};
        for (const auto &[key, value] : ability.params) {
            Q_UNUSED(value);
            if (!plain.contains(key) && !isIgnoredParam(key)) {
                reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
        if (ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed() !=
            QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("zone:Continuous.EffectZone"));
        }
        return;
    }
    // SEARCH-RESTRICT: LibrarySearchStatic reads the whole line; the server applies it to library searches.
    if (keys.addKeyword) {
        if (const LibrarySearchStatic search = LibrarySearchStatic::parse(ability); search.present) {
            reasons.append(search.reasons);
            return;
        }
    }
    // Additive P/T, and a card's own characteristic-defining P/T: anything else in a continuous effect
    // (keywords, types, setting base P/T for other cards, conditions) is a different layer or needs
    // state the server does not have yet.
    const PtStatic pt = gated<PtStatic>(keys.pt, [&] { return PtStatic::parse(ability, face.svars); });
    const bool cda = pt.kind == PtStatic::Cda;
    // SET-PT-STATION: a static that sets another card's base P/T (layer 7b) reads its keys like one that adds to it.
    const bool ptOnOthers = (pt.kind == PtStatic::Additive || pt.kind == PtStatic::Set) && !pt.defining;
    // SET-COLOR-STATIC: `SetColor$` is layer 5; the server applies it in factsOf (colorStaticsOf).
    const ColorStatic color =
        gated<ColorStatic>(keys.setColor, [&] { return ColorStatic::parse(ability, face.svars); });
    const bool colorOk = color.supported() && color.hostZoneReason.isEmpty();
    const bool hasAddColor = ability.has(QStringLiteral("AddColor"));
    // PLAYER-UNTAP-ADJUST: `Affected$ You|Player|Player.Opponent | AddKeyword$ UntapAdjust:<sel>:<n>` is read by
    // the server's untap step.
    const PlayerUntapAdjust untapAdjust =
        gated<PlayerUntapAdjust>(keys.addKeyword, [&] { return PlayerUntapAdjust::parse(ability); });
    // HAND-SIZE: `Affected$ You|Player|Opponent | SetMaxHandSize$ ...` is applied during cleanup. checkHandSize
    // claims a line it can read; on this path it refused it, so its own reasons below say what is wrong.
    const HandSizeStatic handSize =
        gated<HandSizeStatic>(keys.handSize, [&] { return HandSizeStatic::parse(ability, face.svars); });
    const bool hasHandSize = handSize.kind != HandSizeStatic::None;
    // ADDITIONAL-VOTE: `Affected$ You | AdditionalVote$ N` is read by the Vote splice (server_vote_extra.h).
    const VoteStatic voteStatic = gated<VoteStatic>(keys.vote, [&] { return VoteStatic::parse(ability); });
    const bool untapKeyword = untapAdjust.supported() && !ability.has(QStringLiteral("AddPower")) &&
                              !ability.has(QStringLiteral("AddToughness"));
    // A pure keyword grant (no P/T in the same line) the server evaluates from the board each call.
    const KeywordGrant grant =
        gated<KeywordGrant>(keys.addKeyword, [&] { return KeywordGrant::parse(ability, face.svars, true); });
    if (manualReasons) {
        for (const QString &why : grant.manualReasons) {
            if (!manualReasons->contains(why)) {
                manualReasons->append(why);
            }
        }
    }
    // A keyword grant may share its line with additive P/T ("gets +1/+1 and has flying"); PtStatic judges that half.
    bool grantOk = grant.supported() && (pt.kind == PtStatic::None || (ptOnOthers && pt.reasons.isEmpty()));
    for (const QString &keyword : grant.keywords) {
        // SHARED-KEYWORDS: a bare `Landwalk` in a shared grant means each landwalk of the source cards.
        if (grant.shared && keyword.trimmed() == QLatin1String("Landwalk")) {
            continue;
        }
        const bool manualKeyword = grant.manualReasons.contains(QStringLiteral("granted-kw-manual:") +
                                                                keyword.section(QLatin1Char(':'), 0, 0).trimmed());
        if (!manualKeyword && !isGrantableKeyword(keyword, face.svars) &&
            !isYourChosenNameProtection(ability, keyword) && !isDefinedManaValueProtection(ability, keyword) &&
            !(isOwnChosenValueProtection(ability, keyword, face.svars) && EtbChooseSpec::parse(face).isReadable())) {
            grantOk = false;
            if (grant.supported()) {
                reasons.append(QStringLiteral("keyword:") + keyword);
            }
        }
    }
    if (grant.present && !grant.supported() && !untapKeyword) {
        for (const QString &why : grant.unsupported) {
            if (!why.startsWith(QLatin1String("valid:"))) { // the Affected$ loop below reports those
                reasons.append(why);
            }
        }
    }
    // NAME-STATIC: `SetName$` is layer 3; the server applies it in nameInEffect.
    const NameStatic nameStatic = gated<NameStatic>(keys.setName, [&] { return NameStatic::parse(ability); });
    // CONT-REMOVE-KEYWORD: `RemoveKeyword$ Trample` on a line of its own (KeywordRemoval refuses any other key);
    // combatKeywordsOf drops the keyword from the affected permanents.
    const KeywordRemoval removal =
        gated<KeywordRemoval>(keys.removeKeyword, [&] { return KeywordRemoval::parse(ability); });
    bool removalOk = removal.supported();
    for (const QString &keyword : removal.keywords + removal.cantHave) {
        if (!isGrantableKeyword(keyword, face.svars)) {
            removalOk = false;
            if (removal.supported()) {
                reasons.append(QStringLiteral("keyword:") + keyword);
            }
        }
    }
    if (removal.present && !removal.supported()) {
        for (const QString &why : removal.unsupported) {
            if (!why.startsWith(QLatin1String("valid:")) &&
                !reasons.contains(why)) { // the Affected$ loop reports those
                reasons.append(why);
            }
        }
    }
    // ZONE-KEYWORDS: `AffectedZone$ Hand | AddKeyword$ Cycling:<cost>` is read by the server's cycling check, and
    // `AddKeyword$ Miracle:<cost>` by its draw offer (KW-MIRACLE).
    const ZoneKeywordGrant zoneGrant = gated<ZoneKeywordGrant>(
        keys.addKeyword || keys.addHiddenKeyword, [&] { return ZoneKeywordGrant::parse(ability, face.svars); });
    // PLOT-ZONE: `AffectedZone$ Library | AddKeyword$ Plot:CardManaCost` is read by the plot special action.
    const LibraryPlotGrant libraryPlot =
        gated<LibraryPlotGrant>(keys.addKeyword, [&] { return LibraryPlotGrant::parse(ability); });
    if (libraryPlot.present && !libraryPlot.isSupported()) {
        reasons.append(libraryPlot.reasons);
    }
    if (zoneGrant.present && !zoneGrant.supported()) {
        for (const QString &why : zoneGrant.unsupported) {
            if (why.startsWith(QLatin1String("zone-keyword:"))) {
                reasons.append(why);
            }
        }
    }
    // UNTAP-HOLD: `AddHiddenKeyword$ This card doesn't untap during your next untap step.` (or `DontUntap$ True`)
    // is read by the untap step (Server_Game::holdUntapRestricted).
    const UntapHoldStatic hold = gated<UntapHoldStatic>(keys.addHiddenKeyword || keys.dontUntap,
                                                        [&] { return UntapHoldStatic::parse(ability, face.svars); });
    if (hold.present && !hold.isSupported()) {
        for (const QString &why : hold.reasons) {
            if (!reasons.contains(why)) {
                reasons.append(why);
            }
        }
    }
    // GOAD-STATIC: `Goad$ True` is read by the combat checks; anything else on the line is judged by its own reader.
    const GoadStatic goad = gated<GoadStatic>(keys.goad, [&] { return GoadStatic::parse(ability, face.svars); });
    if (goad.present && !goad.supported()) {
        for (const QString &why : goad.unsupported) {
            if (!why.startsWith(QLatin1String("valid:")) &&
                !reasons.contains(why)) { // the Affected$ loop reports those
                reasons.append(why);
            }
        }
    }
    // LOSE-ABILITIES: `RemoveAllAbilities$ True` removes abilities in layer 6.
    const LoseAbilitiesStatic loseAbilities = gated<LoseAbilitiesStatic>(
        keys.removeAllAbilities, [&] { return LoseAbilitiesStatic::parse(ability, face.svars, true); });
    if (loseAbilities.present && !loseAbilities.supported()) {
        for (const QString &why : loseAbilities.unsupported) {
            if (!why.startsWith(QLatin1String("valid:")) &&
                why != QLatin1String("static-param:Continuous.EffectZone") &&
                !reasons.contains(why)) { // Affected$ and EffectZone loops report those
                reasons.append(why);
            }
        }
    }
    // CanBlockAmount$ / CanBlockAny$: the server reads these when blockers are declared.
    const BlockCountGrant block =
        gated<BlockCountGrant>(keys.blockCount, [&] { return BlockCountGrant::parse(ability, face.svars); });
    const bool blockOk = block.supported() && (pt.kind == PtStatic::None || (ptOnOthers && pt.reasons.isEmpty())) &&
                         (!grant.present || grantOk);
    // GRANTED-ABILITIES: AddAbility$ / AddTrigger$ / AddStaticAbility$ / AddSVar$ are parsed. The server runs the
    // grants below (mana, triggers, activated abilities, AI hints, and statics for keywords and P/T: GRANT-STATIC);
    // every other grant keeps reporting its legacy reason.
    const AbilityGrant abilityGrant =
        gated<AbilityGrant>(keys.abilityGrant, [&] { return AbilityGrant::parse(ability, face); });
    // CONT-GRANTS-2: a grant of AI-hint SVars only changes nothing; a mixed grant runs when each reader runs its part.
    const bool abilityGrantRuns =
        abilityGrant.hintOnly ||
        (abilityGrant.supported() &&
         (kAbilityGrantsRun || (kManaGrantsRun && abilityGrant.manaOnly) ||
          (kTriggerGrantsRun && abilityGrant.triggerOnly) || (kActivatedGrantsRun && abilityGrant.activatedOnly) ||
          (kManaGrantsRun && kTriggerGrantsRun && kActivatedGrantsRun && abilityGrant.runs)));
    // GRANTED-ABILITIES-REST: `GainsAbilitiesOf$` ("has all activated abilities of ..."). Each key the gain reads is
    // judged by its own reason; a key it cannot read names that key (or the property that refused it).
    const GainedAbilities gains =
        gated<GainedAbilities>(keys.gains, [&] { return GainedAbilities::parse(ability, face); });
    const bool gainsRun = gains.supported();
    // CONT-GRANTS-3: `AffectedDefined$ Enchanted | GainControl$ You` is run by the server.
    const bool controlRuns =
        ability.has(QStringLiteral("GainControl")) && controlStaticRuns(ControlSpec::parse(ability));
    const TypeGrant crossZoneGrant =
        gated<TypeGrant>(keys.typeGrant, [&] { return TypeGrant::parse(ability, face.svars, true); });
    // A type change whose AffectedZone$ names other zones is applied there by the server's cross-zone reader.
    const bool crossZoneType = crossZoneGrant.supported();
    TypeGrant typeGrant = crossZoneGrant.zones.names(QStringLiteral("Battlefield")) ? crossZoneGrant : TypeGrant{};
    // CONT-BECOMES: one line may change several layers at once ("is a colorless land with '{T}: Add {C}' and loses all
    // other card types and abilities"). A granted ability the server runs is AbilityGrant's key, not a reason to
    // refuse the type grant: each reader applies its own layer in order.
    if (abilityGrantRuns) {
        for (const char *key : {"AddAbility", "AddTrigger", "AddSVar", "AddStaticAbility"}) {
            settle(typeGrant.unsupported, RefusalReason::param(QStringLiteral("Continuous"), QLatin1String(key)));
        }
    }
    // CONT-MIXED-LAYERS: AddColor$ is read on its own terms even when the line also changes P/T, types or
    // keywords: each layer applies independently ("gets -1/-1 and is a black Zombie"). A characteristic-defining
    // or land-play line is not a colour change of this kind.
    const bool addColorRead = hasAddColor && !color.present && !ability.has(QStringLiteral("CharacteristicDefining")) &&
                              !ability.has(QStringLiteral("AdjustLandPlays"));
    const AddColorSpec addColor = addColorRead ? parseAddColor(ability, face.svars) : AddColorSpec{};
    const bool addColorOk = addColor.supported();
    // GATE-OWNERSHIP: the gate parameters (Condition$, CheckSVar$/SVarCompare$, IsPresent$/PresentCompare$/
    // PresentZone$) belong to StaticCondition. A reader that applies the line also evaluates its gate, so when the
    // condition is measurable and one of those readers is on the line, the gate is not the line's blocker: the
    // reader's other reasons are. Without such a reader the gate stays named, because nothing would enforce it.
    const StaticCondition condition = StaticCondition::parse(ability);
    const bool conditionOk = !condition.conditional || condition.measurable(face.svars);
    // The granted-abilities walk reads a gate on any Add* line, whatever zone hosts it (the granted mana / activated
    // / static / replacement readers call walk.gate); AbilityGrant itself only takes battlefield-hosted ones.
    const bool grantedAbilities =
        ability.has(QStringLiteral("AddAbility")) || ability.has(QStringLiteral("AddTrigger")) ||
        ability.has(QStringLiteral("AddStaticAbility")) || ability.has(QStringLiteral("AddReplacementEffect")) ||
        ability.has(QStringLiteral("AddReplacementEffects"));
    const bool gateReader = pt.kind != PtStatic::None || color.present || grant.present ||
                            (zoneGrant.present && zoneGrant.stack) || grantedAbilities || goad.present ||
                            loseAbilities.present || typeGrant.present || hold.present || block.present ||
                            addColor.present;
    static const QSet<QString> allowed = {"Affected", "AffectedZone", "AddPower", "AddToughness"};
    // The generic AffectedDefined / AddKeyword reasons only stand when nothing more specific explains the refusal:
    // a readable AffectedDefined or a keyword grant that fails for another key is that key's problem.
    const qsizetype reasonsBefore = reasons.size();
    bool genericAffectedDefined = false;
    bool genericAddKeyword = false;
    bool genericAddType = false;
    // CONT-GRANTS: `RemoveLandTypes$ True` beside AddType$ (Blood Moon, "enchanted land is an Island"): the server
    // drops the land subtypes (and the intrinsic mana abilities with them) before adding the grant's types.
    const bool removesLandTypes = typeGrant.present && TypeGrant::removesLandTypesOf(ability) &&
                                  typeGrant.unsupported.contains(QStringLiteral("param:Continuous.RemoveLandTypes"));
    if (removesLandTypes) {
        settle(typeGrant.unsupported,
               RefusalReason::param(QStringLiteral("Continuous"), QStringLiteral("RemoveLandTypes")));
    }
    static const QSet<QString> cdaKeys = {"CharacteristicDefining", "EffectZone", "SetPower", "SetToughness"};
    // PLAYER-HEXPROOF: `Affected$ You | AddKeyword$ Hexproof|Shroud|Protection:...` gives the controller the keyword;
    // the server reads it where a player is targeted (server_cant_target.cpp). `You` is a player, not a card selector,
    // so it is not a `valid:` reason here. Only a line whose Affected$ is just `You` is read this way: a mixed line
    // would also grant the keyword to permanents, which KeywordGrant judges.
    const PlayerKeywordStatic playerKeyword =
        gated<PlayerKeywordStatic>(keys.addKeyword, [&] { return PlayerKeywordStatic::parse(ability); });
    const bool youKeyword = playerKeyword.supported() &&
                            ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("You") &&
                            !ability.has(QStringLiteral("AddPower")) && !ability.has(QStringLiteral("AddToughness"));
    // PLAYER-HAND-KEYWORD: `Affected$ You | AddKeyword$ PayLifeInsteadOf:B` (K'rrik): the keyword is shown and the
    // players apply the alternative payment by hand, the way a granted copy on a card is (keyword_grant.cpp). `You`
    // is a player, not a card selector, so it is not a `valid:` reason.
    // Every '&'-separated keyword must be a PayLifeInsteadOf:<mana>; the host zone is the battlefield or command zone
    // and a gate must be measurable, as PlayerKeywordStatic::parse requires.
    bool handKeywordsOk = true;
    for (const QString &raw : ability.param(QStringLiteral("AddKeyword")).split(QLatin1Char('&'))) {
        const QString keyword = raw.trimmed();
        handKeywordsOk = handKeywordsOk && keyword.startsWith(QLatin1String("PayLifeInsteadOf:")) &&
                         !keyword.section(QLatin1Char(':'), 1).trimmed().isEmpty();
    }
    const QString handZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    const bool youHandKeyword =
        !youKeyword && ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("You") && handKeywordsOk &&
        (handZone == QLatin1String("Battlefield") || handZone == QLatin1String("Command")) && conditionOk &&
        !ability.has(QStringLiteral("AddPower")) && !ability.has(QStringLiteral("AddToughness"));
    // PLAYER-KEYWORD-MIXED: `Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof` also grants the keyword to
    // permanents; KeywordGrant judges those, so the Affected$ check below sees only the permanent parts.
    const QString affectedParam = ability.param(QStringLiteral("Affected")).trimmed();
    const bool mixedYouKeyword = playerKeyword.supported() && !youKeyword && grant.supported() &&
                                 !ability.has(QStringLiteral("AffectedDefined")) &&
                                 affectedParam.contains(QLatin1Char(','));
    // CDA-EXCLUDE-ZONE: `CharacteristicDefining$ True | ExcludeZone$ Battlefield | Affected$ Card.Self | AddType$ ...`
    // (Grist, the Hunger Tide) never works on the battlefield. The cross-zone type reader applies its types in every
    // other zone; a base P/T there is not tracked (a card outside the battlefield shows no live P/T), so a plain
    // number is accepted and a count stays refused.
    bool excludedCda = false;
    if (ability.param(QStringLiteral("CharacteristicDefining")).trimmed() == QLatin1String("True") &&
        ability.has(QStringLiteral("ExcludeZone")) && ability.has(QStringLiteral("AddType")) &&
        ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("Card.Self") &&
        !AffectedZones::parse(ability).names(QStringLiteral("Battlefield")) && crossZoneType) {
        static const QSet<QString> excludedKeys = {
            "CharacteristicDefining", "ExcludeZone", "Affected", "AddType", "SetPower", "SetToughness", "Description"};
        excludedCda = true;
        for (const auto &[key, value] : ability.params) {
            bool number = true;
            if (key == QLatin1String("SetPower") || key == QLatin1String("SetToughness")) {
                value.trimmed().toInt(&number);
            }
            excludedCda = excludedCda && number && (excludedKeys.contains(key) || isIgnoredParam(key));
        }
    }
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || excludedCda) {
            continue;
        }
        if (hasHandSize && (key == QLatin1String("Affected") || key == QLatin1String("EffectZone") ||
                            key == QLatin1String("SetMaxHandSize") || key == QLatin1String("RaiseMaxHandSize"))) {
            continue; // HandSizeStatic has judged these
        }
        if (voteStatic.present &&
            (key == QLatin1String("Affected") || key == QLatin1String("EffectZone") ||
             key == QLatin1String("AdditionalVote") || key == QLatin1String("AdditionalOptionalVote"))) {
            continue; // VoteStatic has judged these
        }
        if (untapKeyword && (key == QLatin1String("Affected") || key == QLatin1String("AddKeyword") ||
                             key == QLatin1String("EffectZone") || StaticCondition::isGateKey(key, ability))) {
            continue; // PlayerUntapAdjust has read these
        }
        // AG1: `Secondary$ True` on the outer line is a text marker; AddSVar$ is an AI hint that never refuses a line.
        // R6b: `LockInText$ True` is the same kind of marker for a modal line's text.
        if (((key == QLatin1String("Secondary") || key == QLatin1String("LockInText")) &&
             value.trimmed() == QLatin1String("True")) ||
            key == QLatin1String("AddSVar")) {
            continue;
        }
        if (youHandKeyword && (key == QLatin1String("Affected") || key == QLatin1String("AddKeyword") ||
                               key == QLatin1String("EffectZone") || StaticCondition::isGateKey(key, ability))) {
            continue; // the players apply the payment by hand
        }
        if (youKeyword && (key == QLatin1String("Affected") || key == QLatin1String("AddKeyword") ||
                           key == QLatin1String("EffectZone") || StaticCondition::isGateKey(key, ability))) {
            continue; // PlayerKeywordStatic has read these
        }
        if (key == QLatin1String("Affected")) {
            if (pt.defining && value.trimmed() != QLatin1String("Card.Self")) {
                reasons.append(QStringLiteral("cda:param.Affected"));
            }
            // A player word names the player a land-play static changes; it is not a card selector.
            if (ability.has(QStringLiteral("AdjustLandPlays")) &&
                ValidSelector::parsePlayerWord(value) != ValidSelector::PlayerWord::None) {
                continue;
            }
            const QString selector = mixedYouKeyword && !PlayerKeywordStatic::permanentPartsOf(value).isEmpty()
                                         ? PlayerKeywordStatic::permanentPartsOf(value)
                                         : value;
            // COMBAT-REFS: a battlefield keyword grant is matched with the source's combat relations filled, so
            // blockingSource / blockedBySource are not a reason there.
            const bool combatAffected = grant.present && grant.zones.names(QStringLiteral("Battlefield"));
            // `Creature.attacking ChosenPlayer`: a P/T static reads the attack's defender from the combat state and
            // the chosen player from its source card (PtStatic::parse reads the same selector the same way).
            // Goad$ and RemoveAllAbilities$ skip valid: reasons in their own readers, so a line carrying either (or an
            // unsupported P/T line) keeps the refusal here.
            const bool attackingAffected = ptOnOthers && !goad.present && !loseAbilities.present;
            for (const QString &part : ValidSelector::parse(selector, {.allowCombatRefs = combatAffected,
                                                                       .allowAttackingRefs = attackingAffected})
                                           .unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
        } else if (key == QLatin1String("RemoveKeyword")) {
            if (!removalOk) {
                reasons.append(QStringLiteral("static-param:Continuous.RemoveKeyword")); // reasons above say why
            }
        } else if (key == QLatin1String("CantHaveKeyword")) {
            // CANT-HAVE-KEYWORD: the keyword walk applies it after every grant (Archetype of Aggression).
            if (!removalOk) {
                reasons.append(QStringLiteral("static-param:Continuous.CantHaveKeyword"));
            }
        } else if (key == QLatin1String("TopCardOfLibraryIs")) {
            // TOP-CARD-GATE: KeywordGrant, PtStatic and GainedAbilities read it from the controller's live top card.
            if (!grant.hasTopCard && !pt.hasTopCard && !gains.hasTopCard && !abilityGrant.hasTopCard) {
                reasons.append(attributedParamReason(ability.api, QStringLiteral("param:TopCardOfLibraryIs")));
            }
        } else if (key == QLatin1String("SharedKeywordsZone") || key == QLatin1String("SharedRestrictions")) {
            // SHARED-KEYWORDS: KeywordGrant reads these with the grant's keywords.
            if (!grant.shared) {
                reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        } else if (removalOk && (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone"))) {
            continue; // KeywordRemoval has read the affected set and the zone
        } else if (gains.present && (GainedAbilities::ownsKey(key) || StaticCondition::isGateKey(key, ability))) {
            // GRANTED-ABILITIES-REST: the gain has read this key, or names why it could not. A key it did not read
            // keeps the reason of the property that refused it, or its own name when there is none.
            const auto unread = gains.unreadKeys.constFind(key);
            if (unread != gains.unreadKeys.cend()) {
                if (unread->isEmpty()) {
                    reasons.append(QStringLiteral("static-param:Continuous.") + key);
                } else {
                    for (const QString &why : *unread) {
                        if (!reasons.contains(why)) {
                            reasons.append(why);
                        }
                    }
                }
            }
        } else if (gainsRun) {
            continue; // GainedAbilities has read the whole line; the reasons above are the Affected$ selector's
        } else if (key == QLatin1String("AddColor") && addColor.present) {
            if (!addColorOk) {
                for (const QString &why : addColor.unsupported) {
                    if (!why.startsWith(QLatin1String("zone:Continuous.AffectedZone.")) &&
                        why != QLatin1String("static-param:Continuous.EffectZone")) {
                        reasons.append(why);
                    }
                }
            }
            continue;
        } else if (addColorOk && (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone"))) {
            continue;
        } else if (key == QLatin1String("SetColor")) {
            if (!colorOk) {
                reasons.append(color.unsupported);
                if (!color.hostZoneReason.isEmpty()) {
                    reasons.append(color.hostZoneReason);
                }
            }
            continue;
        } else if (colorOk && pt.kind == PtStatic::None &&
                   (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone") ||
                    key == QLatin1String("CharacteristicDefining")) &&
                   !grant.present && !typeGrant.present && !abilityGrant.present && !block.present) {
            continue; // ColorStatic has read the affected set, the zone and the CDA flag
        } else if (nameStatic.supported &&
                   (key == QLatin1String("SetName") || key == QLatin1String("AffectedDefined") ||
                    key == QLatin1String("EffectZone"))) {
            continue; // NameStatic has read the name, the affected set and the zone
        } else if (grantOk && key == QLatin1String("KeywordDefined")) {
            continue; // KeywordGrant has read it with the keyword
        } else if (key == QLatin1String("Goad")) {
            continue; // judged above
        } else if (goad.supported() && !pt.defining &&
                   (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone"))) {
            continue; // GoadStatic has read the affected set and the zone
        } else if (key == QLatin1String("RemoveAllAbilities")) {
            continue; // judged above
        } else if (key == QLatin1String("CharacteristicDefining") &&
                   (color.present || grant.present || typeGrant.present || abilityGrant.present ||
                    loseAbilities.present || goad.present || block.present || zoneGrant.present || hold.present ||
                    pt.kind != PtStatic::None)) {
            // CDA-MARKER: the flag says the line defines a characteristic (AffectedZones reads a CDA as every zone).
            // It changes nothing by itself: the reader of each layer on the line judges its own keys, and its reasons
            // name the real blocker.
            continue;
        } else if (loseAbilities.supported() && !pt.defining &&
                   (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone") ||
                    key == QLatin1String("Secondary"))) {
            continue; // LoseAbilitiesStatic has read the affected set and the zone
        } else if (controlRuns && (key == QLatin1String("GainControl") || key == QLatin1String("AffectedDefined"))) {
            continue; // CONT-GRANTS-3: the server moves the enchanted permanent (Server_ControlStatics)
        } else if (zoneGrant.supported() &&
                   (key == QLatin1String("AddKeyword") || key == QLatin1String("AffectedZone") ||
                    key == QLatin1String("EffectZone") ||
                    (zoneGrant.graveyard && key == QLatin1String("AddHiddenKeyword")))) {
            continue; // ZoneKeywordGrant has checked these
        } else if (grantOk && (key == QLatin1String("AddKeyword") || key == QLatin1String("AffectedDefined") ||
                               key == QLatin1String("EffectZone"))) {
            continue; // KeywordGrant has checked these
        } else if (blockOk && (key == QLatin1String("CanBlockAmount") || key == QLatin1String("CanBlockAny") ||
                               key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone") ||
                               key == QLatin1String("Condition") || key == QLatin1String("CheckSVar") ||
                               key == QLatin1String("SVarCompare") || key == QLatin1String("IsPresent") ||
                               key == QLatin1String("PresentCompare") || key == QLatin1String("PresentZone"))) {
            continue; // BlockCountGrant has checked these
        } else if (abilityGrantRuns &&
                   (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone"))) {
            continue; // AbilityGrant has read the affected set (continuousAffectedSelector) and the zone
        } else if (pt.kind == PtStatic::None && !grant.present && typeGrant.supported() &&
                   (key == QLatin1String("AffectedDefined") || key == QLatin1String("EffectZone") ||
                    key == QLatin1String("Secondary"))) {
            continue; // TypeGrant has read the affected set and the zone; Secondary$ only hides the line's text
        } else if (key == QLatin1String("AffectedDefined")) {
            // Self, Enchanted, Equipped or AttachedBy Self (PtStatic reads them) on a static that adds to P/T.
            if (!ptOnOthers) {
                QStringList why;
                continuousAffectedSelector(ability, why);
                reasons.append(why);
                genericAffectedDefined = why.isEmpty();
            }
        } else if (key == QLatin1String("AddAllCreatureTypes")) {
            // CONT-GRANTS-4: TypeGrant reads it (the affected creature is every creature type). A defining static
            // changes types in an earlier layer, so it stays out; P/T and keywords judge their own part.
            if (!typeGrant.present) {
                continue; // a static on another zone: judged by AffectedZone above
            }
            if (!typeGrant.supported() || pt.defining) {
                reasons.append(QStringLiteral("static-param:Continuous.AddAllCreatureTypes"));
            }
        } else if (key == QLatin1String("AddType")) {
            // A plain type grant the server reads (grantedTypesOf), alone or beside P/T and keywords.
            if (!typeGrant.present) {
                continue; // a static on another zone: judged by AffectedZone above
            }
            // A CDA marker on the P/T half is no reason to refuse the type grant: the server applies the
            // layer-4 change like any other (the marker only says the P/T half defines the card's own P/T).
            if (!typeGrant.supported()) {
                bool named = false;
                for (const QString &why : typeGrant.unsupported) {
                    if (why.startsWith(QLatin1String("type:")) || why.startsWith(QLatin1String("valid:")) ||
                        why.startsWith(QLatin1String("affected:"))) {
                        reasons.append(why);
                        named = true;
                    }
                }
                genericAddType = !named;
            }
        } else if (abilityGrantRuns &&
                   (key == QLatin1String("AddAbility") || key == QLatin1String("AddTrigger") ||
                    key == QLatin1String("AddStaticAbility") || key == QLatin1String("AddSVar") ||
                    key == QLatin1String("AddReplacementEffect") || key == QLatin1String("AddReplacementEffects"))) {
            continue; // AbilityGrant has checked these
        } else if (key == QLatin1String("AddAbility")) {
            if (abilityGrant.abilitiesRun) {
                continue; // T5b-CONT-ADDABILITY: each granted line is run; the reasons above are the other keys'
            }
            // The server does not run abilities a static grants: name the granted ability's kind.
            const QString name = ability.param(QStringLiteral("AddAbility")).trimmed();
            const ScriptAbility granted = ScriptAbility::parse(face.svars.value(name));
            reasons.append(QStringLiteral("static-param:Continuous.AddAbility") +
                           (granted.isValid() ? QStringLiteral(".") + granted.api : QString()));
        } else if (key == QLatin1String("AddKeyword")) {
            // A refused grant: grant.unsupported or the other keys say why. A grant the keyword reader took is
            // read even when a P/T reader on the same line defines the card's own P/T.
            genericAddKeyword = !grant.supported() && !libraryPlot.isSupported();
        } else if (key == QLatin1String("AffectedZone")) {
            // ZONE-CLAIM: this reason names only the zones no reader on the line walks. A reader that owns a zone is
            // judged by its own reasons (an unread keyword, a parameter it cannot take), so it claims its zone even
            // when it refuses the line; the tag is left for zones with no reader at all.
            const AffectedZones zones = AffectedZones::parse(ability);
            if (!zones.isSupported()) {
                reasons.append(QStringLiteral("zone:Continuous.AffectedZone.") + zones.text());
            } else {
                bool everyZone = crossZoneType; // the cross-zone type reader works on a card in any named zone
                // The default zone is never the blocker: a line is applied on the battlefield by its readers.
                QSet<QString> claimed = {QStringLiteral("Battlefield")};
                if (loseAbilities.supported() && loseAbilities.zones.names(QStringLiteral("Graveyard"))) {
                    // The ability-loss walk strips a card in a graveyard of its abilities (Yixlid Jailer).
                    claimed.insert(QStringLiteral("Graveyard"));
                }
                if (zoneGrant.present) {
                    // The zone keyword reader takes Hand / Stack / Graveyard lines; a keyword it cannot run is
                    // already its own `zone-keyword:<K>` reason.
                    const bool keywordsOnly =
                        std::all_of(zoneGrant.unsupported.cbegin(), zoneGrant.unsupported.cend(),
                                    [](const QString &why) { return why.startsWith(QLatin1String("zone-keyword:")); });
                    if (keywordsOnly) {
                        claimed.unite({QStringLiteral("Hand"), QStringLiteral("Stack"), QStringLiteral("Graveyard")});
                    }
                }
                // A colour line is applied in every zone it names (the colour walk judges the card's own zone), but
                // P/T is not: a line that also changes P/T keeps the non-battlefield zones refused.
                const bool ptKeys =
                    ability.has(QStringLiteral("AddPower")) || ability.has(QStringLiteral("AddToughness")) ||
                    ability.has(QStringLiteral("SetPower")) || ability.has(QStringLiteral("SetToughness"));
                if (!ptKeys && (color.present || hasAddColor) && zones.names(QStringLiteral("Battlefield"))) {
                    everyZone = true;
                }
                if (libraryPlot.isSupported()) {
                    claimed.insert(QStringLiteral("Library"));
                }
                if (zones.all) {
                    // `All` is read by the cross-zone type reader and the colour walk, and a keyword grant is
                    // applied by the server's keyword walk in every zone it names.
                    if (!everyZone && !grant.present) {
                        reasons.append(QStringLiteral("zone:Continuous.AffectedZone.All"));
                    }
                } else {
                    QStringList unclaimed;
                    for (const QString &word : zones.words) {
                        if (!everyZone && !claimed.contains(word)) {
                            unclaimed.append(word);
                        }
                    }
                    const QString reason =
                        QStringLiteral("zone:Continuous.AffectedZone.") + unclaimed.join(QLatin1Char(','));
                    if (!unclaimed.isEmpty() && !reasons.contains(reason)) {
                        reasons.append(reason);
                    }
                }
            }
        } else if (pt.defining && key == QLatin1String("EffectZone")) {
            if (value.trimmed() != QLatin1String("All") && value.trimmed() != QLatin1String("Battlefield")) {
                reasons.append(QStringLiteral("zone:Continuous.EffectZone.") + value.trimmed());
            }
        } else if (pt.defining && (key == QLatin1String("AddPower") || key == QLatin1String("AddToughness"))) {
            reasons.append(QStringLiteral("cda:param.") + key); // a defining static can't also add
        } else if (pt.kind == PtStatic::Set &&
                   (key == QLatin1String("SetPower") || key == QLatin1String("SetToughness"))) {
            continue; // PtStatic has parsed the amounts (layer 7b)
        } else if (pt.defining && cdaKeys.contains(key)) {
            continue; // judged below, by whether the amounts parse
        } else if ((StaticCondition::isGateKey(key, ability) || key == QLatin1String("Station")) &&
                   ((gateReader && conditionOk) || (cda && pt.condition.isSupported()) ||
                    (colorOk && pt.kind == PtStatic::None) || addColorOk ||
                    (!pt.defining && (grantOk || (zoneGrant.supported() && (zoneGrant.stack || zoneGrant.graveyard)) ||
                                      abilityGrantRuns || goad.supported() || loseAbilities.supported() ||
                                      (ptOnOthers && pt.condition.isSupported()) ||
                                      (typeGrant.supported() && pt.kind == PtStatic::None))))) {
            continue; // the server measures this gate from the board (StaticCondition)
        } else if (TypeRemoval::isKey(key) && typeGrant.present) {
            // REMOVE-TYPES: TypeGrant reads the removals with the rest of the line, all or nothing. A
            // characteristic-defining line is no reason by itself: the type change is a layer-4 grant the server
            // applies like any other, while the CDA marker only says the P/T half defines the card's own P/T.
            if (!typeGrant.supported()) {
                for (const QString &why : typeGrant.unsupported) {
                    if (why.startsWith(QLatin1String("type:")) && !reasons.contains(why)) {
                        reasons.append(why);
                    }
                }
                reasons.append(QStringLiteral("static-param:Continuous.") + key);
            }
        } else if (key == QLatin1String("RemoveLandTypes") && removesLandTypes && typeGrant.unsupported.isEmpty() &&
                   !pt.defining) {
            // CONT-GRANTS: the server drops the land subtypes itself (grantedTypesOf); a pure removal has no types
            // for TypeGrant::supported(), so only its remaining reasons are checked here.
            continue;
        } else if (key == QLatin1String("EffectZone") &&
                   (value.trimmed() == QLatin1String("Battlefield") ||
                    (!pt.defining && pt.kind != PtStatic::None && pt.reasons.isEmpty() &&
                     value.trimmed() == QLatin1String("Command")))) {
            continue; // the default zone, or the command zone a hosted P/T static applies from
        } else if (hold.isSupported() &&
                   (key == QLatin1String("AddHiddenKeyword") || key == QLatin1String("DontUntap"))) {
            continue; // UNTAP-HOLD: UntapHoldStatic has read it
        } else if (key == QLatin1String("EffectZone") &&
                   reasons.contains(QStringLiteral("param:Continuous.EffectZone"))) {
            continue; // a reader already named the zone it cannot be hosted from
        } else if (key == QLatin1String("EffectZone") && effectZonesWalked(ability) &&
                   ability.has(QStringLiteral("AddAbility")) && !abilityGrant.abilitiesRun) {
            // The AddAbility$ key names the refused grant (whatever order the params come in, whatever zone the grant
            // reads from); a zone the walk hosts is no reason of its own.
            continue;
        } else if (key == QLatin1String("EffectZone") && effectZonesWalked(ability) && typeGrant.supported() &&
                   pt.kind == PtStatic::None && !pt.defining) {
            continue; // TypeGrant is applied from the zone the walk hosts it in
        } else if (!allowed.contains(key)) {
            reasons.append(pt.defining ? QStringLiteral("cda:param.") + key
                                       : QStringLiteral("static-param:Continuous.") + key);
        }
    }
    // A refused hand-size line names its own reason (the amount, the player) once; a `param:` reason belongs to
    // the key's reader in the loop above, so the key itself is named when that is all it has.
    if (hasHandSize) {
        bool named = false;
        for (const QString &why : handSize.reasons) {
            if (!why.startsWith(QLatin1String("param:"))) {
                reasons.append(why);
                named = true;
            }
        }
        if (!named) {
            reasons.append(QStringLiteral("static-param:Continuous.SetMaxHandSize"));
        }
    }
    if (voteStatic.present) {
        reasons.append(voteStatic.reasons);
    }
    reasons.append(pt.reasons);
    // AG1: a refused granted trigger or ability keeps its legacy reason and adds what its own line fails with.
    for (const QString &why : abilityGrant.unsupported) {
        if (why.startsWith(QLatin1String("granted:")) && !reasons.contains(why)) {
            reasons.append(why);
        }
    }
    // R2a2: a keyword the server cannot run already names itself (`keyword:<text>` or `zone-keyword:<text>`); the
    // generic AffectedDefined / AddKeyword reasons would only repeat that refusal, so the card's sole blocker stays
    // the specific keyword.
    const bool keywordNamed = std::any_of(reasons.cbegin(), reasons.cend(), [](const QString &why) {
        return why.startsWith(QLatin1String("keyword:")) || why.startsWith(QLatin1String("zone-keyword:")) ||
               why.startsWith(QLatin1String("granted-kw-manual:")) || why.startsWith(QLatin1String("pump-kw-manual:"));
    });
    if (reasons.size() == reasonsBefore && !keywordNamed) {
        if (genericAffectedDefined) {
            reasons.append(QStringLiteral("static-param:Continuous.AffectedDefined"));
        }
        if (genericAddKeyword) {
            reasons.append(QStringLiteral("static-param:Continuous.AddKeyword"));
        }
        if (genericAddType) {
            reasons.append(QStringLiteral("static-param:Continuous.AddType"));
        }
    }
    // A P/T static with no Affected$ can't say which cards it changes, unless it defines its own card.
    if (pt.kind != PtStatic::None && !pt.defining && !ability.has(QStringLiteral("Affected")) &&
        !ability.has(QStringLiteral("AffectedDefined"))) {
        reasons.append(QStringLiteral("static:Continuous.no-Affected"));
    }
    if (cda) {
        // The side a characteristic-defining static leaves alone comes from PT:, which must be a number.
        QString powerSide;
        QString toughnessSide;
        int unused = 0;
        const bool split = splitPT(face.pt, powerSide, toughnessSide);
        if (!pt.setsPower && !(split && parsePTSide(powerSide, unused))) {
            reasons.append(QStringLiteral("cda:no-base.power"));
        }
        if (!pt.setsToughness && !(split && parsePTSide(toughnessSide, unused))) {
            reasons.append(QStringLiteral("cda:no-base.toughness"));
        }
    }
}

} // namespace statics
} // namespace rules
