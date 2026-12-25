// t8-741: `nonCopiedSpell` (the negation of `copiedSpell`; The Heron Moon's exile trigger). Made-up scripts.
// `hasNonManaActivatedAbility` (Ravager Wurm) stays refused: it needs a new CardFacts field in valid_selector.h.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport support = checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
    QStringList why = support.vetoReasons;
    for (const AbilitySupport &a : support.abilities) {
        why += a.reasons;
    }
    return why;
}

} // namespace

TEST(T8741SelCardfactsTest, NonCopiedSpellNegatesCopiedSpell)
{
    const ValidSelector s = ValidSelector::parse(QStringLiteral("Card.OppOwn+!token+nonCopiedSpell"));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(',').toStdString();
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.nonCopiedSpell")).matches(f), Match::Unknown);
    f.copiedSpellKnown = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.nonCopiedSpell")).matches(f), Match::Yes);
    f.copiedSpell = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.nonCopiedSpell")).matches(f), Match::No);
}

TEST(T8741SelCardfactsTest, HeronMoonShapeLeavesTheGapList)
{
    const QStringList why =
        reasonsOf("Name:Test Moon\nTypes:Legendary Land\n"
                  "T:Mode$ ChangesZoneAll | ValidCards$ Card.OppOwn+!token+nonCopiedSpell | Destination$ Exile | "
                  "TriggerZones$ Battlefield | Execute$ TrigPutCounter | TriggerDescription$ x\n"
                  "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ RELEASE | Defined$ Self | CounterNum$ 1\n");
    EXPECT_FALSE(why.join(',').contains(QLatin1String("nonCopiedSpell"))) << why.join(',').toStdString();
}
