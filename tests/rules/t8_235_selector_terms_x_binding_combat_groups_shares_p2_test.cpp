// t8-235 part 2: shares-with references (`ExiledWithSource`) and `LastCastThisTurn`.
// Scripts are made-up cards; the CardFacts are built by hand to judge the selector itself.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
FaceSupport check(const QString &face)
{
    return checkSupport(CardScript::parse(face).faces[0]);
}

bool triggerSupported(const char *execute,
                      const char *trigger = "Mode$ SpellCast | ValidCard$ Card | "
                                            "TriggerZones$ Battlefield | Execute$ TrigCounter")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") +
                         QString::fromLatin1(trigger) + QStringLiteral("\nSVar:TrigCounter:") +
                         QString::fromLatin1(execute) + QLatin1Char('\n');
    const FaceSupport s = check(text);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}

CardFacts namedCard(const QString &name, const QStringList &colors = {})
{
    CardFacts facts;
    facts.nameKnown = true;
    facts.name = name;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}
} // namespace

// The Counter.ValidStack scan reads `sharesNameWith ExiledWithSource`: the exiled-with record is the same
// reference the `Exiled` shares test already reads.
TEST(T8_235SelectorSharesRefs, CounterValidStackAcceptsSharesNameWithExiledWithSource)
{
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ ValidStack Spell.sharesNameWith ExiledWithSource"));
}

TEST(T8_235SelectorSharesRefs, ExiledWithSourceReferenceIsTheExiledRecord)
{
    CardFacts card = namedCard(QStringLiteral("Foo"));
    card.exiledRef.names.known = true;
    card.exiledRef.names.names = {QStringLiteral("Foo")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.sharesNameWith ExiledWithSource")).matches(card),
              Match::Yes);

    CardFacts other = namedCard(QStringLiteral("Bar"));
    other.exiledRef.names.known = true;
    other.exiledRef.names.names = {QStringLiteral("Foo")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.sharesNameWith ExiledWithSource")).matches(other),
              Match::No);

    // The reference was not supplied: the test is unanswerable, never "no".
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.sharesNameWith ExiledWithSource"))
                  .matches(namedCard(QStringLiteral("Foo"))),
              Match::Unknown);
}

// `defined:Play.ValidExile Card.IsImprinted+!sharesNameWith TriggeredCard` (Spellweaver Helix): Play pools the
// cards in exile a selector accepts.
TEST(T8_235SelectorSharesRefs, PlayAcceptsAValidExilePool)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n"
                       "T:Mode$ SpellCast | ValidCard$ Card | Execute$ TrigPlay | TriggerZones$ Battlefield\n"
                       "SVar:TrigPlay:DB$ Play | Defined$ ValidExile Card.IsImprinted+!sharesNameWith TriggeredCard\n");
    const FaceSupport s = check(text);
    ASSERT_FALSE(s.abilities.isEmpty());
    QStringList allReasons;
    allReasons << QStringLiteral("abilities=%1 veto=%2").arg(s.abilities.size()).arg(s.vetoReasons.join(QStringLiteral(",")));
    for (const AbilitySupport &a : s.abilities) {
        allReasons << a.source + QLatin1Char('/') + a.api + QLatin1Char(':') + (a.supported ? QStringLiteral("ok") : QStringLiteral("no")) +
                          QLatin1Char(':') + a.reasons.join(QStringLiteral(","));
    }
    const DefinedSpec spec = DefinedSpec::parse(
        QStringLiteral("ValidExile Card.IsImprinted+!sharesNameWith TriggeredCard"));
    allReasons << QStringLiteral("spec kind=%1 zone=%2 supported=%3 errors=%4")
                      .arg(int(spec.kind))
                      .arg(spec.zone)
                      .arg(spec.isSupported())
                      .arg(spec.selectorErrors.join(QStringLiteral(",")));
    allReasons << QStringLiteral("spec reasons=%1").arg(spec.reasons(QStringLiteral("Play"), true).join(QStringLiteral(",")));
    EXPECT_TRUE(s.abilities[0].supported) << allReasons.join(QStringLiteral(" | ")).toStdString();
}

// `static:CantBeCast:selector:SharesColorWith LastCastThisTurn` (Mana Maze): the last spell cast this turn is a
// colour reference the cast restriction can read.
TEST(T8_235SelectorSharesRefs, CantBeCastAcceptsSharesColorWithLastCastThisTurn)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n"
                                        "S:Mode$ CantBeCast | ValidCard$ Card.SharesColorWith LastCastThisTurn | "
                                        "Description$ x\n");
    const FaceSupport s = check(text);
    EXPECT_FALSE(s.vetoedByStatic) << s.vetoReasons.join(QStringLiteral(", ")).toStdString();
}

TEST(T8_235SelectorSharesRefs, LastCastThisTurnReferenceJudgesColours)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.SharesColorWith LastCastThisTurn"));

    CardFacts redCard = namedCard(QStringLiteral("Red"), {QStringLiteral("Red")});
    redCard.lastCastColorRef.known = true;
    redCard.lastCastColorRef.colors = {QStringLiteral("Red"), QStringLiteral("White")};
    EXPECT_EQ(sel.matches(redCard), Match::Yes);

    CardFacts blueCard = namedCard(QStringLiteral("Blue"), {QStringLiteral("Blue")});
    blueCard.lastCastColorRef.known = true;
    blueCard.lastCastColorRef.colors = {QStringLiteral("Red")};
    EXPECT_EQ(sel.matches(blueCard), Match::No);

    // Nothing cast this turn: the reference is known and empty, so nothing shares a colour with it.
    CardFacts noCast = namedCard(QStringLiteral("Green"), {QStringLiteral("Green")});
    noCast.lastCastColorRef.known = true;
    EXPECT_EQ(sel.matches(noCast), Match::No);

    // The last cast's colours were not recorded: unanswerable, not "no".
    CardFacts unknownCast = namedCard(QStringLiteral("White"), {QStringLiteral("White")});
    EXPECT_EQ(sel.matches(unknownCast), Match::Unknown);
}
