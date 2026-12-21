/**
 * @file t6u_static_granted_b_test.cpp
 * @brief u-static-granted-b: static modes, static parameters and granted-ability lines that no other slice owned.
 *
 * Each test is the shape a Forge card uses (the card is named in a comment), with made-up card names where a line
 * reads one; nothing here special-cases a card name.
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

const char *kHead = "Name:Test Permanent\nManaCost:2 G\nTypes:Enchantment\n";

CardFace card(const char *body)
{
    return face((QByteArray(kHead) + body).constData());
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

/// The reasons of the face's first static line.
QStringList staticReasons(const CardFace &f)
{
    return checkStaticLine(f, f.statics.value(0));
}

KeywordGrant grantedKeyword(const char *keyword, const QMap<QString, QString> &svars = {})
{
    const ScriptAbility line =
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ %1")
                                 .arg(QString::fromUtf8(keyword)));
    return KeywordGrant::parse(line, svars, true);
}
} // namespace

// Errantry: "Enchanted creature gets +3/+0 and can only attack alone." The hidden keyword is the combat
// restriction's, read from the same line as the additive P/T.
TEST(T6uStaticGrantedB, HiddenKeywordBesidePowerIsRead)
{
    const CardFace f = card("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 3 | "
                            "AddHiddenKeyword$ CARDNAME can only attack alone.\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// Gift of the Deity: the green half grants a keyword and the lure hidden keyword together.
TEST(T6uStaticGrantedB, HiddenKeywordBesideKeywordIsRead)
{
    const CardFace f =
        card("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature.Green | AddPower$ 1 | "
             "AddToughness$ 1 | AddHiddenKeyword$ All creatures able to block CARDNAME do so.\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// Storage Matrix grants "each player chooses artifact, creature, or land ... can untap only permanents of the
// chosen type". No server reader runs it (the choice is the player's), but the keyword is understood.
TEST(T6uStaticGrantedB, OnlyUntapChosenIsAGrantableKeyword)
{
    const KeywordGrant g = grantedKeyword("OnlyUntapChosen:Artifact,Creature,Land");
    EXPECT_TRUE(g.unsupported.isEmpty()) << joined(g.unsupported).toStdString();
}

// K'rrik: "For each {B} in a cost, you may pay 2 life rather than pay that mana." The player applies it by hand.
TEST(T6uStaticGrantedB, PayLifeInsteadOfIsAGrantableKeyword)
{
    const KeywordGrant g = grantedKeyword("PayLifeInsteadOf:B");
    EXPECT_TRUE(g.unsupported.isEmpty()) << joined(g.unsupported).toStdString();
}

// Barbara Wright: "Sagas you control have read ahead." The Saga reader already reads the keyword from statics.
TEST(T6uStaticGrantedB, ReadAheadIsAGrantableKeyword)
{
    const KeywordGrant g = grantedKeyword("Read ahead");
    EXPECT_TRUE(g.unsupported.isEmpty()) << joined(g.unsupported).toStdString();
}

// An aura's enchant restriction: "enchant creature" and the graveyard form Animate Dead uses.
TEST(T6uStaticGrantedB, EnchantIsAGrantableKeyword)
{
    for (const char *k : {"Enchant:Creature", "Enchant:Creature.inZoneGraveyard:creature card in a graveyard"}) {
        const KeywordGrant g = grantedKeyword(k);
        EXPECT_TRUE(g.unsupported.isEmpty()) << k << ": " << joined(g.unsupported).toStdString();
    }
}

// Cowed by Wisdom: "can't attack or block unless its controller pays {1} for each card in your hand".
TEST(T6uStaticGrantedB, CombatUnlessCostFromASVarIsRead)
{
    const CardFace f = card("S:Mode$ CantAttackUnless | ValidCard$ Creature.AttachedBy | Cost$ Y\n"
                            "S:Mode$ CantBlockUnless | ValidCard$ Creature.AttachedBy | Cost$ Y\n"
                            "SVar:Y:Count$ValidHand Card.YouOwn\n");
    for (int i = 0; i < f.statics.size(); ++i) {
        const QStringList reasons = checkStaticLine(f, f.statics.value(i));
        EXPECT_TRUE(reasons.isEmpty()) << i << ": " << joined(reasons).toStdString();
    }
}

// Alhammarret's Archive: a draw replacement whose ReplaceWith$ is an ordinary effect.
TEST(T6uStaticGrantedB, ReplacementWithAPlainEffect)
{
    const CardFace f = card("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                            "NotFirstCardInDrawStep$ True | ReplaceWith$ DrawTwo\n"
                            "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n");
    const ReplacementSpec spec = ReplacementSpec::parse(f, f.replacements.value(0));
    EXPECT_TRUE(spec.isApplied()) << spec.reason().toStdString();
}

// Storage Matrix: the keyword is no longer the line's blocker (the `Player` affected selector is another family's).
TEST(T6uStaticGrantedB, OnlyUntapChosenOnPlayers)
{
    const CardFace f =
        card("S:Mode$ Continuous | Affected$ Player | AddKeyword$ OnlyUntapChosen:Artifact,Creature,Land | "
             "IsPresent$ Card.Self+untapped\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_FALSE(reasons.contains(QStringLiteral("keyword:OnlyUntapChosen:Artifact,Creature,Land")))
        << joined(reasons).toStdString();
}

// K'rrik: the keyword is no longer the line's blocker (the `You` affected selector is another family's).
TEST(T6uStaticGrantedB, PayLifeInsteadOfOnYou)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ You | AddKeyword$ PayLifeInsteadOf:B\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_FALSE(reasons.contains(QStringLiteral("keyword:PayLifeInsteadOf:B"))) << joined(reasons).toStdString();
}

// Benevolent Blessing: protection from the chosen color that keeps your Auras and Equipment attached.
TEST(T6uStaticGrantedB, ProtectionChosenColorWithAttachExceptions)
{
    const KeywordGrant g = grantedKeyword(
        "Protection:Card.ChosenColor:chosenColor:Aura.ControlledBy Player.PlayerUID_HostCardControllerUID,"
        "Equipment.ControlledBy Player.PlayerUID_HostCardControllerUID:SBA");
    EXPECT_TRUE(g.unsupported.isEmpty()) << joined(g.unsupported).toStdString();
}

// Dungeon Delver: a granted Panharmonicon static that watches the command zone.
TEST(T6uStaticGrantedB, GrantedPanharmoniconReadsItsZone)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | AddStaticAbility$ Harmon\n"
                            "SVar:Harmon:Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidZone$ Command | "
                            "ValidCard$ Dungeon.YouOwn\n");
    const AbilityGrant g = AbilityGrant::parse(f.statics.value(0), f);
    EXPECT_TRUE(g.unsupported.isEmpty()) << joined(g.unsupported).toStdString();
}
