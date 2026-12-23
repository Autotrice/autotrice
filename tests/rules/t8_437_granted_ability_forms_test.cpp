// T8-437: an Animate's `Replacements$` names one SVar holding the "instead of the move, exile it" replacement.
// The leave form (no `Destination$` on the event) becomes the animation's exileIfLeaves, the dies form
// (`Destination$ Graveyard`) its exileIfDies. Anything else stays manual.
// Lines are made up in Forge syntax (the two real cards' shapes only); no card text is copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>

using namespace rules;

namespace
{
AnimateSpec parse(const char *line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)), svars);
}

const QMap<QString, QString> leaveSvars = {
    {"ReplaceLeaves", "Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | ValidCard$ Card.Self | "
                      "ReplaceWith$ Exile | Description$ If this creature would leave the battlefield, exile it instead."},
    {"Exile", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard"}};

const QMap<QString, QString> diesSvars = {
    {"ReplaceDies", "Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
                    "ValidCard$ Card.Self | ReplaceWith$ Exile | Description$ If this creature would die, exile it instead."},
    {"Exile", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard"}};

const char *kAnimate = "DB$ Animate | Defined$ Targeted | Duration$ Permanent | Replacements$ ";
} // namespace

TEST(T8_437GrantedAbilityForms, LeaveFormSetsExileIfLeaves)
{
    const AnimateSpec s = parse("DB$ Animate | Defined$ Targeted | Duration$ Permanent | Replacements$ ReplaceLeaves",
                                leaveSvars);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1String(", ")).toStdString();
    EXPECT_TRUE(s.exileIfLeaves);
    EXPECT_FALSE(s.exileIfDies);
}

TEST(T8_437GrantedAbilityForms, DiesFormSetsExileIfDies)
{
    // The same shape limited to a move to the graveyard: a bounce still moves the permanent normally.
    const AnimateSpec s =
        parse("DB$ Animate | Defined$ ParentTarget | Duration$ Permanent | Replacements$ ReplaceDies", diesSvars);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1String(", ")).toStdString();
    EXPECT_TRUE(s.exileIfDies);
    EXPECT_FALSE(s.exileIfLeaves);
}

TEST(T8_437GrantedAbilityForms, ExcludeDestinationAndDescriptionAreAllowed)
{
    const QMap<QString, QString> svars = {
        {"ReplaceLeaves", "Event$ Moved | Origin$ Battlefield | ExcludeDestination$ Exile | ValidCard$ Card.Self | "
                          "ReplaceWith$ Exile | Description$ Exiled instead."},
        {"Exile", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | "
                  "Description$ Exile it."}};
    const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ ReplaceLeaves", svars);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(QLatin1String(", ")).toStdString();
    EXPECT_TRUE(s.exileIfLeaves);
}

TEST(T8_437GrantedAbilityForms, OtherReplacementsShapesStayManual)
{
    // A move to another zone is not "leave the battlefield".
    {
        const QMap<QString, QString> svars = {
            {"ReplaceLeaves", "Event$ Moved | Origin$ Battlefield | Destination$ Hand | ValidCard$ Card.Self | "
                              "ReplaceWith$ Exile"},
            {"Exile", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard"}};
        const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ ReplaceLeaves", svars);
        EXPECT_FALSE(s.isSupported());
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:Replacements")));
        EXPECT_FALSE(s.exileIfLeaves);
        EXPECT_FALSE(s.exileIfDies);
    }
    // The body must move the replaced card to exile.
    {
        const QMap<QString, QString> svars = {
            {"ReplaceLeaves", "Event$ Moved | Origin$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ Back"},
            {"Back", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ ReplacedCard"}};
        const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ ReplaceLeaves", svars);
        EXPECT_FALSE(s.isSupported());
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:Replacements")));
    }
    // A replacement that is not a Moved event.
    {
        const QMap<QString, QString> svars = {
            {"ReplaceLeaves", "Event$ DamageDone | ActiveZones$ Battlefield | ValidCard$ Card.Self | "
                              "ReplaceWith$ Exile"},
            {"Exile", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard"}};
        const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ ReplaceLeaves", svars);
        EXPECT_FALSE(s.isSupported());
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:Replacements")));
    }
    // The event must name the permanent itself.
    {
        const QMap<QString, QString> svars = {
            {"ReplaceLeaves", "Event$ Moved | Origin$ Battlefield | ValidCard$ Creature | ReplaceWith$ Exile"},
            {"Exile", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard"}};
        const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ ReplaceLeaves", svars);
        EXPECT_FALSE(s.isSupported());
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:Replacements")));
    }
}

TEST(T8_437GrantedAbilityForms, ReplacementsNeedsOneKnownSVar)
{
    // Two names: the animation would hand over two replacements.
    {
        const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ ReplaceLeaves,ReplaceDies",
                                    leaveSvars);
        EXPECT_FALSE(s.isSupported());
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:Replacements")));
    }
    // A name the face does not have.
    {
        const AnimateSpec s = parse("DB$ Animate | Defined$ Self | Replacements$ Missing", leaveSvars);
        EXPECT_FALSE(s.isSupported());
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("svar-missing:Missing")));
    }
}

TEST(T8_437GrantedAbilityForms, RemoveAllAbilitiesWithALeavingReplacementStaysManual)
{
    const AnimateSpec s = parse("DB$ Animate | Defined$ Self | RemoveAllAbilities$ True | "
                                "Replacements$ ReplaceLeaves",
                                leaveSvars);
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("param:Animate.RemoveAllAbilities+grants")));
}

TEST(T8_437GrantedAbilityForms, LeaveBattlefieldExileStillSetsExileIfLeaves)
{
    const AnimateSpec s = parse("AB$ Animate | Defined$ Self | Types$ Creature | LeaveBattlefield$ Exile");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.exileIfLeaves);
    EXPECT_FALSE(s.exileIfDies);
}
