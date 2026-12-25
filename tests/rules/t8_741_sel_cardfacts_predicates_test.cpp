// t8-741: `nonCopiedSpell` (the negation of `copiedSpell`; The Heron Moon's exile trigger). Made-up scripts.
// `hasNonManaActivatedAbility` (Ravager Wurm) stays refused: it needs a new CardFacts field in valid_selector.h.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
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

TEST(T8741SelCardfactsTest, NameListSemicolonIsAComma)
{
    const ChooseSpec spec = ChooseSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ NameCard | Defined$ You | ChooseFromList$ Emrakul; the Promised End")),
        nullptr, nullptr);
    ASSERT_EQ(spec.options.size(), 1);
    EXPECT_EQ(spec.options.first(), QStringLiteral("Emrakul, the Promised End"));
}

TEST(T8741SelCardfactsTest, NameAfterSacrificingTheSourceIsSupported)
{
    // The full Heron Moon shape: the name is kept for the rest of the resolve, so the sacrifice does not block it.
    const QStringList why =
        reasonsOf("Name:Test Moon\nTypes:Legendary Land\n"
                  "T:Mode$ ChangesZoneAll | ValidCards$ Card.OppOwn+!token+nonCopiedSpell | Destination$ Exile | "
                  "TriggerZones$ Battlefield | Execute$ TrigPutCounter | TriggerDescription$ x\n"
                  "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ RELEASE | Defined$ Self | CounterNum$ 1 | "
                  "SubAbility$ DBSac\n"
                  "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | RememberSacrificed$ True | ConditionPresent$ "
                  "Card.Self+counters_GE13_RELEASE "
                  "| SubAbility$ DBNameCard\n"
                  "SVar:DBNameCard:DB$ NameCard | Defined$ You | ChooseFromList$ Emrakul; the Promised End | "
                  "ConditionDefined$ Remembered | ConditionPresent$ Card | SubAbility$ DBCast\n"
                  "SVar:DBCast:DB$ Play | CopyFromChosenName$ True | Mandatory$ True | WithoutManaCost$ True | "
                  "ConditionDefined$ Remembered | ConditionPresent$ Card | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearNamedCard$ True\n");
    EXPECT_EQ(why.join(',').toStdString(), "");
}
