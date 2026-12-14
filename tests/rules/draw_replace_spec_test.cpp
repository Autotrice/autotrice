// F2-8: Draw replacements for every server-made draw and Dredge refusal.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseDrawSpec(const char *rLine, const QMap<QString, QString> &svars)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(QString::fromLatin1(rLine)));
    face.svars = svars;
    return ReplacementSpec::parse(face, face.replacements[0]);
}

bool faceSupported(const char *rLine, const QMap<QString, QString> &svars)
{
    CardFace face;
    face.name = QStringLiteral("Test Card");
    face.types = {QStringLiteral("Enchantment")};
    face.replacements.append(ScriptAbility::parse(QString::fromLatin1(rLine)));
    face.svars = svars;
    const FaceSupport s = checkSupport(face);
    return !s.vetoed && s.anythingAutomated(face);
}
} // namespace

TEST(DrawReplaceSpecTest, ThoughtReflectionAndSpockShapeAreApplied)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("DrawTwo"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 2")}};
    const char *line = "Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo";
    const ReplacementSpec spec = parseDrawSpec(line, svars);
    EXPECT_EQ(spec.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.events, int(ReplacementSpec::DrawEvent));
    EXPECT_EQ(spec.drawAmount.numCards, 2);
    EXPECT_EQ(spec.drawAmount.loseLife, 0);
    EXPECT_FALSE(spec.drawAmount.notFirstInDrawStep);
    EXPECT_FALSE(spec.drawAmount.hellbent);
    EXPECT_TRUE(faceSupported(line, svars));
}

TEST(DrawReplaceSpecTest, TeferisInsightAndBardShapeAreApplied)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("DrawTwo"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 2")}};
    const char *line = "Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | NotFirstCardInDrawStep$ True | "
                       "ReplaceWith$ DrawTwo";
    const ReplacementSpec spec = parseDrawSpec(line, svars);
    EXPECT_EQ(spec.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.drawAmount.numCards, 2);
    EXPECT_TRUE(spec.drawAmount.notFirstInDrawStep);
    EXPECT_FALSE(spec.drawAmount.hellbent);
    EXPECT_TRUE(faceSupported(line, svars));
}

TEST(DrawReplaceSpecTest, BloodScrivenerAndPhialShapesAreApplied)
{
    const QMap<QString, QString> phialSvars = {{QStringLiteral("DrawTwo"), QStringLiteral("DB$ Draw | NumCards$ 2")}};
    const char *line =
        "Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Hellbent$ True | ReplaceWith$ DrawTwo";
    const ReplacementSpec phial = parseDrawSpec(line, phialSvars);
    EXPECT_EQ(phial.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(phial.isApplied());
    EXPECT_EQ(phial.drawAmount.numCards, 2);
    EXPECT_EQ(phial.drawAmount.loseLife, 0);
    EXPECT_TRUE(phial.drawAmount.hellbent);
    EXPECT_TRUE(faceSupported(line, phialSvars));

    const QMap<QString, QString> scrivenerSvars = {
        {QStringLiteral("DrawTwo"), QStringLiteral("DB$ Draw | NumCards$ 2 | SubAbility$ DBLoseLife")},
        {QStringLiteral("DBLoseLife"), QStringLiteral("DB$ LoseLife | Defined$ You | LifeAmount$ 1")}};
    const ReplacementSpec scrivener = parseDrawSpec(line, scrivenerSvars);
    EXPECT_EQ(scrivener.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(scrivener.isApplied());
    EXPECT_EQ(scrivener.drawAmount.numCards, 2);
    EXPECT_EQ(scrivener.drawAmount.loseLife, 1);
    EXPECT_TRUE(scrivener.drawAmount.hellbent);
    EXPECT_TRUE(faceSupported(line, scrivenerSvars));
}

TEST(DrawReplaceSpecTest, UnsupportedDrawVariantsStayUnsupported)
{
    const QMap<QString, QString> drawTwo = {
        {QStringLiteral("DrawTwo"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 2")}};
    // Opponent-scoped, optional, DrawCards, dynamic NumCards, FirstExtraCardDrawnThisTurn, or non-Draw body stay
    // manual.
    EXPECT_EQ(
        parseDrawSpec("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ DrawTwo", drawTwo)
            .kind,
        ReplacementSpec::Unsupported);
    EXPECT_EQ(parseDrawSpec(
                  "Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ DrawTwo",
                  drawTwo)
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(
        parseDrawSpec("Event$ Draw | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ DrawTwo", drawTwo).kind,
        ReplacementSpec::Unsupported);
    EXPECT_EQ(
        parseDrawSpec("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | FirstExtraCardDrawnThisTurn$ True | "
                      "ReplaceWith$ DrawTwo",
                      drawTwo)
            .kind,
        ReplacementSpec::Unsupported);
    EXPECT_EQ(
        parseDrawSpec("Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo", drawTwo)
            .kind,
        ReplacementSpec::Unsupported);

    const QMap<QString, QString> dynamic = {{QStringLiteral("DrawX"), QStringLiteral("DB$ Draw | NumCards$ X")}};
    EXPECT_EQ(
        parseDrawSpec("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawX", dynamic).kind,
        ReplacementSpec::Unsupported);

    const QMap<QString, QString> gainLife = {
        {QStringLiteral("RepGain"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1")}};
    EXPECT_EQ(
        parseDrawSpec("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ RepGain", gainLife)
            .kind,
        ReplacementSpec::Unsupported);
}
