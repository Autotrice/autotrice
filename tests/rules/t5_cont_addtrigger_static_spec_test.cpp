// t5b-cont-addtrigger-static: a Continuous static that grants an ability is judged by the reader that runs the
// granted line. When that line is manual, its own reasons are named beside the grant's (AG1's `granted:` tags), for
// AddTrigger, AddStaticAbility and AddReplacementEffect alike. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace card(const QByteArray &lines)
{
    const QByteArray text = QByteArray("Name:Test Core\nManaCost:2\nTypes:Enchantment\n") + lines;
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

QStringList reasonsOf(const CardFace &face)
{
    return checkSupport(face).vetoReasons;
}

bool anyStartsWith(const QStringList &list, const QString &prefix)
{
    for (const QString &entry : list) {
        if (entry.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(ContAddTriggerStatic, GrantedTriggerTheTriggerPathReadsIsSupported)
{
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Trig\n"
                               "SVar:Trig:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigDraw\n"
                               "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n");
    const AbilityGrant grant = AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.triggerOnly);
    EXPECT_TRUE(reasonsOf(face).isEmpty()) << reasonsOf(face).join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedTriggerWithAManualInnerLineNamesIt)
{
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Trig\n"
                               "SVar:Trig:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Missing\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddTrigger")))
        << reasons.join(',').toStdString();
    EXPECT_TRUE(anyStartsWith(reasons, QStringLiteral("granted:"))) << reasons.join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedStaticTheWalkReadsIsSupported)
{
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In\n"
                               "SVar:In:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying\n");
    const AbilityGrant grant = AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.otherStatics);
    EXPECT_TRUE(reasonsOf(face).isEmpty()) << reasonsOf(face).join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedStaticWithAManualInnerLineNamesIt)
{
    // The granted Panharmonicon line is not one its reader parses: the inner reasons are named.
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In\n"
                               "SVar:In:Mode$ Panharmonicon | ValidMode$ RoomEntered | ValidZone$ Command | "
                               "ValidCard$ Dungeon.YouOwn\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << reasons.join(',').toStdString();
    EXPECT_TRUE(anyStartsWith(reasons, QStringLiteral("granted:static:"))) << reasons.join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedStaticNoReaderRunsStaysManual)
{
    // The top-card MayLookAt reader scans printed statics, so a granted one is never read: no inner reason to name.
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In\n"
                               "SVar:In:Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | "
                               "AffectedZone$ Library | MayLookAt$ You\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << reasons.join(',').toStdString();
    EXPECT_FALSE(anyStartsWith(reasons, QStringLiteral("granted:"))) << reasons.join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedHandSizeStaticStaysManual)
{
    // The cleanup reader scans printed statics: it never sees a granted SetMaxHandSize$.
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In\n"
                               "SVar:In:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << reasons.join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedUntapOtherStaticStaysManual)
{
    // #2435: the untap step reads a granted UntapOtherPlayer line from the granted-static walk, so it is supported.
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In\n"
                               "SVar:In:Mode$ UntapOtherPlayer | ValidCard$ Card.Self\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_FALSE(reasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << reasons.join(',').toStdString();
    // A granted UntapOtherPlayer line with a key the walk does not read stays manual.
    const CardFace unread = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In\n"
                                 "SVar:In:Mode$ UntapOtherPlayer | ValidCard$ Card.Self | ValidPlayer$ Opponent\n");
    const QStringList unreadReasons = reasonsOf(unread);
    EXPECT_TRUE(unreadReasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << unreadReasons.join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedReplacementTheServerAppliesIsSupported)
{
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddReplacementEffect$ In\n"
                               "SVar:In:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | "
                               "ReplaceWith$ ETBTap\n"
                               "SVar:ETBTap:DB$ Tap | ETB$ True | Defined$ Self\n");
    const AbilityGrant grant = AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.replacementStatics) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(reasonsOf(face).isEmpty()) << reasonsOf(face).join(',').toStdString();
}

TEST(ContAddTriggerStatic, GrantedReplacementWithAManualBodyNamesIt)
{
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddReplacementEffect$ In\n"
                               "SVar:In:Event$ Draw | ValidPlayer$ You | ReplaceWith$ DBDig | CheckSVar$ X | "
                               "SVarCompare$ EQ0\n"
                               "SVar:DBDig:DB$ Dig | DigNum$ 2 | DestinationZone$ Graveyard\n"
                               "SVar:X:Count$YouDrewThisTurn\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddReplacementEffect")))
        << reasons.join(',').toStdString();
    EXPECT_TRUE(anyStartsWith(reasons, QStringLiteral("granted:replacement:"))) << reasons.join(',').toStdString();
}

TEST(ContAddTriggerStatic, AManualPartKeepsTheWholeGrantManual)
{
    // The static part is readable, but the trigger in the same grant is not: the server applies no part of the
    // grant, so the static's key is still a blocker.
    const CardFace face = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ In | "
                               "AddTrigger$ Trig\n"
                               "SVar:In:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying\n"
                               "SVar:Trig:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Missing\n");
    const QStringList reasons = reasonsOf(face);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << reasons.join(',').toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.AddTrigger")))
        << reasons.join(',').toStdString();
}
