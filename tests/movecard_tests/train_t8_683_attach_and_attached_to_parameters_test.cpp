// t8-683: attach and attached-to parameters: a Curse token attached to the defending player (Celestine Cave Witch),
// plus the ChangeZone / Attach forms that already read. Made-up scripts in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &t : s.abilities) {
        out += t.reasons;
    }
    return out;
}
} // namespace

TEST(T8683Attach, ACurseTokenAttachedToTheDefendingPlayerIsSupported)
{
    const QStringList r = reasonsOf(QStringLiteral(
        "Name:T\nManaCost:3 B\nTypes:Creature Human Warlock\nPT:2/3\n"
        "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigCurse\n"
        "SVar:TrigCurse:AB$ Token | Cost$ Sac<1/Insect> | TokenScript$ b_aura_curse_life | TokenOwner$ You | "
        "AttachedTo$ TriggeredDefendingPlayer | LockTokenScript$ True\n"));
    EXPECT_FALSE(r.contains("token-param:Token.AttachedTo")) << r.join(",").toStdString();
    EXPECT_FALSE(r.contains("token-param:AttachedTo")) << r.join(",").toStdString();
}

TEST(T8683Attach, AnAttachedPlayerHostNeedsATriggerThatNamesOne)
{
    // A spell has no defending player: the host would be nobody.
    const QStringList r = reasonsOf(QStringLiteral(
        "Name:T\nManaCost:3 B\nTypes:Sorcery\n"
        "A:SP$ Token | TokenScript$ b_aura_curse_life | TokenOwner$ You | AttachedTo$ TriggeredDefendingPlayer\n"));
    EXPECT_TRUE(r.contains("token-param:Token.AttachedTo")) << r.join(",").toStdString();
}

TEST(T8683Attach, AnAttachedHostThatIsNotOneCardOrPlayerStaysManual)
{
    const QStringList r =
        reasonsOf(QStringLiteral("Name:T\nManaCost:3 B\nTypes:Creature Human\nPT:2/3\n"
                                 "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigCurse\n"
                                 "SVar:TrigCurse:AB$ Token | TokenScript$ b_aura_curse_life | AttachedTo$ Opponent\n"));
    EXPECT_TRUE(r.contains("token-param:Token.AttachedTo") || r.contains("token-param:AttachedTo"))
        << r.join(",").toStdString();
}

TEST(T8683Attach, ChangeZoneAndAttachFormsThatAlreadyReadStayClean)
{
    // Nomad Mythmaker, One Last Job, Reins of the Vinesteed: a chosen host, a graveyard Aura onto it.
    const char *forms[] = {
        "Name:T\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\nA:AB$ ChangeZone | Cost$ W T | Origin$ Graveyard | "
        "Destination$ Battlefield | ValidTgts$ Aura | GainControl$ True | AttachedTo$ Creature.YouCtrl\n",
        "Name:T\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Charm | Choices$ AuraEquipment | CharmNum$ 1\n"
        "SVar:AuraEquipment:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
        "Aura.YouOwn,Equipment.YouOwn | AttachedTo$ Creature.YouCtrl\n",
        "Name:T\nManaCost:3 G\nTypes:Enchantment Aura\nK:Enchant:Creature\nT:Mode$ ChangesZone | ValidCard$ "
        "Card.EnchantedBy | Origin$ Battlefield | Destination$ Graveyard | OptionalDecider$ You | Execute$ DBReturn\n"
        "SVar:DBReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ "
        "Creature.sharesCreatureTypeWith TriggeredCardLKICopy\n",
        "Name:T\nManaCost:U\nTypes:Instant\nA:SP$ Attach | ValidTgts$ Aura.AttachedTo Creature,Aura.AttachedTo Land | "
        "Object$ Targeted | Choices$ Creature.sharesCardTypeWith AttachedBy Targeted.Creature,Land.sharesCardTypeWith "
        "AttachedBy Targeted.Land | Move$ True\n",
    };
    for (const char *form : forms) {
        const QStringList r = reasonsOf(QString::fromLatin1(form));
        EXPECT_TRUE(r.isEmpty()) << r.join(",").toStdString();
    }
}
