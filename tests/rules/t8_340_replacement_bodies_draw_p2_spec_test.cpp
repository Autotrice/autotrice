// t8-340-replacement-bodies-draw-p2: Replacement bodies: Draw (part 2 of 3). The Effect-held once-only Draw line
// ("the next time you would draw a card this turn, ... instead", with the self-exile tail) and the permanent-held
// Draw bodies that move a card out of a pile the permanent exiled. Real card lines are quoted; the rest is made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
struct EffectLine
{
    CardFace face;
    ScriptAbility line;
    ReplacementSpec spec;
};

/// Mirrors the Effect path: the replacement SVar is rewritten by effectReplacementLine, then parsed.
EffectLine effectLine(const QStringList &svars)
{
    EffectLine out;
    for (const QString &svar : svars) {
        const int colon = svar.indexOf(QLatin1Char(':'));
        out.face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    const EffectReplacementLine read = effectReplacementLine(out.face.svars.value(QStringLiteral("DrawReplace")),
                                                             out.face.svars);
    out.line = read.line;
    out.spec = ReplacementSpec::parse(out.face, out.line);
    return out;
}

struct Line
{
    CardFace face;
    ReplacementSpec spec;
};

Line line(const QString &text, const QStringList &svars = {})
{
    Line out;
    out.face = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + text).faces[0];
    for (const QString &svar : svars) {
        const int colon = svar.indexOf(QLatin1Char(':'));
        out.face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    out.spec = ReplacementSpec::parse(out.face, out.face.replacements[0]);
    return out;
}

const QString kDrawLine = QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ");
const QString kSelfExile = QStringLiteral("ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | "
                                         "Destination$ Exile");
const QString kDrawReplace = QStringLiteral("DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ %1 | "
                                           "Description$ x");
} // namespace

TEST(T8340ReplacementBodiesDrawP2Spec, WordsOfWorshipGainsLifeThenRetires)
{
    // Words of Worship, verbatim.
    const EffectLine worship = effectLine({kDrawReplace.arg(QStringLiteral("WordLife")),
                                           QStringLiteral("WordLife:DB$ GainLife | LifeAmount$ 5 | SubAbility$ "
                                                          "ExileEffect"),
                                           kSelfExile});
    EXPECT_TRUE(worship.spec.bodySupported(worship.face)) << worship.spec.reason().toStdString();
}

TEST(T8340ReplacementBodiesDrawP2Spec, WordsOfWildingMakesATokenThenRetires)
{
    // Words of Wilding, verbatim.
    const EffectLine wilding = effectLine({kDrawReplace.arg(QStringLiteral("WildToken")),
                                           QStringLiteral("WildToken:DB$ Token | TokenOwner$ You | TokenScript$ "
                                                          "g_2_2_bear | SubAbility$ ExileEffect"),
                                           kSelfExile});
    EXPECT_TRUE(wilding.spec.bodySupported(wilding.face)) << wilding.spec.reason().toStdString();
}

TEST(T8340ReplacementBodiesDrawP2Spec, ParallelThoughtsStaysManualOnRememberedFirst)
{
    // Parallel Thoughts, verbatim: a may, decided by the holder. `Defined$ RememberedFirst` (the top of the pile) is
    // not a defined word the rules or the server read yet, so the body stays manual.
    const Line thoughts =
        line(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ "
                            "RepParallelThoughts | Optional$ True | OptionalDecider$ You | Description$ x"),
             {QStringLiteral("RepParallelThoughts:DB$ ChangeZone | Defined$ RememberedFirst | Origin$ Exile | "
                             "Destination$ Hand")});
    EXPECT_FALSE(thoughts.spec.bodySupported(thoughts.face));
}

TEST(T8340ReplacementBodiesDrawP2Spec, MangarasTomePutsTheTopOfThePileIntoHand)
{
    // Mangara's Tome, verbatim: held by an Effect that imprinted the pile.
    const EffectLine tome = effectLine({kDrawReplace.arg(QStringLiteral("RepMangarasTome")),
                                        QStringLiteral("RepMangarasTome:DB$ ChangeZone | Defined$ Remembered | "
                                                       "Origin$ Exile | Destination$ Hand | SubAbility$ ExileEffect"),
                                        kSelfExile});
    EXPECT_TRUE(tome.spec.bodySupported(tome.face)) << tome.spec.reason().toStdString();
}

TEST(T8340ReplacementBodiesDrawP2Spec, SideboardTutorStaysManual)
{
    // Ring of Ma'ruf: a card from outside the game is not a body the server can run.
    const EffectLine ring = effectLine({kDrawReplace.arg(QStringLiteral("TutorSideboard")),
                                        QStringLiteral("TutorSideboard:DB$ ChangeZone | Origin$ Sideboard | "
                                                       "Destination$ Hand | ChangeType$ Card.YouOwn | ChangeNum$ 1 "
                                                       "| Hidden$ True | Mandatory$ True | SubAbility$ ExileEffect"),
                                        kSelfExile});
    EXPECT_FALSE(ring.spec.bodySupported(ring.face));
    EXPECT_STREQ(ring.spec.reason().toStdString().c_str(), "replacement:Draw.TutorSideboard");
}
