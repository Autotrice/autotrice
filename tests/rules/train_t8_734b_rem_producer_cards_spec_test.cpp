// t8-734b: the parser credits the ETB-replacement Remember producer (Living Lore) and the TempRemember Chooser
// producer through picked-branch sub-abilities (Sin Prodder, Sycorax Commander). Scripts are the real card scripts.

#include <cstdio>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *script)
{
    return checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
}

QStringList allReasons(const FaceSupport &s)
{
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    for (const KeywordSupport &k : s.keywordLines) {
        out.append(k.reasons);
    }
    return out;
}

const char *kLivingLore =
    "Name:Living Lore\nManaCost:3 U\nTypes:Creature Avatar\nPT:*/*\nK:ETBReplacement:Copy:ChooseSpell\n"
    "SVar:ChooseSpell:DB$ ChangeZone | ChangeType$ Instant.YouOwn,Sorcery.YouOwn | ChangeNum$ 1 | Hidden$ True | "
    "Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | Mandatory$ True | SpellDescription$ As "
    "CARDNAME enters, exile an instant or sorcery card from your graveyard.\n"
    "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | Description$ x\n"
    "SVar:X:Remembered$CardManaCost\n"
    "T:Mode$ DamageDealtOnce | CombatDamage$ True | ValidSource$ Card.Self | Execute$ TrigSacLore | TriggerZones$ "
    "Battlefield | TriggerDescription$ Whenever CARDNAME deals combat damage, you may sacrifice it.\n"
    "SVar:TrigSacLore:AB$ Play | Cost$ Sac<1/CARDNAME> | Defined$ Remembered | Amount$ All | Controller$ You | "
    "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | ForgetRemembered$ True\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | Static$ True | ValidCard$ Card.Self | Execute$ "
    "DBCleanup\n"
    "T:Mode$ ChangesZone | Origin$ Exile | Destination$ Any | Static$ True | ValidCard$ Card.IsRemembered | Execute$ "
    "DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kSinProdder =
    "Name:Sin Prodder\nManaCost:2 R\nTypes:Creature Devil\nPT:3/2\nK:Menace\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | "
    "TriggerDescription$ x\n"
    "SVar:TrigPeek:DB$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | ImprintRevealed$ True | SubAbility$ DBProd\n"
    "SVar:DBProd:DB$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ DBGraveAndDamage,DoNothing | "
    "ChoicePrompt$ Have them put the card into their graveyard? | ConditionDefined$ Imprinted | ConditionPresent$ "
    "Card | ConditionCompare$ EQ1 | AILogic$ SinProdder | SubAbility$ DBPutIntoHand\n"
    "SVar:DoNothing:DB$ Cleanup | SpellDescription$ No\n"
    "SVar:DBGraveAndDamage:DB$ ChangeZone | Origin$ Library | Destination$ Graveyard | Defined$ Imprinted | "
    "SubAbility$ DBDamage | SpellDescription$ Yes (take damage)\n"
    "SVar:DBDamage:DB$ DealDamage | Defined$ Remembered | NumDmg$ X | SubAbility$ DBCleanup\n"
    "SVar:X:Imprinted$CardManaCost\n"
    "SVar:DBPutIntoHand:DB$ Dig | DigNum$ 1 | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ Hand | SubAbility$ "
    "DBCleanup | ConditionDefined$ Imprinted | ConditionPresent$ Card | ConditionCompare$ EQ1\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n";

const char *kSycorax =
    "Name:Sycorax Commander\nManaCost:2 B R\nTypes:Creature Alien Soldier\nPT:4/2\nK:First Strike\nK:Haste\n"
    "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigChoice | "
    "TriggerDescription$ x\n"
    "SVar:TrigChoice:DB$ VillainousChoice | Defined$ Opponent | Choices$ DBDiscard,DBDamage\n"
    "SVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | SubAbility$ "
    "DBDraw | SpellDescription$ x\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered | SubAbility$ CleanDrawn\n"
    "SVar:CleanDrawn:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Remembered$Amount/Minus.1\n"
    "SVar:DBDamage:DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Y | SpellDescription$ x\n"
    "SVar:Y:Count$ValidHand Card.OwnedBy Player.IsRemembered\n";
} // namespace

// The server runs no ETBReplacement that exiles and remembers a card, so Living Lore's stored memory has no producer.
TEST(Train734bRemProducerCardsSpecTest, LivingLoreEtbReplacementIsNotAProducer)
{
    const CardFace face = CardScript::parse(QString::fromUtf8(kLivingLore)).faces[0];
    EXPECT_FALSE(readsStoredMemory(face));
    EXPECT_NE(allReasons(checkSupport(face)).join(QLatin1Char(',')).toStdString(), std::string());
}

TEST(Train734bRemProducerCardsSpecTest, SinProdderSupported)
{
    const FaceSupport s = supportOf(kSinProdder);
    EXPECT_FALSE(s.vetoed);
    EXPECT_EQ(allReasons(s).join(QLatin1Char(',')).toStdString(), std::string());
}

// Sycorax's damage option counts the remembered player's hand, and no chooser is exposed as remembered when that
// amount is read, so the card stays manual for that reason.
TEST(Train734bRemProducerCardsSpecTest, SycoraxCommanderStaysManualForTheDamageOptionRead)
{
    const FaceSupport s = supportOf(kSycorax);
    EXPECT_NE(allReasons(s).join(QLatin1Char(',')).toStdString().find("count:ValidHand.Player.IsRemembered"),
              std::string::npos)
        << allReasons(s).join(QLatin1Char(',')).toStdString();
}

// Without the producer the readers still refuse.
TEST(Train734bRemProducerCardsSpecTest, ReadWithoutProducerStaysManual)
{
    const FaceSupport s =
        supportOf("Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ DealDamage | Defined$ Remembered | NumDmg$ 2\n");
    EXPECT_FALSE(allReasons(s).isEmpty());
}

TEST(Train734bRemProducerCardsSpecTest, PlayRememberedWithoutEtbProducerStaysManual)
{
    const FaceSupport s = supportOf("Name:T\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                                    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ P | TriggerZones$ "
                                    "Battlefield\nSVar:P:DB$ Play | Defined$ Remembered | Amount$ All\n");
    EXPECT_FALSE(allReasons(s).isEmpty());
}

// An ETBReplacement whose keyword line the support check does not read (here: not a Copy of a Clone, an Other counter
// or a choice) is no producer, however the SVar parses.
TEST(Train734bRemProducerCardsSpecTest, UnreadETBReplacementShapeIsNoProducer)
{
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:T\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                                         "K:ETBReplacement:Bogus:Exile:Extra\n"
                                         "SVar:Exile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
                                         "ChangeType$ Card.YouOwn | Hidden$ True | RememberChanged$ True\n"
                                         "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ P | "
                                         "TriggerZones$ Battlefield\nSVar:P:DB$ Play | Defined$ Remembered\n"))
            .faces[0];
    EXPECT_FALSE(readsStoredMemory(face));
}

// A branch link that remembers cards makes a later bare `Remembered` those cards, so it is not rebound to the chooser.
TEST(Train734bRemProducerCardsSpecTest, BareRememberedAfterABranchRemembersCardsIsNotTheChooser)
{
    const FaceSupport s = supportOf(
        "Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | "
        "Choices$ A,B\nSVar:A:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card.YouOwn | "
        "Hidden$ True | RememberChanged$ True | SubAbility$ D\nSVar:B:DB$ Cleanup\n"
        "SVar:D:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n");
    EXPECT_EQ(allReasons(s).join(QLatin1Char(',')).toStdString(), std::string());
}
