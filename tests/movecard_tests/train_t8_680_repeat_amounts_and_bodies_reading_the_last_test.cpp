// t8-680: RepeatEach amounts and bodies that read the previous pass.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasonsOfText(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kPox =
    "Name:Test\nManaCost:2 B B\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife\n"
    "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ Player.IsRemembered | SubAbility$ DBDiscard\n"
    "SVar:DBDiscard:DB$ Discard | NumCards$ Y | Defined$ Player.IsRemembered | Mode$ TgtChoose | "
    "SubAbility$ DBSac\n"
    "SVar:DBSac:DB$ Sacrifice | SacValid$ Permanent | Amount$ Z | Defined$ Player.IsRemembered\n"
    "SVar:X:PlayerCountRemembered$LifeTotal/HalfDown\n"
    "SVar:Y:PlayerCountRemembered$CardsInHand/HalfDown\n"
    "SVar:Z:PlayerCountRemembered$Valid Permanent.RememberedPlayerCtrl/HalfDown\n";

const char *kOmen = "Name:Test\nManaCost:2 R\nTypes:Instant\n"
                    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacEach\n"
                    "SVar:DBSacEach:DB$ Sacrifice | Defined$ Player.IsRemembered | Amount$ OppX | "
                    "SacValid$ Plains,Permanent.White\n"
                    "SVar:OppX:Count$Valid Permanent.White+RememberedPlayerCtrl\n";

const char *kFraying =
    "Name:Test\nManaCost:3 B B\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife\n"
    "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ A | Defined$ Player.IsRemembered | SubAbility$ DBDiscard\n"
    "SVar:DBDiscard:DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered | Mode$ TgtChoose | "
    "SubAbility$ DBCreature\n"
    "SVar:DBCreature:DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered\n"
    "SVar:A:PlayerCountRemembered$LifeTotal/HalfUp\n"
    "SVar:C:PlayerCountRemembered$CardsInHand/HalfUp\n"
    "SVar:E:PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/HalfUp\n";

const char *kEzuri = "Name:Test\nManaCost:4 G G\nTypes:Sorcery\n"
                     "A:SP$ RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | "
                     "RepeatSubAbility$ DBToken | ChangeZoneTable$ True\n"
                     "SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | "
                     "RememberTokens$ True | SubAbility$ DBFight\n"
                     "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered | SubAbility$ DBCleanup\n"
                     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kKamahl =
    "Name:Test\nManaCost:3 G\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose | SubAbility$ DBRepeatToken\n"
    "SVar:DBChoose:DB$ Reveal | Defined$ Player.IsRemembered | AnyNumber$ True | "
    "RevealValid$ Creature | RememberRevealed$ True\n"
    "SVar:DBRepeatToken:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBToken | "
    "SubAbility$ DBCleanup | ChangeZoneTable$ True\n"
    "SVar:DBToken:DB$ Token | TokenAmount$ X | TokenScript$ g_2_2_bear | TokenOwner$ Player.IsRemembered\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$ValidHand Card.IsRemembered+RememberedPlayerCtrl\n";

// Real Forge scripts (cardsfolder l/legate_lanius_caesars_ace.txt and z/zodiark_umbral_god.txt), trimmed to the
// lines checkSupport reads.
const char *kLanius =
    "Name:Legate Lanius, Caesar's Ace\nManaCost:2 B R\nTypes:Legendary Creature Human Soldier\nPT:2/2\n"
    "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigRepeatEach | "
    "TriggerDescription$ Decimate\n"
    "SVar:TrigRepeatEach:DB$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBSacrifice\n"
    "SVar:DBSacrifice:DB$ Sacrifice | Amount$ X | SacValid$ Creature | Defined$ Remembered\n"
    "SVar:X:Count$Valid Creature.RememberedPlayerCtrl/DivideEvenlyUp.10\n"
    "T:Mode$ Sacrificed | ValidCard$ Creature.OppCtrl | Execute$ TrigPutCounter | TriggerZones$ Battlefield | "
    "TriggerDescription$ Whenever an opponent sacrifices a creature, put a +1/+1 counter on NICKNAME.\n"
    "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n";

const char *kZodiark =
    "Name:Zodiark, Umbral God\nManaCost:B B B B B\nTypes:Legendary Creature God\nPT:5/5\nK:Indestructible\n"
    "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigRepeatEach | "
    "TriggerDescription$ Each player sacrifices half the non-God creatures.\n"
    "SVar:TrigRepeatEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacrifice\n"
    "SVar:DBSacrifice:DB$ Sacrifice | Amount$ Y | SacValid$ Creature.nonGod | Defined$ Remembered\n"
    "SVar:Y:Count$Valid Creature.nonGod+RememberedPlayerCtrl/HalfDown\n"
    "T:Mode$ Sacrificed | ValidCard$ Creature.Other | ValidPlayer$ Player | Execute$ TrigPutCounter | "
    "TriggerZones$ Battlefield | TriggerDescription$ Whenever a player sacrifices another creature, put a +1/+1 "
    "counter on NICKNAME.\n"
    "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n";

QStringList reasonsOfAll(const QString &text)
{
    return reasonsOfText(text);
}
} // namespace

// Pox Plague / Fraying Omnipotence sacrifice loops, and Omen of Fire's sacrifice link alone (kOmen is only that link;
// the real card's leading ChangeZoneAll keeps it manual with prompt:after-changezoneall): the Sacrifice amount counts
// the pass player's own permanents, which the pass's own earlier links (life loss, discard) do not change.
TEST(T8680Repeat, HalfYourPermanentsSacrificeLoopsAreRead)
{
    EXPECT_EQ(reasonsOfText(kPox), QStringList{});
    EXPECT_EQ(reasonsOfText(kFraying), QStringList{});
    EXPECT_EQ(reasonsOfText(kOmen), QStringList{});
}

TEST(T8680Repeat, SacrificeAmountStaysManualWhenAnEarlierLinkChangesTheBoard)
{
    QString text = QString::fromLatin1(kPox);
    text.replace(QStringLiteral("DB$ Discard | NumCards$ Y | Defined$ Player.IsRemembered | Mode$ TgtChoose"),
                 QStringLiteral("DB$ Destroy | Defined$ Player.IsRemembered"));
    EXPECT_FALSE(reasonsOfText(text).isEmpty());
}

// Still manual: these need resolver work (a per-pass Fight partner, a per-type pass list).
TEST(T8680Repeat, FormsTheResolverCannotRunYetStayManual)
{
    // Ezuri's Predation's per-pass Fight partner is supported since #3081.
    EXPECT_FALSE(reasonsOfText(kEzuri).contains("repeat:Fight.Defined"));
    // T8-610: Kamahl's Summons' remembered-card hand count is read by the resolver now.
    EXPECT_EQ(reasonsOfText(kKamahl), QStringList{});
}

// Legate Lanius and Zodiark: the enters-trigger's Sacrifice amount counts the pass player's creatures (a tenth rounded
// up, half rounded down) and nothing earlier in the pass changes the board.
TEST(T8680Repeat, LaniusAndZodiarkEntersLoopsAreRead)
{
    EXPECT_EQ(reasonsOfAll(kLanius), QStringList{});
    EXPECT_EQ(reasonsOfAll(kZodiark), QStringList{});
}
