/** @file t8_834_effect_owner_and_immediatetrigger_test.cpp
 *  @brief Effect `EffectOwner$ RememberedOwner.Opponent` after a RepeatEach token (Zagorka) and an ImmediateTrigger
 *         that carries a stray `PresentZone$` beside `ConditionPresent$` (A-Sigil of Myrkul) are supported.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kZagorka =
    "Name:Zagorka, Mother of Sanctum\n"
    "ManaCost:1 G U R\n"
    "Types:Legendary Creature Human Peasant\n"
    "PT:4/2\n"
    "K:Vigilance\n"
    "K:Trample\n"
    "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigRepeatEach | "
    "TriggerDescription$ At the beginning of your end step, each player may create a tapped land token named Sanctum "
    "with \"{T}: Add one mana of any color.\" Each opponent who does can't attack you during their next turn.\n"
    "SVar:TrigRepeatEach:DB$ RepeatEach | RepeatSubAbility$ DBToken | RepeatPlayers$ Player | ChangeZoneTable$ True | "
    "RepeatOptionalForEachPlayer$ True | RepeatOptionalMessage$ Do you want to create a Sanctum? | SubAbility$ "
    "DBEffect\n"
    "SVar:DBToken:DB$ Token | AILogic$ AttackTaxLand | TokenScript$ sanctum | TokenTapped$ True | TokenOwner$ "
    "Player.IsRemembered | RememberTokens$ True\n"
    "SVar:DBEffect:DB$ Effect | EffectOwner$ RememberedOwner.Opponent | RememberObjects$ You | StaticAbilities$ "
    "STCantAttack | Duration$ UntilTheEndOfYourNextTurn | SubAbility$ DBCleanup\n"
    "SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ Player.IsRemembered | Description$ You "
    "can't attack remembered player during your next turn.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "Oracle:Vigilance, trample\\nAt the beginning of your end step, each player may create a tapped land token named "
    "Sanctum with \"{T}: Add one mana of any color.\" Each opponent who does can't attack you during their next "
    "turn.\n";

const char *kSigil =
    "Name:A-Sigil of Myrkul\n"
    "ManaCost:1 B\n"
    "Types:Enchantment\n"
    "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMill | "
    "TriggerDescription$ At the beginning of combat on your turn, mill a card. When you do, if there are four or more "
    "creature cards in your graveyard, put a +1/+1 counter on target creature you control and it gains deathtouch "
    "until end of turn.\n"
    "SVar:TrigMill:DB$ Mill | SubAbility$ DBImmediateTrigger\n"
    "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | ConditionPresent$ Creature.YouOwn | ConditionZone$ Graveyard | "
    "ConditionCompare$ GE4 | PresentZone$ Graveyard | Execute$ TrigPutCounter | TriggerDescription$ When you do, if "
    "there are four or more creature cards in your graveyard, put a +1/+1 counter on target creature you control and "
    "it gains deathtouch until end of turn.\n"
    "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target creature you control "
    "| CounterType$ P1P1 | SubAbility$ DBPump\n"
    "SVar:DBPump:DB$ Pump | Defined$ Targeted | KW$ Deathtouch\n"
    "DeckHas:Ability$Mill|Counters\n"
    "Oracle:At the beginning of combat on your turn, mill a card. When you do, if there are four or more creature "
    "cards in your graveyard, put a +1/+1 counter on target creature you control and it gains deathtouch until end of "
    "turn.\n";

QStringList allReasons(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList out;
    for (const auto &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const auto &ability : support.abilities) {
            out.append(ability.reasons);
        }
    }
    return out;
}
} // namespace

TEST(T8_834EffectOwner, ZagorkaOwnerIsRead)
{
    const QStringList reasons = allReasons(kZagorka);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Effect.EffectOwner")))
        << "ALL:" << reasons.join(',').toStdString();
}

TEST(T8_834ImmediateTrigger, SigilPresentZoneBesideConditionIsRead)
{
    const QStringList reasons = allReasons(kSigil);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ImmediateTrigger.IsPresent")))
        << reasons.join(',').toStdString();
}

TEST(T8_834ImmediateTrigger, PresentZoneAloneStaysRefused)
{
    const rules::ScriptAbility line =
        rules::ScriptAbility::parse(QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | PresentZone$ Graveyard"));
    const QMap<QString, QString> svars{{QStringLiteral("Trig"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    EXPECT_TRUE(
        rules::checkAbilityLink(line, false, &svars).contains(QStringLiteral("param:ImmediateTrigger.IsPresent")));
}
